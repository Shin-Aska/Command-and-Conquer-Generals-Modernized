/*
**	Copyright 2026 İlyas Akın
**	Additional terms under GNU GPL section 7 apply: see LICENSE.md.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// PERF1's timing aid.  ZH_GPU_TIMING="delay,count" measures the `count` frames that start `delay` seconds
// after the first Present - a stretch after loading whatever the resolution - and prints, as soon as the
// last of them is in (a run ended by a timeout still reports), the distribution of each over them:
//   - frame: the wall time from one Present to the next, everything the game did in between;
//   - draws: the draws recorded in it;
//   - device draw: the CPU time inside Gpu_Draw, recording those draws (state, programs, copies, staging);
//   - device flush: mid-frame flushes (a full batch, a read-back) recording and submitting the batch;
//   - device present: Present recording and submitting the frame's last batch, and the gamma pass,
//     including the swapchain wait;
//   - swapchain wait: SDL_WaitAndAcquireGPUSwapchainTexture's, which includes display pacing when VSync
//     is on and GPU backpressure in either mode; work: the frame without that wait;
//   - not paced: frames presented to a window SDL called hidden, occluded or minimised, and frames whose
//     swapchain gave no drawable.  macOS hands a hidden or occluded window drawables and does not wait for
//     vsync, so a run full of them measures the game unpaced - a -hiddenwindow run, and a MacBook Air's
//     locked session, read as 119 fps on a 60 Hz panel - and the counts say so;
//   - GPU (ZH_GPU_TIMING_SYNC=1 only): every submit waits for its fence, and the waits add up.  That
//     serialises CPU and GPU, so a SYNC run's frame times are not the game's: it measures the GPU.
// What is left of the frame after the device's parts is the engine's own CPU time (and, unsynced, any
// wait for the GPU inside SDL's swapchain acquire).

#include "LegacyRenderDispatch.h"
#include "PosixDevice9.h"
#include "SdlCreationLog.h"
#include "SdlGpuFrame.h"
#include "Platform/RenderTiming.h"

#include <SDL3/SDL.h>

#include <string>

#include <algorithm>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

namespace {

// With ZH_GPU_CREATION_LOG, count cache builds inside water draws even on
// warm drivers where timing alone cannot distinguish a miss from a hit.
struct WaterBuilds
{
	unsigned Main = 0, Other = 0, Rivers = 0, Scaled = 0, Events = 0;
	unsigned Programs = 0, Pipelines = 0;
};

struct TimingState
{
	bool Asked;
	bool Sync;
	double Delay;
	unsigned int Count;
	Uint64 FirstPresent;
	Uint64 LastPresent;
	bool Reported;
	std::vector<double> Frame, Work, DrawMs, FlushMs, PresentMs, AcquireMs, OffscreenMs, FenceMs, Draws, Flushes;
	bool WaterGpu = false;
	std::vector<SdlWaterGpuTiming> WaterGpuTimes;
	WaterBuilds Water;
	std::vector<WaterBuilds> WaterFrames;
	unsigned int NotVisible;	///< measured frames presented to a window that was not visible
	unsigned int NotShown;		///< measured frames with no drawable
	bool Offscreen;
	bool LogicMode = false, StampValid = false;
	std::uint32_t StampFrame = 0;
	RenderTiming::LogicWindow LogicWindow;
	RenderTiming::LogicSequence LogicSequence;
	std::vector<std::uint32_t> LogicFrames;
	std::vector<Uint64> PresentNs;
	std::string CsvPath;
	bool ColdMode = false;
	RenderTiming::ColdSequence ColdSequence;
	Uint64 ColdLoadBeginNs = 0, ColdLoadReadyNs = 0, ColdPrewarmBeginNs = 0, ColdPrewarmEndNs = 0;
	Uint64 ColdFirstPresentNs = 0, ColdPreviousPresentNs = 0;
	std::string ColdMarkersPath, ColdCameraSha256;
	bool ColdExpectedLoadFrameSet = false;
	std::uint32_t ColdExpectedLoadFrame = 0;
};

TimingState &timing_state()
{
	static TimingState state;
	static bool made = false;
	if (!made) {
		made = true;
		const char *asked = getenv("ZH_GPU_TIMING");
		state.Asked = asked != NULL && sscanf(asked, "%lf,%u", &state.Delay, &state.Count) == 2 && state.Count > 0;
		if (const char *logic = getenv("ZH_GPU_TIMING_LOGIC")) {
			state.LogicMode = state.LogicWindow.Parse(logic);
			state.Asked = state.LogicMode;
			if (state.LogicMode) {
				state.Count = state.LogicWindow.Count();
				if (const char *csv = getenv("ZH_GPU_TIMING_CSV"))
					state.CsvPath = csv;
				state.LogicFrames.reserve(state.Count);
				state.PresentNs.reserve(state.Count);
				std::vector<double> *samples[] = {&state.Frame, &state.Work, &state.DrawMs, &state.FlushMs,
					&state.PresentMs, &state.AcquireMs, &state.OffscreenMs, &state.FenceMs, &state.Draws, &state.Flushes};
				for (auto values : samples)
					values->reserve(state.Count);
			} else
				fprintf(stderr, "PosixDevice9 timing: invalid ZH_GPU_TIMING_LOGIC (expected first,last; 1..100000 samples)\n");
		}
		if (const char *cold = getenv("ZH_GPU_TIMING_COLD")) {
			state.ColdMode = state.ColdSequence.Configure(cold);
			if (state.LogicMode) {
				fprintf(stderr, "PosixDevice9 timing: cold and logic-window modes are mutually exclusive\n");
				state.ColdMode = state.LogicMode = false;
			}
			state.Asked = state.ColdMode;
			if (state.ColdMode) {
				state.Count = state.ColdSequence.target;
				if (const char *frame = getenv("ZH_GPU_TIMING_COLD_LOAD_FRAME")) {
					char *end = NULL;
					const unsigned long long value = strtoull(frame, &end, 10);
					if (*frame >= '0' && *frame <= '9' && end
						&& !*end && value <= UINT32_MAX) {
						state.ColdExpectedLoadFrameSet = true;
						state.ColdExpectedLoadFrame = std::uint32_t(value);
					} else {
						state.ColdMode = state.Asked = false;
						fprintf(stderr, "PosixDevice9 timing: invalid cold load-frame selector\n");
					}
				}
				if (const char *csv = getenv("ZH_GPU_TIMING_CSV"))
					state.CsvPath = csv;
				if (const char *path = getenv("ZH_GPU_TIMING_COLD_MARKERS"))
					state.ColdMarkersPath = path;
				if (const char *hash = getenv("ZH_GPU_TIMING_COLD_CAMERA_SHA256"))
					if (strlen(hash) == 64 && strspn(hash, "0123456789abcdef") == 64)
						state.ColdCameraSha256 = hash;
				state.LogicFrames.reserve(state.Count);
				state.PresentNs.reserve(state.Count);
				std::vector<double> *samples[] = {&state.Frame, &state.Work, &state.DrawMs, &state.FlushMs,
					&state.PresentMs, &state.AcquireMs, &state.OffscreenMs, &state.FenceMs, &state.Draws, &state.Flushes};
				for (auto values : samples)
					values->reserve(state.Count);
			} else
				fprintf(stderr, "PosixDevice9 timing: invalid ZH_GPU_TIMING_COLD (expected count 1..100000, without logic-window mode)\n");
		}
		const char *sync = getenv("ZH_GPU_TIMING_SYNC");
		const char *waterGpu = getenv("ZH_WATER_GPU_TIMING");
		state.WaterGpu = state.Asked && waterGpu && strcmp(waterGpu, "1") == 0;
		state.Sync = state.Asked && (state.WaterGpu || (sync && sync[0] == '1'));
		state.FirstPresent = 0;
		state.LastPresent = 0;
		state.Reported = false;
		state.NotVisible = 0;
		state.NotShown = 0;
		state.Offscreen = false;
	}
	return state;
}

void report(const char *what, std::vector<double> values, const char *unit)
{
	if (values.empty()) {
		return;
	}
	std::sort(values.begin(), values.end());
	double sum = 0.0;
	for (size_t i = 0; i < values.size(); ++i) sum += values[i];
	const size_t n = values.size();
	fprintf(stderr, "PosixDevice9 timing: %-15s mean %8.3f  p50 %8.3f  p95 %8.3f  p99 %8.3f  worst %8.3f %s\n", what, sum / n,
		values[n / 2], values[std::min(n - 1, (size_t)(n * 0.95))], values[std::min(n - 1, (size_t)(n * 0.99))], values[n - 1],
		unit);
}

}  // namespace

void PosixGpuTimingStampLogicFrame(std::uint32_t frame, bool eligible)
{
	TimingState &state = timing_state();
	if ((state.LogicMode || state.ColdMode) && !state.Reported) {
		state.StampFrame = frame;
		state.StampValid = eligible;
	}
}

void PosixGpuTimingLoadMarker(const char *name, std::uint32_t frame)
{
	// The normal loading path does no timing-state allocation, clock read or logging.
	static const bool asked = getenv("ZH_GPU_TIMING_COLD") != NULL;
	if (!asked || !name)
		return;
	TimingState &state = timing_state();
	if (!state.ColdMode || state.Reported)
		return;
	const Uint64 now = SDL_GetTicksNS();
	if (strcmp(name, "load-begin") == 0) {
		if (state.ColdSequence.BeginLoad()) {
			state.ColdLoadBeginNs = now;
			state.ColdLoadReadyNs = 0;
			state.ColdPrewarmBeginNs = state.ColdPrewarmEndNs = 0;
		}
	} else if (strcmp(name, "load-ready") == 0) {
		// A -loadsave launcher may build a bootstrap world first. Its readiness
		// never arms the requested saved world's cold window.
		if (state.ColdExpectedLoadFrameSet &&frame != state.ColdExpectedLoadFrame) {
			fprintf(stderr, "PosixDevice9 cold-marker: ignored load-ready logic=%u expected=%u\n", frame, state.ColdExpectedLoadFrame);
			return;
		}
		if (state.ColdSequence.Arm())
			state.ColdLoadReadyNs = now;
	} else if (strcmp(name, "water-prewarm-start") == 0) {
		if (state.ColdSequence.loadBegun && !state.ColdSequence.armed)
			state.ColdPrewarmBeginNs = now;
	} else if (strcmp(name, "water-prewarm-end") == 0) {
		if (state.ColdPrewarmBeginNs && !state.ColdSequence.armed)
			state.ColdPrewarmEndNs = now;
	} else
		return;
	fprintf(stderr, "PosixDevice9 cold-marker: %s logic=%u present_monotonic_ns=%llu\n", name, frame, (unsigned long long) now);
}

bool PosixDevice9::Timing_Is_Asked()
{
	return timing_state().Asked;
}

bool PosixDevice9::Timing_Defers_Log()
{
	const TimingState &state = timing_state();
	if (!state.Asked || state.Reported) return false;
	if (!state.Frame.empty()) return true;
	if (state.ColdMode) return state.ColdSequence.armed;
	return state.LogicMode && state.StampValid && state.StampFrame >= state.LogicWindow.first;
}

void PosixDevice9::Timing_Water_Draw(bool river, bool mainLevel, bool scaled, bool events,
	unsigned programs, unsigned pipelines)
{
	auto &water = timing_state().Water;
	if (river) ++water.Rivers;
	else if (mainLevel) ++water.Main;
	else ++water.Other;
	if (scaled) ++water.Scaled;
	if (events) ++water.Events;
	water.Programs += programs;
	water.Pipelines += pipelines;
}

void PosixDevice9::Timing_Frame_Start()
{
	if (Gpu != NULL) {
		const auto &state = timing_state();
		Gpu->Serialize_Submits(state.Sync);
		if (state.WaterGpu)
			Gpu->Enable_Water_Gpu_Timing();
	}
}

void PosixDevice9::Timing_Present(double present_ms, unsigned int draws)
{
	TimingState &state = timing_state();
	const Uint64 now = SDL_GetTicksNS();
	double flush_ms = 0.0, fence_ms = 0.0, acquire_ms = 0.0, offscreen_ms = 0.0;
	unsigned int flushes = 0, not_visible = 0, not_shown = 0;
	Gpu->Take_Timing(flush_ms, fence_ms, flushes, acquire_ms, offscreen_ms, not_visible, not_shown);
	const auto water = state.WaterGpu ? Gpu->Take_Water_Gpu_Timing() : SdlWaterGpuTiming{};
	state.Offscreen = Gpu->Offscreen_Presents();
	if (state.FirstPresent == 0) {
		state.FirstPresent = now;
	}
	if (state.LastPresent != 0 && (double)(now - state.LastPresent) / 1.0e6 > 50.0) {
		// A long frame, split into the device's parts: what is left is the engine's.
		const double frame_ms = (double)(now - state.LastPresent) / 1.0e6;
		// A synchronous debug write here can stall the following sample. Share
		// the creation log's bounded buffer, including in timing-only captures.
		char line[512];
		snprintf(line, sizeof(line), "PosixDevice9 timing: LONG FRAME %.1f ms at %.1f s: device draw %.2f, flushes %u (%.2f ms), present %.2f"
			" (swapchain wait %.2f, offscreen wait %.2f), %u draws; the engine's own %.1f ms", frame_ms,
			(double)(state.LastPresent - state.FirstPresent) / 1.0e9, TimingDrawMs, flushes, flush_ms, present_ms, acquire_ms,
			offscreen_ms, draws, frame_ms - TimingDrawMs - flush_ms - present_ms);
		if (Timing_Defers_Log()) Sdl_Creation_Log_Line(line);
		else fprintf(stderr, "%s\n", line);
	}
	const bool stampValid = state.StampValid;
	state.StampValid = false;
	const bool measuring = !state.Reported && (state.ColdMode
		? state.ColdSequence.Observe(stampValid, state.StampFrame, state.LastPresent != 0)
		: state.LogicMode
		? state.LogicSequence.Observe(state.LogicWindow, stampValid, state.StampFrame)
		: (double)(now - state.FirstPresent) / 1.0e9 >= state.Delay &&state.Frame.size() < state.Count);
	if (measuring && state.LastPresent != 0) {
		if (state.ColdMode &&state.Frame.empty()) {
			state.ColdFirstPresentNs = now;
			state.ColdPreviousPresentNs = state.LastPresent;
			char line[320];
			snprintf(line, sizeof(line), "PosixDevice9 cold-marker: first-gameplay-present logic=%u present_monotonic_ns=%llu previous_present_ns=%llu load_ready_to_present_ms=%.9f",
				state.StampFrame, (unsigned long long) now, (unsigned long long) state.LastPresent,
				(double)(now - state.ColdLoadReadyNs) / 1.0e6);
			Sdl_Creation_Log_Line(line);
		}
		const double frame_ms = (double)(now - state.LastPresent) / 1.0e6;
		state.Frame.push_back(frame_ms);
		state.Work.push_back(frame_ms - acquire_ms - offscreen_ms);
		state.AcquireMs.push_back(acquire_ms);
		state.OffscreenMs.push_back(offscreen_ms);
		state.Draws.push_back((double)draws);
		state.DrawMs.push_back(TimingDrawMs);
		state.FlushMs.push_back(flush_ms);
		state.Flushes.push_back((double)flushes);
		state.PresentMs.push_back(present_ms);
		state.FenceMs.push_back(fence_ms);
		if (state.WaterGpu)
			state.WaterGpuTimes.push_back(water);
		if (state.LogicMode || state.ColdMode) {
			state.LogicFrames.push_back(state.StampFrame);
			state.PresentNs.push_back(now);
			if (Sdl_Creation_Log_Asked()) state.WaterFrames.push_back(state.Water);
		}
		if (not_visible > 0) {
			++state.NotVisible;
		}
		if (not_shown > 0) {
			++state.NotShown;
		}
	}
	state.LastPresent = now;
	state.Water = {};
	TimingDrawMs = 0.0;
	if (!state.Reported && (state.Frame.size() == state.Count
		|| (state.LogicMode &&stampValid && state.StampFrame >= state.LogicWindow.last)
		|| (state.ColdMode &&state.ColdSequence.failed))) {
		Timing_Report();
	}
}

void PosixDevice9::Timing_Report()
{
	static const char *const waterPasses[SdlWaterGpuTiming::Count] = {
		"material", "planar", "fft", "scene_colour", "scene_depth"
	};
	TimingState &state = timing_state();
	if (!state.Asked || state.Reported) {
		return;
	}
	if (state.FirstPresent == 0) {
		// A device made and replaced before any frame (the engine does that at some sizes, e.g. 3024x1964
		// offscreen on an M3 Pro) has nothing to report, and must not use up the one report.
		return;
	}
	state.Reported = true;
	// The last timestamp is now final. Preserve the ordering of the buffered
	// creation, slow-frame and first-present records before printing the summary.
	Sdl_Creation_Log_Flush();
	if (state.LogicMode || state.ColdMode) {
		if (state.ColdMode) {
			fprintf(stderr, "PosixDevice9 timing: COLD first=%u samples=%zu expected=%u rejected=%u status=%s failure=%s; first interval includes the loading transition%s\n",
				state.ColdSequence.first, state.Frame.size(), state.Count, state.ColdSequence.rejected,
				state.ColdSequence.Complete() ? "complete" : "INCOMPLETE",
				state.ColdSequence.failure,
				state.Sync ? " SERIALISED (whole-engine fences; not frame rate)" : "");
			if (!state.ColdMarkersPath.empty()) {
				FILE *markers = fopen(state.ColdMarkersPath.c_str(), "w");
				if (markers) {
					fprintf(markers, "{\n  \"version\":1,\n  \"status\":\"%s\",\n  \"basis\":\"native-first-post-save-world-present\",\n  \"expected_samples\":%u,\n  \"samples\":%zu,\n  \"rejected\":%u,\n  \"failure\":\"%s\",\n  \"first_visible_logic_frame\":%u,\n  \"first_visible_present_monotonic_ns\":%llu,\n  \"previous_present_monotonic_ns\":%llu,\n  \"load_ready_monotonic_ns\":%llu,\n  \"first_interval_crosses_loading\":true,\n  \"first_interval_kind\":\"previous-pre-gameplay-present-to-first-eligible-present\",\n  \"camera_state_sha256\":\"%s\"",
						state.ColdSequence.Complete() ? "complete" : "INCOMPLETE",
						state.Count, state.Frame.size(), state.ColdSequence.rejected,
						state.ColdSequence.failure, state.ColdSequence.first, (unsigned long long) state.ColdFirstPresentNs,
						(unsigned long long) state.ColdPreviousPresentNs, (unsigned long long) state.ColdLoadReadyNs,
						state.ColdCameraSha256.c_str());
					if (state.ColdLoadBeginNs)
						fprintf(markers, ",\n  \"load_begin_monotonic_ns\":%llu", (unsigned long long) state.ColdLoadBeginNs);
					if (state.ColdPrewarmBeginNs &&state.ColdPrewarmEndNs)
						fprintf(markers, ",\n  \"cache_prepare_begin_monotonic_ns\":%llu,\n  \"cache_prepare_end_monotonic_ns\":%llu", (unsigned long long) state.ColdPrewarmBeginNs,
							(unsigned long long) state.ColdPrewarmEndNs);
					fprintf(markers, "\n}\n");
					const bool failed = ferror(markers) != 0;
					if (fclose(markers) != 0 || failed)
						fprintf(stderr, "PosixDevice9 timing: cold marker write failed: %s\n", state.ColdMarkersPath.c_str());
				} else
					fprintf(stderr, "PosixDevice9 timing: cold marker open failed: %s\n", state.ColdMarkersPath.c_str());
			}
		} else
			fprintf(stderr, "PosixDevice9 timing: LOGIC window %u..%u samples=%zu expected=%u rejected=%u status=%s%s\n",
				state.LogicWindow.first, state.LogicWindow.last, state.Frame.size(), state.Count,
				state.LogicSequence.rejected,
				state.LogicSequence.Complete(state.LogicWindow) ? "complete" : "INCOMPLETE",
				state.Sync ? " SERIALISED (whole-engine fences; not frame rate)" : "");
		if (!state.CsvPath.empty()) {
			FILE *csv = fopen(state.CsvPath.c_str(), "w");
			if (csv) {
				fprintf(csv, "logic_frame,present_monotonic_ns,frame_ms,work_ms,device_draw_ms,device_flush_ms,device_present_ms,swapchain_wait_ms,offscreen_wait_ms,fence_ms,draws,flushes%s",
					state.ColdMode ? ",cold_transition" : "");
				if (Sdl_Creation_Log_Asked())
					fprintf(csv, ",water_main,water_other,water_rivers,water_scaled,water_events,water_programs_built,water_pipelines_built");
				if (state.WaterGpu) {
					for (const char *pass : waterPasses)
						fprintf(csv, ",water_%s_gpu_ms,water_%s_scopes", pass, pass);
					fprintf(csv, ",water_gpu_available,water_gpu_missing");
				}
				fputc('\n', csv);
				for (size_t i = 0; i < state.Frame.size(); ++i) {
					fprintf(csv, "%u,%llu,%.9f,%.9f,%.9f,%.9f,%.9f,%.9f,%.9f,%.9f,%.0f,%.0f",
						state.LogicFrames[i], (unsigned long long) state.PresentNs[i], state.Frame[i], state.Work[i], state.DrawMs[i],
						state.FlushMs[i], state.PresentMs[i], state.AcquireMs[i], state.OffscreenMs[i], state.FenceMs[i],
						state.Draws[i], state.Flushes[i]);
					if (state.ColdMode)
						fprintf(csv, ",%u", i == 0 ? 1u : 0u);
					if (Sdl_Creation_Log_Asked()) {
						const auto &w = state.WaterFrames[i];
						fprintf(csv, ",%u,%u,%u,%u,%u,%u,%u", w.Main, w.Other, w.Rivers, w.Scaled, w.Events,
							w.Programs, w.Pipelines);
					}
					if (state.WaterGpu) {
						const auto &water = state.WaterGpuTimes[i];
						for (unsigned pass = 0; pass < SdlWaterGpuTiming::Count; ++pass)
							fprintf(csv, ",%.9f,%u", water.Milliseconds[pass], water.Scopes[pass]);
						fprintf(csv, ",%d,%u", water.Available, water.Missing);
					}
					fprintf(csv, "\n");
				}
				const bool failed = ferror(csv) != 0;
				if (fclose(csv) != 0 || failed)
					fprintf(stderr, "PosixDevice9 timing: CSV write failed: %s\n", state.CsvPath.c_str());
			} else
				fprintf(stderr, "PosixDevice9 timing: CSV open failed: %s\n", state.CsvPath.c_str());
		}
	} else
		fprintf(stderr, "PosixDevice9 timing: %zu frames from %.0f s after the first Present%s%s\n", state.Frame.size(),
			state.Delay, state.Frame.size() < state.Count ? " (the run ended before the window filled)" : "",
			state.Sync ? ", SERIALISED (every submit waits for its fence: GPU time, not frame rate)" : "");
	report("frame", state.Frame, "ms");
	report("work (no vsync)", state.Work, "ms");
	if (state.Offscreen) {
		// -offscreen: there is no swapchain; its wait is the GPU's two frames in flight and the pacer.
		fprintf(stderr, "PosixDevice9 timing: OFFSCREEN (no swapchain: no vsync, no drawable; see ZH_OFFSCREEN_HZ)\n");
		report("offscreen wait", state.OffscreenMs, "ms");
	} else {
		report("swapchain wait", state.AcquireMs, "ms");
		fprintf(stderr, "PosixDevice9 timing: %u of %zu frames presented to a window that was not visible, %u with no"
			" drawable%s\n", state.NotVisible, state.Frame.size(), state.NotShown,
			state.NotVisible == 0 && state.NotShown == 0 ? ""
				: " (hidden, occluded or minimised: the display did not pace them, so the times above are not its pacing)");
	}
	report("draws", state.Draws, "");
	report("device draw", state.DrawMs, "ms");
	report("device flush", state.FlushMs, "ms");
	report("flushes", state.Flushes, "");
	report("device present", state.PresentMs, "ms");
	if (state.Sync) {
		report("GPU (fences)", state.FenceMs, "ms");
	}
	if (state.WaterGpu) {
		for (unsigned pass = 0; pass < SdlWaterGpuTiming::Count; ++pass) {
			std::vector<double> samples;
			unsigned scopes = 0;
			for (const auto &frame : state.WaterGpuTimes) {
				if (!frame.Available || frame.Missing) continue;
				samples.push_back(frame.Milliseconds[pass]);
				scopes += frame.Scopes[pass];
			}
			if (samples.empty()) break;
			fprintf(stderr, "Modern water GPU timing: %s scopes=%u frames=%zu/%zu\n",
				waterPasses[pass], scopes, samples.size(), state.WaterGpuTimes.size());
			report(waterPasses[pass], samples, "ms");
		}
	}
}
