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
// Standalone renderer linkage guard: this TU sees only the public native API and SDL.
#include "Renderer/SDL3/SdlGpuBackend.h"
#include "Renderer/SDL3/SdlGpuFrame.h"
#include "Renderer/SDL3/SdlPipelineCache.h"
#include "Renderer/SDL3/SdlHardwareRayTracing.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>
#include <memory>
#include <type_traits>

static_assert(std::is_same<decltype(&SdlGpuFrame::Create),
    SdlGpuFrame *(*)(SDL_Window *, unsigned, unsigned, std::string &, bool)>::value,
    "native frame creation must accept an SDL window");

int main(int argc, char **argv)
{
    // Referencing Create forces the static archive's complete frame dependency closure to link.
    auto *volatile create = &SdlGpuFrame::Create;
    if (!create) return 1;
    SdlSceneCaptureRequest left, right;
    if (!left.Same_Identity(right)) return 2;
    right.Generation = 1;
    if (left.Same_Identity(right)) return 3;
    SdlPipelineKey key = {}, copy = {};
    if (!SdlPipelineKeyEqual()(key, copy) || SdlPipelineKeyHash()(key) != SdlPipelineKeyHash()(copy)) return 4;
    HardwareRayTracing::SetRequested(false);
    if (HardwareRayTracing::Requested()) return 5;
    if (argc == 3 && !std::strcmp(argv[1], "--check-extensions")) {
        // CTest requests sun and water path tracing even in a fallback build.
        // A path-tracing request also implies the water reflection request.
        const bool enabled = !std::strcmp(argv[2], "1");
        if (SdlGpuBackend::Features.RayQueries != enabled ||
            SdlGpuBackend::HardwareSunRequested() != enabled ||
            SdlGpuBackend::HardwareWaterRequested() != enabled ||
            SdlGpuBackend::HardwareWaterPathRequested() != enabled) {
            std::fprintf(stderr, "Unexpected SDL GPU feature selection (extensions=%d)\n", enabled);
            return 9;
        }
        return 0;
    }
    if (argc < 2 || std::strcmp(argv[1], "--gpu")) {
        std::puts("SDL GPU standalone API and link smoke passed");
        return 0;
    }
    if (!SDL_Init(SDL_INIT_VIDEO)) { std::fprintf(stderr, "%s\n", SDL_GetError()); return 6; }
    int result = 0;
    {
        std::string error;
        std::unique_ptr<SdlGpuFrame> frame(create(nullptr, 8, 8, error, false));
        if (!frame) { std::fprintf(stderr, "%s\n", error.c_str()); result = 7; }
        else {
            frame->Clear_Back_Buffer(true, true, true, 0xff204080u, 1.0f, 0);
            std::vector<uint8_t> bytes;
            if (!frame->Flush() || !frame->Read_Back(frame->Back_Buffer_Target().Colour, 8, 8, bytes)
                || bytes.size() != 8 * 8 * 4 || bytes[0] != 0x80 || bytes[1] != 0x40 || bytes[2] != 0x20) result = 8;
        }
    }
    SDL_Quit();
    if (!result) std::puts("SDL GPU standalone offscreen clear/readback passed");
    return result;
}
