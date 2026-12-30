# 适用于骁龙 8cx Gen 3 的 Mesa Turnip

[WDDM 正式推荐版 · 最新](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-wddm-20261230) · [GSL 旧版 · 稳定备选](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/tag/v26.3.1-8280xp-arm64x-20261230) · [English](README.md) · [文档](docs/README.md)

适用于 Windows 11 on Arm 和 Adreno 690 的 Mesa Vulkan 1.3.363。一个 ARM64X 驱动支持 ARM64、ARM64EC 和 x64 客户端。两个发行包均包含用于 OpenGL 的 Zink，并依赖系统已安装的高通显卡驱动。

## 2026 年 12 月 30 日里程碑发布

**WDDM 结束预览，成为正式推荐后端，并标记为 GitHub 最新版本（Latest）。** GSL 继续作为稳定的旧版备选提供。

- **Windows 自动渲染模式。** 两个后端在未设置 `TU_DEBUG` 时，均恢复由 `tu_autotune` 自动选择 GMEM 或 Sysmem。用户报告在 MuMu 以 2K 运行《赛尔号巅峰之战》时，显式启用 GMEM 后帧率由约 33 提高至 63+ FPS，GPU 3D 占用由最高 98% 降至约 60%。Turbo 启动器取消提前执行片元着色器前导指令的覆盖设置。
- **WDDM Win32 外部互操作。** `VK_KHR_external_memory_win32` 支持双向导出与导入 `OPAQUE_WIN32` NT 句柄，并支持导入 `D3D12_RESOURCE`。`VK_EXT_external_memory_host` 通过 QCT 4.49 KMD 的 `ExistingSysMem` 零拷贝导入符合条件的主机内存。`VK_KHR_external_semaphore_win32` 和 `VK_KHR_external_fence_win32` 提供外部同步。
- **呈现 ID 与等待。** 两个后端均在 DXGI 和 GDI 上支持 `VK_KHR_present_id` 与 `VK_KHR_present_wait`，WDDM 也支持原生 PM 路径。完成点为交付到呈现引擎。
- **WDDM 原生 UBWC 零拷贝呈现。** 设置 `TU_WSI_NATIVE_PM=1` 启用。符合条件的 RGBA8 分层 `WS_CHILD` 窗口支持 ANGLE usage 23 和 151，实测直接呈现时 `blit=0`。两个后端均将符合条件的非对齐 RGBA8 暂存上传合并为一次矩形复制。WDDM 还缓存小型临时缓冲对象。

## WDDM 实测跑分

| 测试项目 | 成绩 | 对比 |
| --- | --- | --- |
| MuMu 安兔兔 v12.0.4 | 总分 **1,410,782** · GPU **328,484** · UX 248,214 | GPU 分数较高通原厂 Vulkan 1.1（293,114）**高 12.1%** |
| MuMu 鲁大师 | 总分 **2,236,806** · GPU **1,625,722** | |
| 3DMark Steel Nomad Light Vulkan | 冷跑 **1,074**（7.96 FPS）· 热跑 **1,050** | 冷跑达到高通原生 **1,187** 分的 **90.5%** |

| 安兔兔 v12.0.4 | 鲁大师 | 3DMark Steel Nomad Light |
| --- | --- | --- |
| [![安兔兔 1,410,782](docs/images/antutu-v12-1410k.jpg)](docs/images/antutu-v12-1410k.jpg) | [![鲁大师 2,236,806](docs/images/ludashi-2236k.jpg)](docs/images/ludashi-2236k.jpg) | [![3DMark 1,074 分，7.96 FPS](docs/images/3dmark-snl-1074.jpg)](docs/images/3dmark-snl-1074.jpg) |

## 单独运行应用

解压发行 ZIP，将应用拖到 `turnip/vulkan/run-with-turnip.cmd` 上。在应用内选择 Vulkan，确认设备为 **Turnip Adreno (TM) 690**。

[安装](docs/INSTALL.md) · [构建指南](docs/BUILD.md) · [验证与发布历史](docs/EVIDENCE_INDEX.md)
