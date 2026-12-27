# Turnip on Windows on Arm

[English overview](../README.md) · [中文使用说明](../README.zh-CN.md)

| I want to… | Start here |
| --- | --- |
| Try Turnip, install it, or undo a deployment | [Installation and removal](INSTALL.md) |
| Find out which driver an app uses | [Vulkan troubleshooting](TROUBLESHOOTING.md) |
| Check a download or interpret a benchmark | [Validation record](EVIDENCE_INDEX.md) |
| Build the driver or package a release | [Build guide](BUILD.md) |
| Test WDDM present IDs and waits | [Win32 presentation](PRESENT_WAIT.md) |
| Understand the GSL backend and ARM64EC fix | [Porting notes](PORTING.md) |

The release ZIP contains runtime files. The Git repository contains changes to upstream Mesa, scripts and build configurations. To run an application, download the [GSL release ZIP](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261227) (or the [experimental WDDM pre-release ZIP](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-wddm-20261227)). To compile, obtain the matching Mesa source tarball as well.

[Historical project notes](https://github.com/KarenKastlana/mesa-8280xp-woa/tree/c419cfdb55b7a4ed1fdaf667f5ecda0c9a8645cd/docs) preserve earlier experiments and machine-specific settings. Use the guides above for the current release.

The December 22 GSL and WDDM builds disable LRZ feedback across all Adreno 690 render paths (`has_lrz_feedback = False`). LRZ fast clear and direction tracking remain disabled, and the A690 waits before CCU maintenance and after compute dispatch remain in place. Per-draw color cache cleaning defaults to off. Set `TU_A690_DRAW_SYNC=1` to opt in to the fallback.
