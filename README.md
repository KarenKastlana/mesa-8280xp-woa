# mesa-8280xp-woa

Mesa `26.3.1` (Turnip Vulkan + Zink OpenGL) port and patches for **Qualcomm Snapdragon 8cx Gen 3 (SC8280XP / Adreno 690)** on **Windows 11 ARM64 (WoA)**, bridging userspace Vulkan/OpenGL through Qualcomm's `libgsluser.dll` to `qcdxkm8280.sys`.

> **Status**: Private working repository for reviewing changes and preparing for future open-source release.

## Authors

- **KarenKastlana**
- **Gemini** (Co-author)

## Repository Structure

- `mesa/` — The 39 files modified/added on top of upstream `mesa-26.3.1.tar.xz` (see the commit history for the exact diff against upstream Mesa `26.3.1`).
  - Key additions/changes:
    - `src/freedreno/vulkan/tu_knl_gsl.cc` (+1775 lines): Windows GSL backend for Turnip via `libgsluser.dll`
    - `src/vulkan/wsi/wsi_common_win32.cpp` (+617 lines): Win32 WSI support updates
    - `src/freedreno/vulkan/tu_device.cc`, `tu_cmd_buffer.cc`, `tu_shader.cc`, `tu_clear_blit.cc`, `tu_common.h`, `tu_image.cc`, `tu_lrz.cc`, `tu_wsi.cc`, etc.
    - `src/freedreno/ir3/*`, `src/freedreno/common/*`, `src/util/*`, `src/vulkan/util/*`
- `patches/mesa-26.3.1-8280xp-woa.patch` — Unified patch against upstream `mesa-26.3.1.tar.xz` (`39 files changed, 2786 insertions(+), 147 deletions(-)`).
- `build-config/` — MinGW cross-compilation files (`arm64ec-mingw-cross.txt`, `x86_64-mingw-cross.txt`).
- `docs/` — Project context, status, decisions, and evidence notes for the SC8280XP Mesa stack.

## Applying the Patch to Upstream Mesa 26.3.1

```bash
tar -xf mesa-26.3.1.tar.xz
cd mesa-26.3.1
git apply /path/to/patches/mesa-26.3.1-8280xp-woa.patch
```

## License

This repository contains patches and build configurations for [Mesa](https://www.mesa3d.org/), which is licensed under the MIT License (and other compatible open-source licenses as documented in upstream Mesa's `docs/license.rst`).
