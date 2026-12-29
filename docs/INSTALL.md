# Installation and removal

[Documentation](README.md) · [中文使用说明](../README.zh-CN.md)

## Try one application

Extract the [GSL release ZIP](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261227) (or the [experimental WDDM pre-release ZIP](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-wddm-20261227)). From the directory containing `Install-Turnip.bat`, run the following in PowerShell, replacing the example path with the executable you want to launch.

```powershell
.\turnip\vulkan\run-with-turnip.cmd "C:\Apps\Viewer\Viewer.exe"
```

The script looks for a manifest beside itself first, then in the installed Vulkan directory. Keep the DLL and JSON together. An already running launcher may reuse its own environment, so exit it before trying again.

## Install for repeated use

Run `Install-Turnip.bat` and approve elevation. It installs the runtime under `C:\Program Files\Turnip`, copies the toolbox to `%LOCALAPPDATA%\Turnip\Toolbox` and creates a desktop shortcut. The final prompt controls user environment settings. Enter accepts **Y**. **N** skips that step and leaves any existing settings in place.

Toolbox option 1 writes the following values for the current Windows account. Option 2 clears all four. Save any previous settings first.

| Variable | Value when enabled |
| --- | --- |
| `VK_DRIVER_FILES` | `C:\Program Files\Turnip\vulkan\turnip_icd.json` |
| `VK_ICD_FILENAMES` | Same path for older loaders |
| `MESA_SHADER_CACHE_DIR` | `%LOCALAPPDATA%\Turnip\shader_cache` |
| `MESA_SHADER_CACHE_MAX_SIZE` | `2G` |

Restart the application and any parent launcher after switching. For per-app Vulkan use, choose option 3 and start with standard mode. Turbo enables only the experimental `TU_MUTABLE_UBWC=1` setting. Leave it off when diagnosing compatibility.

Windows uses Turnip's automatic GMEM and system memory selection when `TU_DEBUG` is unset or empty. Set `TU_DEBUG=sysmem` for a per-application fallback or `TU_DEBUG=gmem` to request GMEM where supported.

## OpenGL through Zink

Option 4 copies libraries into the selected application folder. Choose **D** for x64 or **E** for ARM64. Both deploy `opengl32.dll` and `libgallium_wgl.dll`. Zink uses the Vulkan device available to the application. Check [Vulkan selection](TROUBLESHOOTING.md) first.

The standalone release lacks the DXVK and vkd3d-proton libraries listed under A–C. The toolbox can report missing files for those choices.

## Undo changes

1. Close affected applications. If you used option 4, use option 5 on the same folder while its `_turnip_deployed.txt` and `_turnip_backup` are still present. Without the manifest, the restore routine falls back to a fixed list of DLL names and can remove unrelated files. Inspect the folder manually in that case.
2. To stop using the user-wide override, select option 2. Windows resumes its normal driver discovery, which can include other installed Vulkan implementations.
3. To remove the installation, save any personal files under the Turnip installation and toolbox directories before running `Uninstall-Turnip.bat`. It deletes both directories and the desktop shortcut and clears the four variables. Restore prior custom values manually if needed.

The December 22 GSL and WDDM builds disable LRZ feedback across all Adreno 690 render paths (`has_lrz_feedback = False`). LRZ fast clear and direction tracking remain disabled, and the A690 waits before CCU maintenance and after compute dispatch remain in place. Per-draw color cache cleaning defaults to off. Set `TU_A690_DRAW_SYNC=1` to opt in to the fallback.
