# MESA — PROJECT_CONTEXT.md

> 历史记录。2026-12-16 已修复 ARM64X 的 x64 入口表。下文中的旧路径、DLL 大小及 DZN 双清单配置仅供追溯。当前构建与单 ICD 用法见 [README](../README.md)。

## 1. 项目概述
- **目标**：在 Windows 11 ARM64 + Snapdragon 8cx Gen 3（SC8280XP / Adreno 690）上构建与维护基于 **Mesa 26.3.1** 的纯用户态开源图形栈（**Turnip Vulkan 1.3.363 ARM64X + Zink OpenGL 4.6 + DXVK 2.7.1 + vkd3d-proton 2.14.1**），通过高通 `libgsluser.dll` 直连 `qcdxkm8280.sys`。
- **与 GPU/NPU 项目的边界**：本目录仅负责 Mesa 用户态图形栈的编译、适配、部署与游戏/模拟器运行调优；不修改 Windows 内核驱动 `qcdxkm8280.sys`。

## 2. 当前已部署架构（已验证）
- **部署目录**：`C:\Program Files\Turnip\`
  - `vulkan\`：`vulkan_freedreno.dll`（**ARM64X 单一混合 DLL**，同时包含原生 ARM64 与 ARM64EC 视图）、`turnip_icd.json`、`run-with-turnip.cmd`、`run-with-turnip-turbo.cmd`
  - `opengl\`：`arm64`、`arm64ec`（Zink `OpenGL 4.6`，64 位生效；无 32 位 `libgsluser.dll` 故不支持 32 位 x86 Turnip/Zink）
  - `dxvk\`（x64, `2.7.1`）与 `vkd3d\`（x64, `2.14.1`）
- **着色器缓存**：`C:\Users\KarenKastlana\AppData\Local\Turnip\shader_cache`
- **工具箱与打包**：`C:\Users\KarenKastlana\AppData\Local\Turnip\Toolbox\`（新版工具箱已集成全局开关、进程级隔离启动/Turbo 模式、加速层部署与还原）；完整套件打包于 `D:\Antigravity\x2e-gpu-analysis\8cxGen3-GPU-Turnip-Suite-2026.zip`。
- **用户环境变量（当前配置）**：
  - `VK_DRIVER_FILES` / `VK_ICD_FILENAMES`：`C:\Program Files\Turnip\vulkan\turnip_icd.json`
  - `MESA_SHADER_CACHE_DIR`：`C:\Users\KarenKastlana\AppData\Local\Turnip\shader_cache`

## 3. 关键技术适配细节（已验证）
1. **Windows GSL 后端与 ABI 依赖**：
   - Turnip Windows 后端（`src/freedreno/vulkan/tu_knl_gsl.cc`）自动在 `DriverStore\FileRepository\qcdx8280*` 中发现并加载 `libgsluser.dll`（220 个 C 接口，无 PETrust 拦截）。
   - **`gsl_memdesc_t` ABI 约束**：Mesa `26.3.1` Turnip 强制依赖 **`31.0.14.0` 版 `libgsluser.dll`**；X1E `31.0.178.0` 版 `libgsluser.dll` 变更了 `gsl_memdesc_t` 布局导致不兼容。
2. **源码与构建环境**：
   - 本地源码树：`D:\Antigravity\turnip-8cx\src\mesa-26.3.1`（已同步至 GitHub 仓库 `KarenKastlana/mesa-8280xp-woa`）。
   - ARM64X 构建环境：VS 2022 Build Tools（`D:\VS2022BuildTools`，MSVC `14.44.35207` ARM64 + ARM64EC）+ `D:\LLVM\bin`（`clang-cl` / `lld-link` 23.1.7）+ Windows SDK `10.0.26100.0`；一键构建脚本位于仓库 `scripts/build-arm64x.ps1`。
3. **兼容性与性能分工**：
   - 通用安全默认（零环境变量）兼容 Eden 模拟器与日常应用；
   - 基准跑分冲分可通过 `run-with-turnip-turbo.cmd` 或工具箱 `[3]` 的 Turbo 模式临时开启 `TU_EARLY_PREAMBLE_PS=1` + `TU_MUTABLE_UBWC=1`。
