# Mesa Turnip for Snapdragon 8cx Gen 3

[Download GSL release (Latest)](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261221) · [WDDM Pre-release (`wddm` branch)](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-wddm-20261221) · [简体中文](README.zh-CN.md) · [Documentation](docs/README.md) · [Build from source](docs/BUILD.md)

**If a game asks for Vulkan 1.3 or an emulator shows broken graphics, try Turnip.** This project brings Mesa’s Vulkan driver to Windows 11 on Arm laptops with the Snapdragon 8cx Gen 3 (SC8280XP) and Adreno 690.

We built a Windows bridge that lets Mesa talk to the GPU through Qualcomm’s existing driver. Keep that driver installed. You can try Turnip with a single app before changing anything for your Windows account.

![Vulkan versions on the same Adreno 690. Qualcomm 1.1, Microsoft compatibility pack 1.2, Mesa Turnip 1.3.](docs/vulkan-en.svg)

On our MateBook E Go, Turnip meets the Vulkan 1.3 version requirement that the other two options fall short of. A higher version gives apps access to newer features. It doesn’t guarantee higher frame rates or fix every graphics bug.

## Will it help my app?

| What you see in graphics settings | What to do |
| --- | --- |
| **Vulkan** | Choose Vulkan, start the app with Turnip and check the picture and frame rate. |
| **OpenGL** | The included Zink libraries provide **OpenGL 4.6** through Vulkan on our test system. Follow the [OpenGL setup](docs/INSTALL.md#opengl-through-zink). |
| **DirectX only** | The Turnip switch alone has no effect. If the game also offers Vulkan, select it first. |

**Example · Eden emulator** — In an earlier ARM64 test of *Super Mario Odyssey* 1.3.0, the game reached **60 FPS** with correct colors and no visible screen corruption. Two experimental settings had caused startup crashes and swapped red and blue. We left both off by default. For Eden, choose **Vulkan** and use the **standard** launcher, not Turbo.

The **December 20 r2** GSL release fixes intermittent checkerboard artifacts observed in MuMu on Adreno 690 (`TU_A690_DRAW_SYNC`, on by default) while scoping the forced color cache clean strictly to color render passes with active color attachments — recovering **+5.76% FPS** in back-to-back 3DMark Steel Nomad Light runs (`6.953` → `7.354 FPS`) with no extra Turnip tuning variables.

An **experimental direct WDDM backend** (Qualcomm QCT 4.49, `-Backend wddm`) is also available on the [`wddm` branch](https://github.com/KarenKastlana/mesa-8280xp-woa/tree/wddm) and as a [Pre-release ZIP](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-wddm-20261221). It includes the same scoped A690 draw sync fix, multithreaded BO retirement fix, and opt-in Win32 external timeline semaphore / direct shared D3D12 2D `ROW_MAJOR` texture import (`TU_WDDM_EXTERNAL_SEMAPHORE=1`, `TU_WDDM_EXTERNAL_MEMORY=1`).

The **December 21 GSL and WDDM builds** address an Adreno 690 GPU hang by disabling LRZ fast clear, direction tracking and sysmem LRZ feedback on that GPU while retaining GMEM and binning LRZ feedback, UBWC and the shader cache. They add A690 waits before CCU maintenance and after compute dispatch. Akisaira’s gaokun3-dev/mesa fixes initialize `dynamic_offset_loc`, clamp and pad constant loads, and supply typed zero values for undefined ir3 phi sources.

In the verified MuMu run with zero `TU_*` environment variables, AnTuTu v12.0.4 scored **1,204,618 total**, **197,546 GPU** and **242,887 UX**. Master Lu also passed.

## Try it with one application

1. Download `mesa-turnip-26.3.1-8280xp-arm64x-20261221.zip` (GSL Latest) or `mesa-turnip-26.3.1-8280xp-arm64x-wddm-20261221.zip` (WDDM Pre-release) from [Releases](https://github.com/KarenKastlana/mesa-8280xp-woa/releases) and extract the entire archive.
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

On a HUAWEI MateBook E Go with the 8cx Gen 3, ARM64, ARM64EC and x64 clients each completed Vulkan compute and rendering workloads using both the **December 20 r2 GSL** build and the **December 20 WDDM** pre-release. In back-to-back 3DMark Steel Nomad Light Vulkan runs (`TU_A690_DRAW_SYNC` default ON), GSL r2 averaged **7.354 FPS** (+5.76% over the initial December 20 GSL build at 6.953 FPS / 1,002 points), and WDDM completed cleanly at **6.97–7.29 FPS** with 30/30 ARM64/ARM64EC/x64 external sync/memory and direct shared 2D texture tests passing.

A separate local suite build scored **1,082 points (8.02 FPS)** in 3DMark Steel Nomad Light Vulkan on the same machine. The two binaries differ. The [validation record](docs/EVIDENCE_INDEX.md) identifies the build used for each result.

## Source and credits

Start with the Mesa 26.3.1 release tarball. The [unified patch](patches/mesa-26.3.1-8280xp-woa.patch) and the [source overlay](mesa/) carry the same source changes. Apply either one, then follow the [build guide](docs/BUILD.md).

**KarenKastlana** is the project author. **Gemini** is a co-author. **GPT (OpenAI Codex)** contributed the ARM64EC entrypoint repair, build automation and Vulkan validation.

Based on [Mesa](https://www.mesa3d.org/), with changes adapted from [strongtz/mesa](https://github.com/strongtz/mesa) and [happyme531/mesa-turnip-windows](https://github.com/happyme531/mesa-turnip-windows). See the [porting notes](docs/PORTING.md) for attribution and upstream `docs/license.rst` and individual file headers for license terms.
