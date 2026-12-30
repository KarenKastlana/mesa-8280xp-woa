# Validation record

[Documentation](README.md) · [Troubleshooting](TROUBLESHOOTING.md)

Tests on 16 December 2026 used a HUAWEI MateBook E Go with Windows 11 on Arm, Snapdragon 8cx Gen 3 and Adreno 690. Two different builds were tested. Both report Vulkan 1.3.363, so the API version alone cannot identify the file.

## December 30, 2026 milestone

WDDM is the official recommended release. GSL is the legacy fallback. Both packages use Vulkan 1.3.363 on Adreno 690 and a relative ARM64X ICD manifest for all three client architectures.

| Backend | Release | Turnip DLL SHA-256 |
| --- | --- | --- |
| WDDM Official | [20261230 WDDM](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-wddm-20261230) | `107237724437f7c50e8268e248b35429e79993e89b0e27e0e095f8bce9b84f73` |
| GSL fallback | [20261230 GSL](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261230) | `7d66db4265ada07848ad0db6a5c81bd5529bed4909facaea3e5b25be5b7dc5b6` |

Both backends passed compute, triangle readback and visible Win32 presentation with `TU_DEBUG` unset on ARM64, ARM64EC and x64. The triangle readback SHA-256 was `38932e4666c6891f5eedcb96ac5a77b0acb30f814182debaf12d24f562525ff0`. GSL passed 30 targeted processes, ten per architecture. These cover compute and triangle rendering, visible presentation, 15 LRZ subcases per architecture, 4/60-byte offset staging uploads, and six present-ID configurations (DXGI, GDI, synchronous presentation, surface loss, extension opt-out and a 20-image mailbox swapchain).

The verified WDDM DLL comes from `010de0f`. Its regression logs record 40 standard, 12 interop, 7 supplemental, 21 present-wait and 9 layered child presentation passes. For each architecture, layered RGBA8 ANGLE usage 23 and 151 matched desktop and image readback pixels with `TU_WSI_NATIVE_PM=1` and `blit=0`.

The WDDM benchmarks and screenshots are in the [release overview](../README.md#wddm-benchmarks). The 12.1% AnTuTu uplift compares GPU scores (328,484 versus 293,114 on stock Qualcomm Vulkan 1.1). The 90.5% 3DMark comparison uses the cold score (1,074 versus 1,187 native). The Seer comparison is a reported 2K forced-GMEM run. See the [presentation guide](PRESENT_WAIT.md) for backend settings and test details.

## December 27, 2026 release

GSL passed 6/6. WDDM passed 6/6 render and visible-window checks, 30/30 external-sharing matrix checks, 3/3 external-fence checks and the default LRZ suite. Each backend used a single ARM64X ICD across ARM64, ARM64EC and x64. The default tests ran with zero `TU_*` variables. Triangle readback SHA-256 was `38932e4666c6891f5eedcb96ac5a77b0acb30f814182debaf12d24f562525ff0`.

| Backend | ZIP | DLL SHA-256 | ZIP SHA-256 |
| --- | --- | --- | --- |
| GSL Stable | [mesa-turnip-26.3.1-8280xp-arm64x-20261227.zip](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261227) | `3e73ebac56be4d9b979d68125e42a651284e68e1f2fb1a2d756f79b89cf77f8c` | `2e58843e73f63041e9467dc217d83af6c030ab03e3f681328fc46d6d61c21e0b` |
| WDDM Preview | [mesa-turnip-26.3.1-8280xp-arm64x-wddm-20261227.zip](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-wddm-20261227) | `6791235ab879c5b1804ef18f32b07a6a6f1e6e1a969632dd3748a0c305a7a572` | `b650674e5fd32bd67ac87235cdb68a62bc3671e6e60229df5e0a920c2861d939` |

The release enabled LRZ fast clear, direction tracking and feedback by default on Adreno 690 and added ordered LRZ flushing. It propagated Win32 fence failures to swapchain status. WDDM Preview enabled external memory, semaphores and fences by default and offered opt-in Native PM. Its combined paging wait improved BO allocation by 21–26% in the measured workload.

Milestone benchmark results from the project’s test runs

- 3DMark Steel Nomad Light Vulkan · **1,039–1,041** at **7.70–7.72 FPS**, about **88%** of native **1,187**.
- MuMu LuDaShi · **2,173,588 total / 1,587,978 GPU**.
- MuMu AnTuTu · **1,330,974 total / 261,654 GPU / 246,644 UX**.

Backport revisions in application order · `313ddd8588`, `618abf0fd2`, `51020e05a9`, `08754fd1df`, `02331500d5`, `9f2c8896c8`, `1200b48b1b`, `923686d15f`, `680fc63f05`, `d1ceff6dcc`, `4c745d5d01`, `693ec8a2c1`, `ab82c1be75`, `1eff05051e`, `952d22d4e0`, `5eec0f9bee`, `e3a4070094`.

## December 23, 2026 release

The supplied Phase 1+2 validation logs record 48 passing cases across ARM64, ARM64EC and x64, including rendering and visible presentation for both ICDs. WDDM external-sharing cases used the extension opt-ins.

| Backend | Tag | Package | DLL SHA-256 | ZIP SHA-256 |
| --- | --- | --- | --- | --- |
| GSL | [v26.3.1-8280xp-arm64x-20261223](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261223) | `mesa-turnip-26.3.1-8280xp-arm64x-20261223.zip` | `42A47B3D648DC3DA7548A575BE9206927BBEE15523D0C1C7D145325176127465` | `A63FA04C31A0A7D61CC7D0CA6E1D181A794C821BCDE71DFC5278A1CCDDB45190` |
| WDDM | [v26.3.1-8280xp-arm64x-wddm-20261223](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-wddm-20261223) | `mesa-turnip-26.3.1-8280xp-arm64x-wddm-20261223.zip` | `3A5801DB65B0A93255DC3425896545A381733F8647C38C01C8D77C9510585050` | `098F0D30AF7BFDDAFECFF636FB0BC757E362CAE67D3292B355B0CB6BAFAB3C6F` |

AC-powered SC8280XP / Adreno 690 results:

- 3DMark Steel Nomad Light Vulkan scored **1,009–1,030**, up to about **87%** of Qualcomm Vulkan 1.1 (**1,187**). With WDDM and `TU_A690_COMPUTE_WFI=0`, runs scored **1,024–1,027**.
- AnTuTu v12.0.4 in MuMu scored **1,330,974 total / 261,654 GPU / 239,621–246,644 UX** versus Qualcomm native **~1,338,000 / 293,114 / 206,388**.
- LuDaShi in MuMu scored **2,027,778–2,051,570 total / 1,458,787–1,481,437 GPU**.

Try `TU_DEBUG=gmem` for low-draw-count 2D or H5 games in Android emulators. For heavy mixed compute and graphics workloads, WDDM users can try `TU_A690_COMPUTE_WFI=0`. WDDM defaults to `true` and GSL always retains the post-dispatch wait.

## Reading the comparison

The README shows the Vulkan API versions reported by the Qualcomm driver (1.1), Microsoft DZN (1.2.359) and Turnip (1.3.363) on the test machine. These are feature levels, not speed measurements. We have no matched Microsoft-versus-Zink OpenGL benchmark.

Earlier project testing recorded OpenGL 4.6 with Zink and successful GLview 7.4 checks through OpenGL 4.5. In Eden ARM64, *Super Mario Odyssey* 1.3.0 reached 60 FPS in standard mode. The project tracked startup crashes to `TU_EARLY_PREAMBLE_PS` and swapped colors to `TU_MUTABLE_UBWC`. Both settings are off by default. These observations predate the December 16 release and do not isolate the effect of the Vulkan API version.

## Local release builds · 20261222

The December 22 GSL and WDDM builds disable LRZ feedback across all Adreno 690 render paths (`has_lrz_feedback = False`). LRZ fast clear and direction tracking remain disabled, and the A690 waits before CCU maintenance and after compute dispatch remain in place. Per-draw color cache cleaning defaults to off. Set `TU_A690_DRAW_SYNC=1` to opt in to the fallback. The builds include Akisaira’s constant-load clamping and padding fix (`eca2f80c`) and typed zero for undefined ir3 phi sources (`40266521`).

In reported MuMu testing, AnTuTu v12.0.4 completed without checkerboard artifacts and scored **1,330,974 total**, **261,654 GPU** (**121,998 Marooned**, **139,656 Coastline**) and **239,621 UX**. The GPU score rose **32.5%** from 197,546. Seer ran at **2K and 60/90 FPS** without checkerboard artifacts.

GSL passed ARM64, ARM64EC and x64 compute, triangle rendering and Win32 presentation with zero `TU_*` variables. All three detected Turnip Adreno (TM) 690 and produced triangle readback SHA-256 `38932e4666c6891f5eedcb96ac5a77b0acb30f814182debaf12d24f562525ff0`. WDDM passed 6/30 with zero `TU_*` variables. The 24 external-sharing cases require extension opt-ins. The suite passed 30/30 with `TU_WDDM_EXTERNAL_MEMORY=1` and `TU_WDDM_EXTERNAL_SEMAPHORE=1`.

| Backend | Release tag | DLL SHA-256 | ZIP bytes | ZIP SHA-256 |
| --- | --- | --- | ---: | --- |
| GSL | `v26.3.1-8280xp-arm64x-20261222` | `2e4ddbb3ed2166a3d4d0351257aefbea3a693b2646ea71afc18d90b344f89c5d` | 15,056,894 | `374dabb58c77143c87b821f539efef007ab06ffb9fa64f93db4f6f8f73455e90` |
| WDDM | `v26.3.1-8280xp-arm64x-wddm-20261222` | `c536d38c4607b2a1c6daa5aad1ca733f5ca8adf1e0800cd14f9dc170b1c6a52f` | 15,067,995 | `a49753be44832cd5bbf975174415407e1e5b8d1c1ef3b7309f738065cd58c6eb` |

## GitHub releases · 20261221

Both the [December 21 GSL release](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261221) (`main`) and the [December 21 experimental WDDM pre-release](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-wddm-20261221) (`wddm`) include the Adreno 690 LRZ hang fix (disabling `enable_lrz_fast_clear`, `has_lrz_dir_tracking`, and sysmem-only LRZ feedback while keeping GMEM/binning LRZ feedback, UBWC, and shader cache enabled) plus Akisaira’s [gaokun3-dev/mesa](https://github.com/gaokun3-dev/mesa) fixes (`eca2f80c` and `40266521`).

| Artifact | SHA-256 |
| --- | --- |
| GSL Release ZIP (`20261221`) | `e1e6ce4aab5ab5cc3b66231b7b8d33729b9589307fc9be365261486e1736ba1a` |
| GSL `vulkan_freedreno.dll` | `4604a5d8cfb3271320d37775b7fa7482f092f3c79b8d3849040cf60ba63d348f` |
| WDDM Pre-release ZIP (`20261221`) | `c0f7571d9337371bc42c5ff9c8fca9bcc3a07bfa580ae767ef4b347cefddb6d9` |
| WDDM `vulkan_freedreno.dll` | `384736ac6739a6820c7719d88ae82eafb39d733bc096690da6165056764dee42` |

- **3-arch smoke (GSL & WDDM)**: ARM64, ARM64EC, and x64 clients all detected `Turnip Adreno (TM) 690` (Vulkan 1.3.363) and passed compute, triangle rendering (identical readback hash `38932e4666c6891f5eedcb96ac5a77b0acb30f814182debaf12d24f562525ff0`), and Win32 presentation.
- **WDDM 30-test suite**: **30/30 PASS** across ARM64, ARM64EC, x64, and cross-process external sync/memory and direct shared 2D `ROW_MAJOR` texture tests.
- **MuMu benchmarks (WDDM, zero `TU_*` env vars)**: AnTuTu v12.0.4 passed cleanly with **1,204,618 total** (**197,546 GPU** — Marooned `106,870` / Coastline `90,676`; **537,219 CPU**; **226,966 MEM**; **242,887 UX**), and Master Lu also passed.

## GitHub releases · 20261220-r2 & WDDM 20261220

- [GSL 20261220-r2](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261220-r2): Scoped `TU_A690_DRAW_SYNC` color-cache clean to active color render passes; back-to-back 3DMark Steel Nomad Light Vulkan averaged **7.354 FPS** (+5.76% vs `6.953 FPS` on initial 20261220 GSL).
- [WDDM 20261220](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-wddm-20261220): Initial experimental WDDM pre-release; 3DMark Steel Nomad Light Vulkan **6.97–7.29 FPS**, 30/30 WDDM tests PASS.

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
