# Mesa Turnip for Snapdragon 8cx Gen 3

[WDDM Official · Latest](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-wddm-20261230) · [GSL Legacy · Stable fallback](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261230) · [简体中文](README.zh-CN.md) · [Documentation](docs/README.md)

Mesa Vulkan 1.3.363 for Adreno 690 on Windows 11 on Arm. A single ARM64X driver supports ARM64, ARM64EC and x64 clients. Both packages include Zink for OpenGL and use the installed Qualcomm graphics driver.

## December 30, 2026 milestone release

**WDDM graduates from preview to the official recommended backend and is the Latest release on GitHub.** GSL remains available as the stable legacy fallback.

- **Windows render mode.** Both backends restore automatic GMEM/sysmem selection with `tu_autotune` when `TU_DEBUG` is unset. In a reported 2K MuMu run of Seer, explicitly selecting GMEM raised frame rates from about 33 to 63+ FPS and reduced GPU 3D load from up to 98% to around 60%. Turbo launchers drop the early fragment preamble override.
- **Win32 external interop on WDDM.** `VK_KHR_external_memory_win32` supports bidirectional `OPAQUE_WIN32` NT handle export/import and `D3D12_RESOURCE` import. `VK_EXT_external_memory_host` provides zero-copy import of eligible host allocations through QCT 4.49 KMD `ExistingSysMem`. `VK_KHR_external_semaphore_win32` and `VK_KHR_external_fence_win32` provide external synchronization.
- **Present IDs and waits.** `VK_KHR_present_id` and `VK_KHR_present_wait` cover DXGI and GDI on both backends and Native PM on WDDM. Completion tracks delivery to the presentation engine.
- **Native UBWC zero-copy presentation on WDDM.** Opt in with `TU_WSI_NATIVE_PM=1`. Eligible layered `WS_CHILD` windows with RGBA8 and ANGLE usage masks 23 and 151 present directly with `blit=0`. Both backends merge eligible misaligned RGBA8 staging uploads into one rectangle. WDDM also caches small transient buffer objects.

## WDDM benchmarks

| Benchmark | Result | Comparison |
| --- | --- | --- |
| AnTuTu v12.0.4 in MuMu | **1,410,782** total · **328,484** GPU · 248,214 UX | GPU score **12.1% higher** than Qualcomm stock Vulkan 1.1 (293,114) |
| LuDaShi in MuMu | **2,236,806** total · **1,625,722** GPU | |
| 3DMark Steel Nomad Light Vulkan | **1,074** cold (7.96 FPS) · **1,050** warm | Cold score **90.5%** of Qualcomm native **1,187** |

| AnTuTu v12.0.4 | LuDaShi | 3DMark Steel Nomad Light |
| --- | --- | --- |
| [![AnTuTu 1,410,782](docs/images/antutu-v12-1410k.jpg)](docs/images/antutu-v12-1410k.jpg) | [![LuDaShi 2,236,806](docs/images/ludashi-2236k.jpg)](docs/images/ludashi-2236k.jpg) | [![3DMark 1,074 at 7.96 FPS](docs/images/3dmark-snl-1074.jpg)](docs/images/3dmark-snl-1074.jpg) |

## Run one application

Extract the release ZIP and drag the application onto `turnip/vulkan/run-with-turnip.cmd`. Select Vulkan in the application and look for **Turnip Adreno (TM) 690**.

[Installation](docs/INSTALL.md) · [Build guide](docs/BUILD.md) · [Validation and release history](docs/EVIDENCE_INDEX.md)
