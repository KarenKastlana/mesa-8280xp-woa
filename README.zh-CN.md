# 适用于骁龙 8cx Gen 3 的 Mesa Turnip

[GSL Stable](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261227) · [WDDM Preview](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-wddm-20261227) · [English](README.md) · [文档](docs/README.md)

为 Windows 11 Arm 上的 Adreno 690 提供 Mesa Vulkan 1.3。请保留高通显卡驱动。发布包包含用于 OpenGL 的 Zink。

## 2026 年 12 月 27 日发布

- 回移 Mesa 26.3.2、26.3.3 和 main 的 17 项修复，包含 Akisaira 的 `e3a40700`。
- Adreno 690 默认开启 LRZ 快速清除、方向跟踪和反馈。Turnip 为反馈分配快速清除元数据，并在二级命令缓冲区检查快速清除条件。`FD_LRZ_FLUSH` 后执行 WFI，确保后续命令按序执行。
- Win32 WSI 传递栅栏等待失败、跳过失败帧并同步交换链状态。
- WDDM 预览版保留 Bridge Cut #1 和 swap-pop BO 回收，并在锁外销毁 KMT 对象。合并 `MapGpuVirtualAddress` 和 `MakeResident` 的分页等待后，实测 BO 分配提速 21–26%。可通过 `TU_WDDM_PROFILE=1` 采集数据。
- WDDM 默认开启 Win32 外部内存、信号量和栅栏。`TU_WSI_NATIVE_PM=1` 可试用经 `IPresentationManager` 实现的原生 UBWC 呈现。

### 实测性能

- 3DMark Steel Nomad Light Vulkan · **1,039–1,041 分**，**7.70–7.72 FPS**，约为原生 **1,187 分**的 **88%**。
- MuMu 鲁大师 · **总分 2,173,588 / GPU 1,587,978**。
- MuMu 安兔兔 · **总分 1,330,974 / GPU 261,654 / UX 246,644**。

## 为单个应用启用

下载并解压发布 ZIP，将程序拖到 `turnip/vulkan/run-with-turnip.cmd`，在程序中选择 Vulkan 并确认设备为 **Turnip Adreno (TM) 690**。参见[安装指南](docs/INSTALL.md)、[构建指南](docs/BUILD.md)和[验证记录](docs/EVIDENCE_INDEX.md)。
