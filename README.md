# Mesa Turnip for Snapdragon 8cx Gen 3

[Download GSL release (Latest)](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261223) · [WDDM Pre-release (`wddm` branch)](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-wddm-20261223) · [简体中文](README.zh-CN.md) · [Documentation](docs/README.md) · [Build from source](docs/BUILD.md)

**If a game asks for Vulkan 1.3 or an emulator shows broken graphics, try Turnip.** This project brings Mesa’s Vulkan driver to Windows 11 on Arm laptops with the Snapdragon 8cx Gen 3 (SC8280XP) and Adreno 690.

We built a Windows bridge that lets Mesa talk to the GPU through Qualcomm’s existing driver. Keep that driver installed. You can try Turnip with a single app before changing anything for your Windows account.

![Vulkan versions on the same Adreno 690. Qualcomm 1.1, Microsoft compatibility pack 1.2, Mesa Turnip 1.3.](docs/vulkan-en.svg)

On our MateBook E Go, Turnip meets the Vulkan 1.3 version requirement that the other two options fall short of. A higher version gives apps access to newer features. It doesn’t guarantee higher frame rates or fix every graphics bug.

## December 23, 2026 release

Both builds disable Adreno 690 LRZ feedback, fast clear and direction tracking, and default to `TU_A690_DRAW_SYNC=false`. The shader fixes include Akisaira’s [constant-load fix](https://github.com/gaokun3-dev/mesa/commit/eca2f80c) and [typed zero for undefined ir3 phi sources](https://github.com/gaokun3-dev/mesa/commit/40266521). Win32 WSI now propagates fence wait failures, skips failed frames, skips presentation after GetBuffer fails and synchronizes swapchain status under the acquire mutex. GSL preserves finite timeouts, checks ring waits against a five-second internal deadline and statically initializes the ring mutex. WDDM includes Bridge Cut #1 submission optimizations and swap-pop BO retirement with KMT destruction outside the retirement lock.

AC-powered SC8280XP / Adreno 690 results:

- 3DMark Steel Nomad Light Vulkan scored **1,009–1,030**, up to about **87%** of Qualcomm Vulkan 1.1 (**1,187**). With WDDM and `TU_A690_COMPUTE_WFI=0`, runs scored **1,024–1,027**.
- AnTuTu v12.0.4 in MuMu scored **1,330,974 total / 261,654 GPU / 239,621–246,644 UX** versus Qualcomm native **~1,338,000 / 293,114 / 206,388**.
- LuDaShi in MuMu scored **2,027,778–2,051,570 total / 1,458,787–1,481,437 GPU**.

Try `TU_DEBUG=gmem` for low-draw-count 2D or H5 games in Android emulators. For heavy mixed compute and graphics workloads, WDDM users can try `TU_A690_COMPUTE_WFI=0`. WDDM defaults to `true` and GSL always retains the post-dispatch wait.

## Will it help my app?

| What you see in graphics settings | What to do |
| --- | --- |
| **Vulkan** | Choose Vulkan, start the app with Turnip and check the picture and frame rate. |
| **OpenGL** | The included Zink libraries provide **OpenGL 4.6** through Vulkan on our test system. Follow the [OpenGL setup](docs/INSTALL.md#opengl-through-zink). |
| **DirectX only** | The Turnip switch alone has no effect. If the game also offers Vulkan, select it first. |

**Example · Eden emulator** — In an earlier ARM64 test of *Super Mario Odyssey* 1.3.0, the game reached **60 FPS** with correct colors and no visible screen corruption. Two experimental settings had caused startup crashes and swapped red and blue. We left both off by default. For Eden, choose **Vulkan** and use the **standard** launcher, not Turbo.

An **experimental direct WDDM backend** (Qualcomm QCT 4.49, `-Backend wddm`) is available on the [`wddm` branch](https://github.com/KarenKastlana/mesa-8280xp-woa/tree/wddm) and as a [Pre-release ZIP](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-wddm-20261223). It shares the same A690 and Win32 WSI fixes, adds Bridge Cut #1 submission optimizations and lock-free KMT BO retirement, and offers opt-in PM4 failure logging (`TU_WDDM_FAILURE_LOG`) plus Win32 external semaphore / shared D3D12 2D `ROW_MAJOR` texture import (`TU_WDDM_EXTERNAL_SEMAPHORE=1`, `TU_WDDM_EXTERNAL_MEMORY=1`).

## Try it with one application

1. Download `mesa-turnip-26.3.1-8280xp-arm64x-20261223.zip` (GSL Latest) or `mesa-turnip-26.3.1-8280xp-arm64x-wddm-20261223.zip` (WDDM Pre-release) from [Releases](https://github.com/KarenKastlana/mesa-8280xp-woa/releases) and extract the entire archive.
2. Close the application. Drag its executable onto `turnip\vulkan\run-with-turnip.cmd`.
3. Check the Vulkan device name in the application. On the test machine, it reads **Turnip Adreno (TM) 690** with **Vulkan 1.3.363**.

The launcher sets the driver for that process and its children. It leaves your Windows user settings alone. If the application has no device information screen, try the same launcher with Vulkan Caps Viewer. A device named `Microsoft Direct3D12` indicates Microsoft’s translation layer.

## Install and switch drivers

Run `Install-Turnip.bat` and approve the administrator prompt. The installer copies files to `C:\Program Files\Turnip` and creates a desktop toolbox shortcut.

| Goal | Action |
| --- | --- |
| Choose apps individually | Answer `N` at the installer prompt. Use toolbox option 3 to launch an app. |
| Enable Turnip for your Windows account | Answer `Y`, press Enter at the prompt, or use option 1. |
| Return to Windows driver selection | Use option 2. Fully exit and reopen the app and its launcher, including Steam. |
| Uninstall | Use option 5 for each game folder where you deployed libraries, then run `Uninstall-Turnip.bat`. |

**Before switching**, save any custom Vulkan driver or Mesa cache settings. The toolbox clears those variables when you disable Turnip. It does not restore previous values. The uninstaller removes the entire Turnip installation directory, including files you added. See [installation and removal](docs/INSTALL.md) for details.

## What the ZIP includes

- **Turnip** uses one ARM64X DLL for ARM64, ARM64EC and x64 apps. For an installed copy, both `VK_DRIVER_FILES` and `VK_ICD_FILENAMES` point to `C:\Program Files\Turnip\vulkan\turnip_icd.json`.
- **Zink** runs OpenGL over Vulkan. The ZIP includes ARM64 and ARM64EC libraries. In toolbox option 4, choose D for x64 applications or E for ARM64.
- The toolbox also lists DXVK and vkd3d-proton. Those libraries are distributed separately from this ZIP.

## What we verified

On an AC-powered HUAWEI MateBook E Go (Snapdragon 8cx Gen 3 / Adreno 690):
- **Automated suite (48/48 PASS)**: Both GSL and WDDM passed ARM64, ARM64EC, and x64 rendering and visible-window presentation/resize checks (triangle readback SHA-256 `38932e4666c6891f5eedcb96ac5a77b0acb30f814182debaf12d24f562525ff0`). WDDM passed 30/30 external-sharing matrix cases with `TU_WDDM_EXTERNAL_MEMORY=1` and `TU_WDDM_EXTERNAL_SEMAPHORE=1`.
- **Benchmarks & apps**: 3DMark Steel Nomad Light Vulkan scored **1,009–1,030** (vs Qualcomm native Vulkan 1.1 **1,187**); MuMu AnTuTu v12.0.4 completed without checkerboard artifacts at **1,330,974 total / 261,654 GPU / 239,621–246,644 UX**; MuMu LuDaShi scored **2,027,778–2,051,570 total / 1,458,787–1,481,437 GPU**; Seer ran at **2K and 60/90 FPS** with `TU_DEBUG=gmem`.

Earlier build baselines and detailed hashes are archived in the [validation record](docs/EVIDENCE_INDEX.md).

## Source and credits

Start with the Mesa 26.3.1 release tarball. The [unified patch](patches/mesa-26.3.1-8280xp-woa.patch) and the [source overlay](mesa/) carry the same source changes. Apply either one, then follow the [build guide](docs/BUILD.md).

**KarenKastlana** is the project author. **Gemini** is a co-author. **GPT (OpenAI Codex)** contributed the ARM64EC entrypoint repair, build automation and Vulkan validation.

Based on [Mesa](https://www.mesa3d.org/), with changes adapted from [strongtz/mesa](https://github.com/strongtz/mesa), [happyme531/mesa-turnip-windows](https://github.com/happyme531/mesa-turnip-windows), and **Akisaira**’s [gaokun3-dev/mesa](https://github.com/gaokun3-dev/mesa). See the [porting notes](docs/PORTING.md) for attribution and upstream `docs/license.rst` and individual file headers for license terms.
