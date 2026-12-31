<h1 align="center">
  <img src="docs/images/turnip-banner.svg" width="100%" alt="Mesa Turnip · Snapdragon 8cx Gen 3 · Adreno 690">
</h1>

<p align="center">
  <a href="README.md">English</a> ·
  <a href="docs/INSTALL.md">安装与还原</a> ·
  <a href="docs/TROUBLESHOOTING.md">常见问题</a> ·
  <a href="docs/README.md">全部文档</a>
</p>

让骁龙 8cx Gen 3 上的 Windows 11 应用用上 **Vulkan 1.3.363**。Turnip 通过已安装的高通显卡驱动访问 Adreno 690，发行包还包含用于 OpenGL 的 Zink。

![同一台 Adreno 690 电脑上的 Vulkan 版本对比：高通原厂驱动 1.1、微软兼容包 1.2、Mesa Turnip 1.3](docs/vulkan-zh.svg)

## 下载驱动

| Mesa 26.3.1 · 2026 年 12 月 30 日 | 怎么选 |
| :--- | :--- |
| **[↓ 下载 WDDM 版（ZIP）](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/download/v26.3.1-8280xp-arm64x-wddm-20261230/mesa-turnip-26.3.1-8280xp-arm64x-wddm-20261230.zip)** | **推荐**。第一次使用从这里开始。 |
| [↓ 下载 GSL 版（ZIP）](https://github.com/KarenKastlana/mesa-8280xp-woa/releases/download/v26.3.1-8280xp-arm64x-20261230/mesa-turnip-26.3.1-8280xp-arm64x-20261230.zip) | 兼容备选。某个应用在 WDDM 下有问题时可以试试。 |

两个包都用一个 ARM64X 驱动支持 **ARM64、ARM64EC 和 x64** 应用。保留电脑上已安装的高通显卡驱动。[版本说明与校验值](docs/EVIDENCE_INDEX.md)

## 先试一个应用

1. 完整解压 ZIP，退出要测试的应用和启动器。
2. 把应用的 `.exe` 拖到 `turnip\vulkan\run-with-turnip.cmd` 上。
3. 在应用里选择 **Vulkan**，确认渲染设备显示 **Turnip Adreno (TM) 690**。

这样只对本次启动生效。想给 Windows 账户启用 Turnip，可运行 `Install-Turnip.bat`。[工具箱、OpenGL 设置与还原](docs/INSTALL.md)

## WDDM 实测跑分

| 安兔兔 v12.0.4 · MuMu | 鲁大师 · MuMu | 3DMark Steel Nomad Light |
| :---: | :---: | :---: |
| **1,410,782** 总分 | **2,236,806** 总分 | **1,074** 冷跑 |
| GPU 328,484 · UX 248,214 | GPU 1,625,722 | 7.96 FPS · 热跑 1,050 |
| [![AnTuTu](docs/images/antutu-v12-1410k.jpg)](docs/images/antutu-v12-1410k.jpg) | [![LuDaShi](docs/images/ludashi-2236k.jpg)](docs/images/ludashi-2236k.jpg) | [![3DMark](docs/images/3dmark-snl-1074.jpg)](docs/images/3dmark-snl-1074.jpg) |

在这台 8cx Gen 3 上，安兔兔 GPU 得分比高通原厂 Vulkan 1.1 的 293,114 分高 **12.1%**。3DMark 冷跑得分为原厂 1,187 分的 **90.5%**。点击截图可查看原图。

**MuMu 游戏实测**　用户在 2K 分辨率下运行《赛尔号巅峰之战》，手动选择 GMEM 后，帧率从约 33 提升到 63 FPS 以上，GPU 3D 占用从最高 98% 降到约 60%。默认设置会自动选择渲染模式，实际表现随场景变化。

<details>
<summary><strong>开发者信息 · 渲染、共享内存与呈现</strong></summary>

- **自动渲染模式**　两个后端在未设置 `TU_DEBUG` 时通过 `tu_autotune` 选择 GMEM 或系统内存。Turbo 启动器已移除提前执行片元着色器前导指令的强制设置。
- **Win32 互操作**　WDDM 支持双向共享 `OPAQUE_WIN32` 内存句柄、导入 `D3D12_RESOURCE`，以及外部信号量和栅栏。符合条件的主机内存可通过 QCT 4.49 的 `ExistingSysMem` 零拷贝导入。
- **呈现**　两个后端在 DXGI 和 GDI 上支持 `VK_KHR_present_id` 和 `VK_KHR_present_wait`。WDDM 还支持原生 PM，设置 `TU_WSI_NATIVE_PM=1` 可为符合条件的 RGBA8 分层子窗口（ANGLE usage 23 和 151）启用 UBWC 零拷贝呈现。[适用条件与完成时机](docs/PRESENT_WAIT.md)
- **上传**　两版均合并符合条件的非对齐 RGBA8 暂存上传。WDDM 还会缓存小型临时缓冲对象。

</details>

## 从源码构建

[WDDM 源码](https://github.com/KarenKastlana/mesa-8280xp-woa/tree/wddm) 位于 `wddm` 分支，[GSL 源码](https://github.com/KarenKastlana/mesa-8280xp-woa/tree/main) 位于 `main` 分支。选择对应分支后，从 Mesa 26.3.1 原始源码开始构建。

[构建指南](docs/BUILD.md) · [移植与贡献](docs/PORTING.md) · [验证记录](docs/EVIDENCE_INDEX.md)
