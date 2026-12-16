# Mesa Turnip for Snapdragon 8cx Gen 3

[Download the Windows on Arm release](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261216) · [简体中文](README.zh-CN.md) · [Documentation](docs/README.md) · [Build from source](docs/BUILD.md)

Run Vulkan applications on **Adreno 690** with Mesa Turnip on Windows 11 on Arm. This port targets the Snapdragon 8cx Gen 3 (SC8280XP). It uses Qualcomm’s installed driver through `libgsluser.dll`, so keep the Qualcomm driver installed.

One ARM64X driver serves **ARM64, ARM64EC and x64** applications. All three use the same `turnip_icd.json` file.

## Try it with one application

1. Download `mesa-turnip-26.3.1-8280xp-arm64x-20261216.zip` from the [release assets](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261216) and extract the entire archive.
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

- **Turnip** provides Vulkan. For an installed copy, both `VK_DRIVER_FILES` and `VK_ICD_FILENAMES` point to `C:\Program Files\Turnip\vulkan\turnip_icd.json`.
- **Zink** runs OpenGL over Vulkan. The ZIP includes ARM64 and ARM64EC libraries. In toolbox option 4, choose D for x64 applications or E for ARM64.
- The toolbox also lists DXVK and vkd3d-proton. Those libraries are distributed separately from this ZIP.

## What we verified

On a HUAWEI MateBook E Go with the 8cx Gen 3, ARM64, ARM64EC and x64 clients each completed Vulkan compute and rendering workloads using the driver extracted from the December 16 release.

A separate local suite build scored **1,082 points (8.02 FPS)** in 3DMark Steel Nomad Light Vulkan on the same machine. The two binaries differ. The [validation record](docs/EVIDENCE_INDEX.md) identifies the build used for each result.

## Source and credits

Start with the Mesa 26.3.1 release tarball. The [unified patch](patches/mesa-26.3.1-8280xp-woa.patch) and the [source overlay](mesa/) carry the same 57 file changes. Apply either one, then follow the [build guide](docs/BUILD.md).

**KarenKastlana** is the project author. **Gemini** is a co-author. **GPT (OpenAI Codex)** contributed the ARM64EC entrypoint repair, build automation and Vulkan validation.

Based on [Mesa](https://www.mesa3d.org/), with changes adapted from [strongtz/mesa](https://github.com/strongtz/mesa) and [happyme531/mesa-turnip-windows](https://github.com/happyme531/mesa-turnip-windows). See the [porting notes](docs/PORTING.md) for attribution and upstream `docs/license.rst` and individual file headers for license terms.
