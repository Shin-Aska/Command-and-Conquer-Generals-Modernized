# Generals Modernized research archive

These reports cover work on Generals Modernized and the earlier Zero Hour Reforged Linux port.
Build names, settings, timings and local paths refer to the versions tested.
For current instructions, see the [platform guide](../../../PORTING.md) and
[water preview](../../water/water-preview.md). The [Linux port history](../upstream-status.md)
links to the original proposals and releases.

## Water

The October 2026 frame rate tests used a saved battle. The November experiments
looked at wave direction and compared the cost of different water settings.

| Investigation | Reports and evidence |
| --- | --- |
| Superweapon General save | [Initial diagnosis](water/performance/sw-general-water-performance-diagnosis.md), [CPU caching](water/performance/modern-water-cpu-cache-validation.md), [45 FPS](water/performance/modern-water-45fps-goal.md) and [60 FPS](water/performance/modern-water-60fps-goal.md) |
| Performance during play | [Test method](water/performance/modern-water-performance-validation.md), [performance recovery](water/performance/modern-water-performance-recovery.md) and [moving the camera](water/performance/modern-water-moving-performance.md) |
| Reflections and sound | [Path-traced reflections, unit voices and pause-menu audio](water/modern-water-visual-and-audio-fixes.md) |
| Wave direction | [Map boundaries](water/waves/modern-water-boundary-analysis.md) and [channel currents](water/waves/modern-water-closeup-polish.md) |
| Wave simulation | [Single medium](water/waves/modern-water-single-medium-experiment-report.md), [shared wave field](water/waves/modern-water-shared-field-report.md) and [FFT ocean research](water/waves/modern-water-fft-research.md) |
| Clean FFT | [Implementation](water/waves/modern-water-clean-fft-report.md) and [optimization tests with comparison videos](water/waves/water-clean-precompute-2026-11-10/README.md) |
| GPU cost | [Settings and release comparisons](water/performance/water-benchmark-2026-11-11/README.md) and [underwater clarity and FFT timings](water/performance/water-penalty-2026-11-11/README.md) |

## Rendering and weather

- [SDL sun shadows](rendering/sdl-sun-shadows.md) and [render and simulation thread audit](rendering/linux-render-logic-audit.md)
- [Linux renderer and particle benchmarks](rendering/linux-renderer-parity-2026-11-15/benchmarks/README.md) and [ambient occlusion test failure](rendering/ci-ao-env-race-2026-11-16/README.md)
- [EMP demonstration map](rendering/emp-effect-2026-11-11/map/Maps/EMPDemo/) and [map generator](rendering/emp-effect-2026-11-11/tools/make_emp_demo.py)
- [Rain, snow and sand](weather/weather-enhancements-2026-11-15/README.md), [timings](weather/weather-enhancements-2026-11-15/performance.md) and [verification commands](weather/weather-enhancements-2026-11-15/reproduction/README.md)
- [Randomized rain at map startup](weather/weather-rain-startup-2026-11-15/README.md) covers a later build than the weather benchmarks.

## Campaigns and interface

- [Mission opening audio and player control](campaigns/campaign-opening-audit.md)
- [Camera and animation smoothing](campaigns/campaign-cinematic-smoothing.md)
- [Retired HUD artwork](interface/classic-hud-art-audit.md)
