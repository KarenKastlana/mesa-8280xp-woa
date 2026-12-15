# MESA — PROJECT_STATUS.md

## 1. 当前版本与运行状态（已验证）
- **版本**：Mesa `26.3.1` (`Turnip Adreno (TM) 690`, Vulkan `1.3.363`, Conformance `1.4.6.1`)
- **部署完整性**：`vulkaninfo --summary` 正常枚举 `GPU0: Turnip Adreno (TM) 690`；与 `qcdx8280-2026.inf`（`oem76.inf`）中的 `31.0.14.0` `libgsluser.dll` 配合正常。

## 2. 实机测试结果（已验证）
1. **OpenGL 4.6（Zink over Turnip）**：`GLview Extensions Viewer 7.4`（64 位）实测 3.0–4.5 测试 212–256 FPS 通过；32 位应用（如 `glcapsviewer 1.1`）因无 32 位 `libgsluser.dll` 回退到系统 OpenGL 4.2（`GLon12`）。
2. **Switch 模拟器（Eden ARM64，`D:\Eden-Windows-ef22d01ad2-arm64-clang-standard\eden.exe`）**：
   - Eden ARM64 版未编译 `RendererOpenGL`，走原生 Turnip Vulkan；
   - 优化后配置（`gpu_accuracy=0`, 掌机模式 `720p`, 关闭调试日志，恢复 `FIFO` 等安全默认）下，《超级马力欧 奥德赛》（含 `1.3.0.nsp` 与系统简体中文修正）除新着色器编译瞬间外**稳定 60 FPS**。
3. **3DMark Steel Nomad Light (Vulkan)**：
   - 使用 Turnip `26.3.1` 跑分仅 **`866` / `878` 分（6.42 FPS）且出现花屏**；
   - 对比原生高通 Vulkan `1.1.276` 为 **`1219` 分无花屏**（DX12 为 `1108` 分）。

## 3. 推论与未解决问题
- **推论**：3DMark Steel Nomad Light 下 Turnip 花屏与低分，推测源于 Adreno 690 特有双倍后端 Multi-bin / UBWC 宏块对齐 / LRZ 参数表在开源社区缺乏实机精调，以及 Windows 上通过 `libgsluser.dll` 借壳提交带来的同步与回退 `Sysmem` 带宽开销（**未在 Mesa 源码层通过调试变量实测验证**）。
- **未解决问题**：
  1. Mesa `26.3.1` 源码树（原 `D:\turnip-8cx`）当前已不在磁盘，若需继续二次开发或升级，需重新拉取源码。
  2. 尚未实测 `TU_DEBUG` 环境变量（如 `noubwc` / `nolrz` / `sysmem`）对 Adreno 690 重负载花屏的具体影响。
  3. `turnip_icd_x64.json` 虽然存在，但因 `deviceLUIDValid = false` 无法直接通过 3DMark `adapter_info.exe` LUID 校验。
