# mesa-8280xp-woa

Mesa `26.3.1` (**Turnip Vulkan 1.3.363 + Zink OpenGL 4.6**) Windows on ARM port and patchset for **Qualcomm Snapdragon 8cx Gen 3 (SC8280XP / Adreno 690)** on **Windows 11 ARM64**, bridging userspace Vulkan/OpenGL through Qualcomm's `libgsluser.dll` to `qcdxkm8280.sys` — with **ARM64X single hybrid DLL** support (serving both ARM64 and x64 apps) and **no kernel driver modification / HVCI stays enabled**.

> **Status**: Public release — see [Releases](https://github.com/KarenKastlana/mesa-8280xp-woa/releases) for prebuilt ARM64X Turnip + Zink binaries and one-click installer.

## Authors & Credits

- **KarenKastlana**
- **Gemini** (Co-author)
- Based on upstream [Mesa 26.3.1](https://www.mesa3d.org/) (MIT License)
- Includes 7 cherry-picked/adapted patches from `strongtz/mesa` and `happyme531/mesa-turnip-windows` (see [docs/PROJECT_STATUS.md](docs/PROJECT_STATUS.md))

## Key Highlights (2026-12-15)

- **Original Windows GSL Backend (`tu_knl_gsl.cc`)**: Bridges Turnip directly to Qualcomm's `libgsluser.dll` on SC8280XP (Adreno 690, `chip_id = 0x06090000`).
- **ARM64X Single Hybrid DLL**: Built with VS 2022 Build Tools + `clang-cl` + `lld-link /machine:arm64x`, producing a single `vulkan_freedreno.dll` serving both native ARM64 and x64 processes.
- **Windows Exit Crash Fix (`0xC0000005`)**: Fixed upstream `util_barrier_wait` / `util_queue_finish` race conditions on Windows (`u_thread.c`, `u_queue.c`).
- **Adreno 690 Rendering & Performance Defaults**: Zero-env-var `sysmem` default (eliminating heavy-load GMEM artifacts), 8 native Adreno 690 `magic_raw` register overrides, `TU_DS_UBWC`, `TU_FIBERS_4X`, `TU_VSC_LARGE`, `TU_FORCE_THREAD128`, `TU_CCU_CONCURRENT=2`, and Windows IR3 disk cache enabled.
- **Game/Emulator Compatibility**: Safe defaults verified with Eden ARM64 (*Super Mario Odyssey* — clean launch, accurate colors, 60 FPS), with optional Turbo env flags (`TU_EARLY_PREAMBLE_PS=1`, `TU_MUTABLE_UBWC=1`) for benchmarking.

## Benchmarks (HUAWEI MateBook E Go / SC8280XP / Adreno 690)

| Workload | Turnip `26.3.1` (ARM64X) | Qualcomm Native | Notes |
| :--- | :--- | :--- | :--- |
| **3DMark Steel Nomad Light** (3DMark UI Launch, Verified `2026-12-15`) | **`1,096` pts (`8.12 FPS`)** | `1,108` pts (DX12) / `1,219` pts (VK) | **+26.5%** vs old Turnip (`866` pts), zero artifacts |
| **3DMark Steel Nomad Light** (2560×1440 Windowed, Safe Default) | `7.68–7.83 FPS` | `8.36 FPS` (~1,128 pts) | Zero artifacts, `EXIT:0` |
| **3DMark Steel Nomad Light** (2560×1440 Windowed, Turbo) | **`8.23–8.25 FPS` (~1,112–1,114 pts)** | `8.36 FPS` (~1,128 pts) | **~98.5%–98.7%** of native |
| **3DMark Steel Nomad Light** (2560×1600 Fullscreen) | `~8.24 FPS` | `9.21 FPS` (~1,243 pts) | Gap due to D3D11/DXGI vs D3D12 zero-copy WSI |
| **OpenGL 4.6 (Zink)** — GLview 7.4 (64-bit, 3.0–4.5) | `212–256 FPS` PASS | — | Runs via `vulkan-1.dll` |
| **Eden ARM64** (*Super Mario Odyssey*) | **60 FPS** | — | Zero env vars, no artifacts/crashes |
| **`vk_bench.exe` / `wsi_bench.exe`** | `838.2 GFLOPS` / `1148.2 FPS` | — | `EXIT:0` |

## 3DMark UI Launch Tip (Zero Code Changes)

Set both `VK_DRIVER_FILES` and `VK_ICD_FILENAMES` to:

```text
C:\Program Files\Turnip\vulkan\turnip_icd.json;C:\Program Files\WindowsApps\Microsoft.D3DMappingLayers_1.2608.3.0_arm64__8wekyb3d8bbwe\dzn_icd.x64.json
```

`adapter_info.exe` (x64) passes `vulkan11Supported: true` via `dzn_icd.x64.json`, while the native ARM64 `3DMarkSteelNomad.exe` automatically skips the x64 ICD and renders directly on the ARM64X Turnip DLL (restart Steam after updating env vars).

## Repository Structure

- `mesa/` — Modified/added source and Meson build files (`meson.options`, `src/freedreno/vulkan/meson.build`, `tu_knl_gsl.cc`, and all SC8280XP/Windows fixes) on top of upstream `mesa-26.3.1.tar.xz`.
- `patches/mesa-26.3.1-8280xp-woa.patch` — Unified C/C++ source patch against upstream `mesa-26.3.1.tar.xz` (note: also copy `mesa/meson.options` and `mesa/src/freedreno/vulkan/meson.build` for `-Dfreedreno-kmds=gsl`).
- `build-config/` — Native MSVC `clang-cl` configs for ARM64X (`arm64-msvc.ini`, `arm64ec-msvc.ini`) and legacy `llvm-mingw` cross-compilation files (`arm64ec-mingw-cross.txt`, `x86_64-mingw-cross.txt`).
- `scripts/` — ARM64X build & link automation (`build-arm64x.ps1`, `gen_arm64x.py`), process-scoped launchers (`run-with-turnip.cmd`, `run-with-turnip-turbo.cmd`), and the desktop management toolbox (`Turnip_8cx_Toolbox.ps1`).
- `docs/` — Detailed project status, architecture context, decisions, and evidence logs ([docs/PROJECT_STATUS.md](docs/PROJECT_STATUS.md)).

## Applying the Patch & Building ARM64X

```bash
tar -xf mesa-26.3.1.tar.xz
cd mesa-26.3.1
git apply /path/to/patches/mesa-26.3.1-8280xp-woa.patch
cp /path/to/mesa/meson.options ./meson.options
cp /path/to/mesa/src/freedreno/vulkan/meson.build ./src/freedreno/vulkan/meson.build
```

To build the single hybrid **ARM64X** `vulkan_freedreno.dll` on Windows 11 ARM64 (requires VS 2022 Build Tools ARM64/ARM64EC + LLVM `clang-cl`/`lld-link` 22+ + Windows SDK 26100+):

```powershell
.\scripts\build-arm64x.ps1 -MesaSrc "D:\path\to\mesa-26.3.1" -BuildRoot "D:\path\to\build"
```

## License

This repository contains patches and build configurations for [Mesa](https://www.mesa3d.org/), licensed under the MIT License (and other compatible open-source licenses as documented in upstream Mesa's `docs/license.rst`).
