# MESA — PROJECT_CONTEXT.md

## 1. 项目概述
- **目标**：在 Windows 11 ARM64 + Snapdragon 8cx Gen 3（Adreno 690）上构建与维护基于 **Mesa 26.3.1** 的纯用户态开源图形栈（**Turnip Vulkan 1.3.363 + Zink OpenGL 4.6 + DXVK 2.7.1 + vkd3d-proton 2.14.1**），通过高通 `libgsluser.dll` 直连 `qcdxkm8280.sys`。
- **与 GPU/NPU 项目的边界**：本目录仅负责 Mesa 用户态图形栈的编译、适配、部署与游戏/模拟器运行调优；不修改 Windows 内核驱动 `qcdxkm8280.sys`。

## 2. 当前已部署架构（已验证）
- **部署目录**：`C:\Program Files\Turnip\`
  - `vulkan\`：`turnip_icd.json`（ARM64）、`turnip_icd_arm64ec.json`（ARM64EC）、`turnip_icd_x64.json`（x64）、`vulkan_freedreno.dll`、`vulkan_freedreno_arm64ec.dll`、`vulkan_freedreno_x64.dll`
  - `opengl\`：`arm64`、`arm64ec`（Zink `OpenGL 4.6`，64 位生效；无 32 位 `libgsluser.dll` 故不支持 32 位 x86 Turnip/Zink）
  - `dxvk\`（x64, `2.7.1`）与 `vkd3d\`（x64, `2.14.1`）
- **着色器缓存**：`C:\Users\KarenKastlana\AppData\Local\Turnip\shader_cache`
- **工具箱与打包**：`C:\Users\KarenKastlana\AppData\Local\Turnip\Toolbox\`（含桌面快捷方式）；完整套件打包于 `D:\x2e-gpu-analysis\8cxGen3-GPU-Turnip-Suite-2026.zip`。
- **用户环境变量（当前配置）**：
  - `VK_DRIVER_FILES` / `VK_ICD_FILENAMES`：`C:\Program Files\Turnip\vulkan\turnip_icd.json;C:\Program Files\Turnip\vulkan\turnip_icd_arm64ec.json;C:\Program Files\WindowsApps\Microsoft.D3DMappingLayers_1.2608.3.0_arm64__8wekyb3d8bbwe\dzn_icd.x64.json`
  - 一键切换脚本：`D:\x2e-gpu-analysis\switch_vulkan.bat`（在 Mesa Turnip `26.3.1` 与原生 Qualcomm Vulkan `1.1.276` 间切换）。

## 3. 关键技术适配细节（已验证）
1. **Windows GSL 后端与 ABI 依赖**：
   - Turnip Windows 后端（`src/freedreno/vulkan/tu_knl_gsl.cc`）自动在 `DriverStore\FileRepository\qcdx8280*` 中发现并加载 `libgsluser.dll`（220 个 C 接口，无 PETrust 拦截）。
   - **`gsl_memdesc_t` ABI 约束**：Mesa `26.3.1` Turnip 强制依赖 **`31.0.14.0` 版 `libgsluser.dll`**；X1E `31.0.178.0` 版 `libgsluser.dll` 变更了 `gsl_memdesc_t` 布局导致不兼容。
2. **Vulkan 设备标识与 x64 探测兼容**：
   - Turnip 暴露 `Turnip Adreno (TM) 690`（`apiVersion = 1.3.363`, `driverVersion = 26.3.1`, `vendorID = 0x5143`, `deviceID = 0x6090000`, `deviceLUIDValid = false`）。
   - 因 `deviceLUIDValid = false` 且全局最初未含 x64 ICD，3DMark 的 x64 探测器 `adapter_info.exe` 曾报 `vulkan11Supported = false`；在 `VK_DRIVER_FILES` 末尾追加微软兼容包 `dzn_icd.x64.json` 后，x64 探测放行而 ARM64 进程仍自动走 Turnip。

## 4. 源码缺失说明（未知项）
- 原构建源码目录 `D:\turnip-8cx\src\mesa-26.3.1\` 目前在磁盘上**已不存在**（仅保留了编译部署产物于 `C:\Program Files\Turnip\` 与发布包 ZIP）。构建时使用的精确 Meson/Ninja 编译参数与本地补丁 diff **缺失（未知）**。
