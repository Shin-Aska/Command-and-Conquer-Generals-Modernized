#!/usr/bin/env python3
"""Run the isolated preview serially on the two Linux Vulkan adapters.

Example (run prepare_map.py for both maps first):
    python3 benchmark.py ./vegetation_preview_gpu green-pastures.vgp desert.vgp results

Add --baseline PATH_TO_OLD_PREVIEW to run the previous instanced renderer
next to the new one in alternating order. Both receive identical cameras
and, when supported by the older executable, the same interaction script.

Each invocation uses a fresh process. Frame timings include CPU preparation,
draw recording, submission and GPU completion. Readback, presentation, HUD,
CSV output and level loading are outside the interval. Only the streamed
cases allow an incomplete view while the camera moves.
"""
import argparse
import csv
from datetime import datetime, timezone
import json
import math
import os
from pathlib import Path
import platform
import re
import statistics
import subprocess
from typing import NamedTuple


class Case(NamedTuple):
    span: float = 258.523
    width: int = 1920
    scene: str = "pastures"
    motion: str = "still"
    stream: bool = False
    scenario: str = "trees"
    grove: bool = False
    snow: bool = False


CASES = {
    "close": Case(84),
    "fade": Case(172),
    "game": Case(),
    "wide": Case(width=2560),
    "max-zoom": Case(774.707),
    "desert": Case(scene="desert"),
    "meadow": Case(84, scene="meadow"),
    "close-pan": Case(84, motion="pan"),
    "pan": Case(motion="pan"),
    "zoom": Case(motion="zoom"),
    "jump": Case(motion="jump"),
    "stream-pan": Case(motion="pan", stream=True),
    "stream-jump": Case(motion="jump", stream=True),
    "grove": Case(154, grove=True),
    **{name: Case(154, scenario=name, grove=True)
       for name in ("blast", "fire", "vehicle", "building", "mixed", "stress", "impact", "shockwave")},
    "firewall": Case(258.523, scenario="firewall", grove=True),
    "firewall-close": Case(128, scenario="firewall", grove=True),
    **{name: Case(136, scenario=name, grove=True) for name in ("tank", "timed", "quench")},
    **{"snow-"+name: Case(136, scenario=name, grove=True, snow=True)
       for name in ("tank", "timed", "quench", "shockwave")},
    "desert-mixed": Case(154, scene="desert", scenario="mixed", grove=True),
    "mixed-pan": Case(motion="pan", scenario="mixed", grove=True),
    "mixed-jump": Case(motion="jump", stream=True, scenario="mixed", grove=True),
}
ADAPTERS = {"intel": "UHD Graphics 770", "nvidia": "RTX 4060"}
MODES = ["current", "expanded", "instanced"]


def invoke(cmd, env, log):
    p = subprocess.run(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    log.write_text(p.stdout, encoding="utf-8")
    if p.returncode or "Validation Error:" in p.stdout:
        raise RuntimeError(f"Failed {log.name}\n{p.stdout[-1800:]}")
    return p.stdout


def resolve_adapter(name, args):
    icd = args.icd_dir / f"{name}_icd.json"
    if not icd.is_file():
        raise ValueError(f"Cannot find {icd}")
    env = dict(os.environ, SDL_GPU_DRIVER="vulkan", VK_DRIVER_FILES=str(icd.resolve()))
    env.pop("VK_ICD_FILENAMES", None)
    return env, [str(args.binary.resolve()), "--expect-device", ADAPTERS[name]]


def scene_flags(case, args):
    params = ["--width", str(case.width), "--height", "1080", "--span", str(case.span)]
    if case.snow:
        params += ["--snow"]
    if case.scene != "meadow":
        params += ["--scene", str(getattr(args, case.scene).resolve())]
    if case.grove:  # Also understood by the archived grass-only executable.
        xy = ("1700", "750") if case.scene == "desert" else ("350", "2860")
        params += ["--origin", *xy]
    return params


def summarize(rows):
    def col(key):
        return [float(row[key]) for row in rows]

    times = sorted(col("frame_ms"))
    peak = max(sum(int(r[key]) for key in ("geometry_bytes", "contacts_bytes", "field_bytes")) for r in rows)
    return {
        "median_ms": round(statistics.median(times), 5),
        "p95_ms": times[math.ceil(.95*len(times))-1],
        "p99_ms": times[math.ceil(.99*len(times))-1],
        "mean_ms": round(statistics.mean(times), 5),
        "max_ms": times[-1],
        "median_record_ms": round(statistics.median(col("record_ms")), 5),
        "median_clumps": statistics.median(col("clumps")),
        "median_triangles": statistics.median(col("triangles")),
        "median_tufts": statistics.median(col("tufts")),
        "median_blade_draws": statistics.median(col("blade_draws")),
        "peak_geometry_bytes": int(max(col("geometry_bytes"))),
        "peak_contacts_bytes": int(max(col("contacts_bytes"))),
        "peak_field_bytes": int(max(col("field_bytes"))),
        "peak_grass_bytes": peak,
        "peak_cpu_cache_bytes": int(max(col("cpu_cache_bytes"))),
        "waiting_frames": sum(x > 0 for x in col("waiting")),
        "total_bakes": int(sum(col("bakes"))),
        "total_detail_upload_bytes": int(sum(col("detail_upload_bytes"))),
        "total_upload_bytes": int(sum(col("upload_bytes"))),
        "total_instance_bytes": int(sum(col("instance_bytes"))) if "instance_bytes" in rows[0] else "",
        "edited_instances": int(sum(col("instance_edits"))) if "instance_edits" in rows[0] else "",
        "buffer_replacements": int(sum(col("instance_replacements"))) if "instance_replacements" in rows[0] else "",
        "peak_scratch_bytes": int(max(col("scratch_bytes"))) if "scratch_bytes" in rows[0] else "",
        "workers": rows[0].get("workers", ""),
        "scenario": rows[0].get("scenario", "plain"),
        "peak_effect_bytes": max(int(r.get("effect_bytes", 0)) for r in rows),
        "total_mask_bytes": sum(int(r.get("mask_upload", 0)) for r in rows),
        "total_object_bytes": sum(int(r.get("object_upload", 0)) for r in rows),
        "peak_fires": max(int(r.get("grass_fires", 0)) for r in rows),
        "peak_burning": max(int(r.get("burning_trees", 0)) for r in rows),
        "peak_contacts": max(int(r.get("hot_zones", 0)) for r in rows),
        "probe_hp": rows[-1].get("probe_hp", ""),
        "contact_damage": rows[-1].get("contact_damage", ""),
        "scorched_trees": rows[-1].get("scorched_trees", ""),
        "snow": rows[-1].get("snow", ""),
    }


def validate(group, case):
    """Fail rather than compare unequal work. The stock fade is intentional."""
    current, compact = group["current"], group["instanced"]
    equal = ("x", "y", "span", "yaw", "patches", "eligible", "coverage", "clumps", "triangles", "tufts")
    for i, (before, after) in enumerate(zip(current, compact)):
        if before["patches"] != after["patches"] or before["eligible"] != after["eligible"]:
            raise ValueError(f"Different visible patches on frame {i}")
        if int(before["patches"]) >= 80 and int(before["clumps"]):
            raise ValueError("Current path unexpectedly bypassed the cache limit")
        if float(after["span"]) >= 355 and int(after["clumps"]):
            raise ValueError("Missing distance handover")
        if "previous" in group:
            old = group["previous"][i]
            settling = int(old["waiting"]) or int(after["waiting"])
            if settling and not case.stream:
                raise ValueError("Incomplete synchronous view")
            for key in equal:
                if settling and key in ("clumps", "triangles", "tufts"):
                    continue
                if old[key] != after[key]:
                    raise ValueError(f"Different {key} in previous build on frame {i}")
        if case.scenario != "trees" or "previous" in group:
            state = ("scenario", "tick", "visible_trees", "toppled", "burning_trees", "grass_fires",
                     "vehicles", "buildings", "bursts", "mask_pages", "sprites", "hot_zones",
                     "jet", "probe_hp", "probe_exposed", "contact_damage", "scorched_trees", "snow")
            for field in state:
                if any(values[i].get(field) != after.get(field)
                       for name, values in group.items() if name != "previous"):
                    raise ValueError(f"Different interaction {field} on frame {i}")
                if "previous" in group and field in old and old[field] != after[field]:
                    raise ValueError(f"Different previous interaction {field} on frame {i}")
        if case.stream:
            continue
        matched = group.get("expanded", current)[i]
        for key in equal:
            if matched[key] != after[key]:
                raise ValueError(f"Unequal {key} on frame {i}: {matched[key]} vs {after[key]}")
        if int(before["patches"]) <= 56 and before["clumps"] != after["clumps"]:
            raise ValueError(f"Unexpected population difference on frame {i}")
        if case.motion == "still":
            for g in group.values():
                row = g[i]
                effects = int(row.get("mask_upload", 0))+int(row.get("object_upload", 0))
                if int(row["upload_bytes"]) != effects or case.scenario == "trees" and effects:
                    raise ValueError(f"Stationary view uploaded unexpected geometry on frame {i}")


def run(args):
    out = args.output
    out.mkdir(parents=True, exist_ok=False)
    for name in ["raw", "logs", "images"]:
        (out / name).mkdir()
    settings = {k: str(v) if isinstance(v, Path) else v for k, v in vars(args).items()}
    settings.update(platform=platform.platform(), started=datetime.now(timezone.utc).isoformat(),
                    cases={k: CASES[k]._asdict() for k in args.cases})
    (out / "settings.json").write_text(json.dumps(settings, indent=2)+"\n")
    subprocess.run([str(args.binary.resolve()), "--self-test"], check=True)
    baseline = getattr(args, "baseline", None)
    previous_scripts = set()
    previous_workers = False
    if baseline:
        subprocess.run([str(baseline.resolve()), "--self-test"], check=True)
        # Only compare scenarios the older binary actually implements.
        help_text = subprocess.check_output([str(baseline.resolve()), "--help"], text=True)
        previous_workers = "--workers" in help_text
        supported = re.search(r"--scenario\s+([\w|]+)", help_text)
        if supported:
            previous_scripts = set(supported[1].split("|"))
    results = []
    for adapter in args.adapters:
        env, program = resolve_adapter(adapter, args)
        for name in args.cases:
            case = CASES[name]
            flags = scene_flags(case, args)
            base = program+flags+["--benchmark", "--frames", str(args.frames), "--motion", case.motion,
                                  "--warmup", str(args.warmup)]
            if case.stream:
                base += ["--stream"]
            modes = ["current", "instanced"] if case.stream or name in ("max-zoom", "desert") else MODES
            for trial in range(args.passes):
                n = trial % len(modes)
                group = {}
                order = modes[n:]+modes[:n]
                if baseline and not case.snow and (case.scenario == "trees" or case.scenario in previous_scripts):
                    order.insert(order.index("instanced")+trial%2, "previous")
                for mode in order:
                    key = f"{adapter}-{name}-{mode}-{trial+1}"
                    path = out / "raw" / (key+".csv")
                    actual = "instanced" if mode == "previous" else mode
                    cmd = base+["--mode", actual, "--csv", str(path)]
                    if mode == "previous":
                        cmd[0] = str(baseline.resolve())
                    if case.scenario != "trees":
                        cmd += ["--scenario", case.scenario]
                    workers_supported = mode != "previous" or previous_workers
                    if workers_supported and actual == "instanced" and getattr(args, "workers", None):
                        cmd += ["--workers", str(args.workers)]
                    if Path("/usr/bin/time").is_file():
                        cmd = ["/usr/bin/time", "-f", "rss_kib=%M"]+cmd
                    started = datetime.now(timezone.utc).isoformat()
                    text = invoke(cmd, env, out / "logs" / (key+".txt"))
                    with path.open(newline="") as f:
                        rows = list(csv.DictReader(f))
                    if len(rows) != args.frames or any(r["mode"] != actual or ADAPTERS[adapter] not in r["gpu"]
                                                       for r in rows):
                        raise RuntimeError(f"Wrong number of frames, mode or adapter in {key}")
                    group[mode] = rows
                    rss = re.search(r"rss_kib=(\d+)", text)
                    first = re.search(r"first_ms=([\d.]+)", text)
                    result = dict(adapter=adapter, gpu=rows[0]["gpu"], case=name, mode=mode, trial=trial+1, started=started,
                                  frames=args.frames, first_ms=float(first.group(1)),
                                  peak_rss_kib=int(rss.group(1)) if rss else "", **summarize(rows))
                    print(f"{key:38} {result['median_ms']:8.3f} ms   p95 {result['p95_ms']:8.3f} ms   "
                          f"{result['peak_grass_bytes']/2**20:7.2f} MiB", flush=True)
                    results.append(result)
                validate(group, case)
                with (out / "runs.csv").open("w", newline="") as f:
                    writer = csv.DictWriter(f, fieldnames=results[0])
                    writer.writeheader()
                    writer.writerows(results)
            if not args.no_images and case.motion == "still":
                if case.scenario != "trees":
                    at = {"blast": "0.35", "impact": "0.0333", "shockwave": "0.4",
                          "tank": "3.6", "timed": "8.6", "quench": "4.15"}.get(case.scenario, "2")
                    flags += ["--scenario", case.scenario, "--at", at]
                for mode in modes:
                    key = f"{adapter}-{name}-{mode}"
                    invoke(program+flags+["--mode", mode, "--capture", str(out / "images" / (key+".png"))],
                           env, out / "logs" / (key+"-capture.txt"))
    print(f"Validated {len(results)} runs, {len(results)*args.frames:,} measured frames. See {out / 'runs.csv'}.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("binary", type=Path)
    parser.add_argument("pastures", type=Path)
    parser.add_argument("desert", type=Path)
    parser.add_argument("output", type=Path, help="new results directory")
    parser.add_argument("--baseline", type=Path, help="also benchmark the previous instanced executable")
    parser.add_argument("--workers", type=int, choices=range(1, 5), help="override new patch builder count")
    parser.add_argument("--icd-dir", type=Path, default=Path("/usr/share/vulkan/icd.d"))
    parser.add_argument("--adapters", nargs="+", choices=ADAPTERS, default=list(ADAPTERS))
    parser.add_argument("--cases", nargs="+", choices=CASES, default=list(CASES))
    parser.add_argument("--frames", type=int, default=240)
    parser.add_argument("--warmup", type=int, default=60)
    parser.add_argument("--passes", type=int, default=3)
    parser.add_argument("--no-images", action="store_true")
    options = parser.parse_args()
    if min(options.passes, options.frames, options.warmup) < 1:
        parser.error("Use at least one warmup frame, measured frame and pass.")
    run(options)
