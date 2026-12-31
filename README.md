<h1 align="center">
  <img src="docs/images/turnip-banner.svg" width="100%" alt="Mesa Turnip · Snapdragon 8cx Gen 3 · Adreno 690">
</h1>

<p align="center">
  <a href="README.zh-CN.md">简体中文</a> ·
  <a href="docs/INSTALL.md">Install &amp; uninstall</a> ·
  <a href="docs/TROUBLESHOOTING.md">Troubleshooting</a> ·
  <a href="docs/README.md">Documentation</a>
</p>

Run **Vulkan 1.3.363** apps on Windows 11 on Arm with the Snapdragon 8cx Gen 3. Turnip connects Mesa to the Adreno 690 through the installed Qualcomm graphics driver. Both downloads include Zink for OpenGL.

![Vulkan support on the same Adreno 690 laptop: Qualcomm 1.1, Microsoft compatibility pack 1.2, Mesa Turnip 1.3](docs/vulkan-en.svg)

## Download

| Mesa 26.3.1 · 30 December 2026 | Which build should I use? |
| :--- | :--- |
| **[↓ Download WDDM (ZIP)](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/download/v26.3.1-8280xp-arm64x-wddm-20261230/mesa-turnip-26.3.1-8280xp-arm64x-wddm-20261230.zip)** | **Recommended** for most apps and games. |
| [↓ Download GSL (ZIP)](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/download/v26.3.1-8280xp-arm64x-20261230/mesa-turnip-26.3.1-8280xp-arm64x-20261230.zip) | Try this fallback if an app has trouble with WDDM. |

Each package uses one ARM64X driver for **ARM64, ARM64EC and x64** apps. Keep the Qualcomm graphics driver installed. [Release notes and checksums](docs/EVIDENCE_INDEX.md)

## Try it with one app

1. Extract the entire ZIP. Close the app and its launcher.
2. Drag the app’s `.exe` onto `turnip\vulkan\run-with-turnip.cmd`.
3. Select **Vulkan** in the app and look for **Turnip Adreno (TM) 690** as the rendering device.

This selects Turnip for that launch only. To enable it for your Windows account, run `Install-Turnip.bat`. [Toolbox, OpenGL setup and removal](docs/INSTALL.md)

## WDDM benchmarks

| AnTuTu v12.0.4 · MuMu | LuDaShi · MuMu | 3DMark Steel Nomad Light |
| :---: | :---: | :---: |
| **1,410,782** total | **2,236,806** total | **1,074** cold |
| 328,484 GPU · 248,214 UX | 1,625,722 GPU | 7.96 FPS · 1,050 warm |
| [![AnTuTu](docs/images/antutu-v12-1410k.jpg)](docs/images/antutu-v12-1410k.jpg) | [![LuDaShi](docs/images/ludashi-2236k.jpg)](docs/images/ludashi-2236k.jpg) | [![3DMark](docs/images/3dmark-snl-1074.jpg)](docs/images/3dmark-snl-1074.jpg) |

On this 8cx Gen 3, AnTuTu’s GPU score was **12.1% higher** than the stock Qualcomm Vulkan 1.1 score of 293,114. The cold 3DMark run reached **90.5%** of Qualcomm’s 1,187 points. Select a screenshot to see the full result.

**Seer in MuMu** · At 2K, a user reported that forcing GMEM raised frame rates from about 33 to over 63 FPS and reduced GPU 3D usage from a peak of 98% to around 60%. The default mode selects the rendering path automatically, so results can differ.

<details>
<summary><strong>Developer notes · Rendering, memory sharing and presentation</strong></summary>

- **Rendering.** Both backends use `tu_autotune` to select GMEM or system memory when `TU_DEBUG` is unset. Turbo launchers drop the early fragment preamble override.
- **Win32 interop.** WDDM supports bidirectional `OPAQUE_WIN32` memory sharing, `D3D12_RESOURCE` import, external semaphores and fences. Eligible host allocations can be imported without a copy through QCT 4.49 `ExistingSysMem`.
- **Presentation.** Both backends support `VK_KHR_present_id` and `VK_KHR_present_wait` on DXGI and GDI. WDDM also supports Native PM. Set `TU_WSI_NATIVE_PM=1` for zero-copy UBWC presentation on eligible layered RGBA8 child windows (ANGLE usage masks 23 and 151). [Requirements and completion timing](docs/PRESENT_WAIT.md)
- **Uploads.** Both builds merge eligible misaligned RGBA8 staging uploads. WDDM also caches small transient buffers.

</details>

## Build from source

Choose the [WDDM source](https://github.com/KarenKastlana/mesa-8280xp-woa/tree/wddm) on `wddm` or the [GSL source](https://github.com/KarenKastlana/mesa-8280xp-woa/tree/main) on `main`. Start with the Mesa 26.3.1 release tarball and follow the guide on your chosen branch.

[Build guide](docs/BUILD.md) · [Porting and credits](docs/PORTING.md) · [Validation record](docs/EVIDENCE_INDEX.md)
