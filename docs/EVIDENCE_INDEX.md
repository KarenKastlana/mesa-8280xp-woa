# Validation record

[Documentation](README.md) · [Troubleshooting](TROUBLESHOOTING.md)

Tests on 16 December 2026 used a HUAWEI MateBook E Go with Windows 11 on Arm, Snapdragon 8cx Gen 3 and Adreno 690. Two different builds were tested. Both report Vulkan 1.3.363, so the API version alone cannot identify the file.

## Reading the comparison

The README shows the Vulkan API versions reported by the Qualcomm driver (1.1), Microsoft DZN (1.2.359) and Turnip (1.3.363) on the test machine. These are feature levels, not speed measurements. We have no matched Microsoft-versus-Zink OpenGL benchmark.

Earlier project testing recorded OpenGL 4.6 with Zink and successful GLview 7.4 checks through OpenGL 4.5. In Eden ARM64, *Super Mario Odyssey* 1.3.0 reached 60 FPS in standard mode. The project tracked startup crashes to `TU_EARLY_PREAMBLE_PS` and swapped colors to `TU_MUTABLE_UBWC`. Both settings are off by default. These observations predate the December 16 release and do not isolate the effect of the Vulkan API version.

## GitHub release · 20261220

The [December 20 package](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261220) uses GSL. The Turnip DLL SHA-256 is `91ff120673d63061e3478a25c786eda2492288ce7dcbb558f66a2d82baf6a1a9`. ARM64, ARM64EC and x64 clients completed Vulkan compute, triangle rendering and Win32 presentation on the 8cx Gen 3 test system. The owner reported normal rendering in MuMu and **1,002 points** in one Steel Nomad Light Vulkan run with the same DLL after clearing the extra graphics tuning variables. The ZIP reuses the previous installer and Zink binaries.

## GitHub release · 20261216

The [release archive](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261216) was built from the Mesa 26.3.1 tarball with the repository patch and prepopulated Meson dependencies. The Turnip DLL was rebuilt. The installer and Zink binaries came from the previous package.

| File | SHA-256 |
| --- | --- |
| Release ZIP | `37dd11e52c10d6d1092f85bb9fd1c959f731ea4d022245b197fe2ed31ec7c492` |
| Extracted Vulkan DLL | `029eb1214aac9078deb52c05fa24dad5c8a57986ab7c1bdcaba3bbf404a38427` |

To check the extracted driver, open PowerShell in the folder containing the installer.

```powershell
Get-FileHash .\turnip\vulkan\vulkan_freedreno.dll -Algorithm SHA256
```

Each client used only the extracted `turnip_icd.json`. All three reported `Turnip Adreno (TM) 690` and completed compute and graphics work.

| Client architecture | Local 1080p rendering check |
| --- | ---: |
| ARM64 | 62.6 FPS |
| ARM64EC | 64.8 FPS |
| x64 | 64.0 FPS |

These are single runs of a local test program. The program is not bundled. The numbers establish that each client rendered frames and should not be used to rank architectures. The installer and OpenGL workloads were not rerun for this ZIP.

## Local suite · 3DMark Steel Nomad Light Vulkan

The locally installed DLL had SHA-256 `12b9894a054c5f26959aca4db59e5e996a0dad7b5d4b54a9cc99e85fcee1b91f`. The 3DMark Demo x64 front end launched the native ARM64 renderer with the Turnip manifest alone. The renderer loaded the installed Turnip DLL.

The saved result recorded **1,082 points** and **8.015234 FPS**. This verifies the single-ICD launch path for that installation. The previous 1,096-point run used a different configuration with DZN listed alongside Turnip. These runs do not establish a performance improvement or regression.
