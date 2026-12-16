# MESA — EVIDENCE_INDEX.md

> 历史记录。2026-12-16 已修复 ARM64X 的 x64 入口表。下文中的旧路径、DLL 大小及 DZN 双清单配置仅供追溯。当前构建与单 ICD 用法见 [README](../README.md)。

- **源码与构建产物**：
  - 源码树：`D:\Antigravity\turnip-8cx\src\mesa-26.3.1`（对应 GitHub 仓库 `KarenKastlana/mesa-8280xp-woa`）
  - ARM64X 成品：`D:\Antigravity\turnip-8cx\build\turnip-arm64x\vulkan_freedreno.dll`（`13,588,480` 字节）+ `turnip_icd.json`
  - 系统部署目录：`C:\Program Files\Turnip\vulkan\vulkan_freedreno.dll`、`turnip_icd.json`、`run-with-turnip.cmd`、`run-with-turnip-turbo.cmd`（及 `opengl\`、`dxvk\`、`vkd3d\`）
  - 完整发布套件：`D:\Antigravity\x2e-gpu-analysis\8cxGen3-GPU-Turnip-Suite-2026.zip`
- **`vulkaninfo --summary` 实测**：`apiVersion = 1.3.363`, `driverVersion = 26.3.1`, `vendorID = 0x5143`, `deviceID = 0x6090000`, `deviceName = Turnip Adreno (TM) 690`, `DRIVER_ID_MESA_TURNIP`, `Mesa 26.3.1`。
- **GSL 接口与 ABI 事实**：`libgsluser.dll`（`31.0.14.0`）导出 220 个 C 接口；`gsl_library_open` / `gsl_device_open` / `gsl_device_getinfo` 实测返回 `chip_id = 0x06090000`。
- **最新实机验证证据（2026-12-14 / 12-15）**：
  - `vk_bench.exe`（ARM64X，零环境变量）：`EXIT:0`，`838.2 GFLOPS`，`62.7 FPS` @ 1080p。
  - `wsi_bench.exe`（ARM64X，零环境变量）：`EXIT:0`，`1148.2 FPS`（`0.87 ms/frame`，`present=0.01 ms`）。
  - `GLview`（64 位）Zink OpenGL 3.0–4.5：212–256 FPS PASS。
  - Eden ARM64（《超级马力欧 奥德赛》1.3.0）：零环境变量正常启动、颜色正常、无闪退。
  - 3DMark Steel Nomad Light（Vulkan）：
    - 画面清晰无花屏（抓帧 `frame_final00010.png` 及实机确认），冷/热缓存 `EXIT:0` 无退出崩溃；
    - 窗口 2560×1440：默认安全版 ARM64X `7.68–7.83 FPS`；开启 Turbo 参数冷机 `8.23–8.25 FPS`（~`1,112–1,114` 分，对比高通原生窗口 `8.3596 FPS` / ~`1,128` 分达 ~98.5%）；
    - 全屏 2560×1600：Turnip ~`8.24 FPS` vs 高通原生 `9.2076 FPS`（差距来自原生 `d3d12.dll + gsl_present` + `VK_EXT_full_screen_exclusive`）。
