# MESA — EVIDENCE_INDEX.md

- **部署与验证产物**：
  - `C:\Program Files\Turnip\vulkan\turnip_icd.json`、`turnip_icd_arm64ec.json`、`turnip_icd_x64.json`
  - `C:\Program Files\Turnip\opengl\`、`dxvk\`、`vkd3d\`
  - `D:\x2e-gpu-analysis\8cxGen3-GPU-Turnip-Suite-2026.zip`（270.3 MB, 85 文件）
  - `D:\x2e-gpu-analysis\switch_vulkan.bat`
- **`vulkaninfo --summary` 实测**：`apiVersion = 1.3.363`, `driverVersion = 26.3.1`, `vendorID = 0x5143`, `deviceID = 0x6090000`, `deviceName = Turnip Adreno (TM) 690`, `deviceLUIDValid = false`, `DRIVER_ID_MESA_TURNIP`, `Mesa 26.3.1`。
- **GSL 接口与 ABI 事实**：`libgsluser.dll`（`31.0.14.0`）导出 220 个 C 接口；`gsl_library_open` / `gsl_device_open` / `gsl_device_getinfo` 实测返回 `chip_id = 0x06090000`。
- **应用实测证据**：
  - `GLview`（64 位）Zink OpenGL 3.0–4.5：212–256 FPS PASS。
  - Eden ARM64（`C:\Users\KarenKastlana\AppData\Roaming\eden\log\eden_log.txt` & `config\qt-config.ini`）：`Turnip Adreno (TM) 690` 跑《超级马力欧 奥德赛》稳 60 FPS。
  - 3DMark 结果归档（`C:\Users\KarenKastlana\Documents\3DMark\3DMark-SteelNomadLight-866-20261208015750.3dmark-result` 等）：Turnip 得分 `866`/`878`（6.42 FPS）伴随花屏。
