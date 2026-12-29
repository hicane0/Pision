<p align="center">
  <img src="assets/pision-logo.svg" alt="Pision" width="96" height="96">
</p>

<h1 align="center">Pision</h1>

<p align="center">
  在 PICO Space Pro 上原生运行 visionOS。<br>
  不用 root，不用刷机，不模拟 CPU。
</p>

<p align="center">
  <a href="https://github.com/hicane0/Pision/releases/latest">下载</a> ·
  <a href="#路线图">路线图</a> ·
  <a href="docs/dev-setup.md">构建</a> ·
  <a href="README.md">English</a>
</p>

---

Pision 是一个基于 [iDroid](https://github.com/tiann/iDroid) 开发的 Android 应用，可在 PICO Space Pro 上原生运行 visionOS 27.3。visionOS 的系统程序和应用由头显的 arm64 处理器直接执行，全程在本机运行，不需要串流，也不使用虚拟机。

> **开发中。** 目前版本是 0.1.0。Pision 不包含 Apple 的软件，visionOS 固件由用户自行从 Apple 的服务器下载。

## 功能

- 运行主屏幕、Safari、设置、照片、备忘录等自带应用，支持沉浸式环境。
- 眼动加捏合操作，与 Vision Pro 一致，头、眼、手的数据来自 PICO 的追踪。
- 双眼立体画面，由头显的 GPU 渲染，默认每秒 60 帧，可在设置中改为 90 帧。90 帧的 GPU 负担更大：主屏幕上三个窗口可以跑满，白沙环境中三个窗口为 38 到 48 帧，低于 60 帧模式。
- 安装未加密的 visionOS、iPhone 和 iPad 应用（ipa），不需要证书和 Apple 账户。
- 支持声音、网络和拼音键盘。

不支持 App Store、iCloud、推送、麦克风、外接键盘和游戏手柄。
TV 应用可以打开，但[无法播放受 FairPlay 保护的影片](docs/vision/apps.md#apples-apps)。

## 设备要求

| | |
| --- | --- |
| 头显 | PICO Space Pro，其他设备不支持 |
| 系统 | PICO OS 6.3.3 或更新 |
| 存储 | 40 GB 可用空间，装好后占约 21 GB |
| 固件 | visionOS 27.3（24N311），下载约 12.5 GB |

## 安装

1. 在 [Releases](https://github.com/hicane0/Pision/releases/latest) 下载 `pision-*.apk`，复制到头显中安装，或使用 `adb install`。
2. 打开 Pision，按引导完成：
   - **解除子进程限制**：Android 默认只允许一个应用开 32 个子进程，visionOS 需要几百个。在开发者选项里打开“停止限制子进程”。
   - **获取固件**：从 Apple 下载，支持暂停和续传。如果已有 `Apple_Vision_Pro_27.3_24N311_Restore.ipsw`，可以点“已经有固件文件”选择该文件。
   - **安装**：约一到两分钟。
3. 启动 visionOS，允许眼动追踪和手势追踪。首次启动最长约 4 分钟，期间请保持佩戴；之后的启动不到一分钟。

更新时直接覆盖安装。卸载 Pision 会同时删除 visionOS 及其中的数据。

## 使用

| 操作 | 方法 |
| --- | --- |
| 选择 | 注视目标，拇指和食指捏合 |
| 滚动、拖动 | 捏住并移动手 |
| 回到主屏幕 | 低头，选“主视图”；按住可将窗口移到正前方 |
| 调节沉浸感 | 低头，捏住“沉浸感”并左右移动 |
| 退出 | visionOS 的“设置 → 通用 → 关机” |

## 安装 ipa

在 visionOS 主屏幕上打开“Pision 应用”，选择“打开 → 添加应用（.ipa）”，再选择文件。也可以在 PICO 的文件管理中用 Pision 打开 ipa。

[发布页](https://github.com/hicane0/Pision/releases/latest)提供示例应用 `PisionTest-*.ipa`，源码位于 [guest/vision/test-app](guest/vision/test-app)。

从 App Store 下载的 ipa 经过加密，无法安装。Pision 不提供解密。

> [!WARNING]
> 应用之间目前没有隔离。安装的 ipa 可能读取 Safari、照片和其他应用的数据。请只安装可信的应用，不要登录重要的 Apple 账户。

## 已知问题

- 首次启动最长约 4 分钟，头显需要在此期间编译着色器。
- 安装后首次使用时，部分内容第一次显示会有短暂停顿。
- 不支持麦克风、外接键盘和游戏手柄。

其他问题请提交 [Issue](https://github.com/hicane0/Pision/issues) 并附上日志：“Pision 应用 → 打开 → 设置 → 日志 → 分享日志”。日志包含文件名、应用名和网址，公开前请检查内容。安全漏洞请[私下报告](SECURITY.md)。

## 路线图

| 阶段 | 内容 | 状态 |
| --- | --- | --- |
| **Stage 0 系统启动** | 在头显上下载、解包和安装固件；`ikernel` 运行 visionOS 的系统服务；主屏幕；关机和重启 | ✅ 已完成 |
| **Stage 1 画面和声音** | Metal 转 Vulkan；着色器转换、编译和缓存；玻璃材质，RealityKit 的材质和光照；系统和应用的声音 | ✅ 已完成 |
| **Stage 2 空间显示** | OpenXR 双眼画面；六自由度头部追踪；头显的真实瞳距和视场角；透视背景；重新居中；60 / 90 帧 | ✅ 已完成 |
| **Stage 3 交互和应用** | 头、眼、手数据接入 `arkitd`；眼动加捏合，双手缩放；虚拟键盘和拼音；佩戴检测和休眠；自带应用，立体窗口，沉浸式环境；联网；ipa 安装、更新和卸载 | ✅ 已完成 |
| **Stage 4 深度融合** | 应用使用真实的手和房间，画面跟随视线优化 | 🚧 进行中 |
| **Stage 5 外接设备** | 键盘、手柄和麦克风 | ⬜ 未开始 |
| **Stage 6 正式版** | 应用隔离和权限管理 | ⬜ 未开始 |

### Stage 4 深度融合

- [x] [应用通过 ARKit 使用双手](docs/vision/tracking.md#the-hands)
- [ ] [新的沉浸感调节方式](docs/vision/full-vr.md#the-crown)
- [ ] [跟随视线的注视点渲染](docs/vision/picture.md#foveated-rendering)
- [ ] [房间的平面和网格](docs/vision/tracking.md#the-world-for-apps)
- [ ] [按房间光线照亮虚拟物体](docs/vision/picture.md#light-for-objects)

### Stage 5 外接设备

- [ ] [外接键盘](docs/vision/apps.md#external-keyboards)
- [ ] [游戏手柄](docs/vision/apps.md#game-controllers)
- [ ] [麦克风](docs/vision/sound.md#the-microphone)

### Stage 6 正式版

- [ ] [应用之间相互隔离](docs/vision/apps.md#added-apps-are-not-confined)
- [ ] [应用权限管理](docs/vision/tracking.md#privacy)

### 不在计划内

- 解密 App Store 应用
- 提供 Apple 的固件
- 支持 visionOS 以外的系统

## 原理

PICO Space Pro 和 Vision Pro 都使用 arm64 处理器，visionOS 的程序可以直接执行，需要替换的是 Apple 的内核和专用硬件。

**内核。** visionOS 的每个进程在头显上都是一个普通的 Linux 进程。系统调用由 `seccomp` 拦截，再由 `ikernel` 按 XNU 的行为返回结果。

**图形。** visionOS 使用 Metal，PICO 的 GPU 使用 Vulkan，两者之间由 [reims-vgpu](https://github.com/steelbrain/reims-vgpu) 和 `metal2vulkan` 转换，双眼画面通过 OpenXR 显示。

**追踪。** 头、眼、手的位置从 OpenXR 读取，写入 visionOS 的追踪服务 `arkitd`，系统和应用通过 Apple 原有的接口使用这些数据。

**专用硬件。** R1 芯片和摄像头等硬件由 `ikernel` 应答，或在安装固件时通过补丁处理。

技术细节见 [docs/vision](docs/vision/README.md)。

## 参与开发

欢迎提交 Issue 和 Pull Request，较大的改动请先通过 Issue 讨论。构建方法见 [docs/dev-setup.md](docs/dev-setup.md)，提交规范见 [CONTRIBUTING.md](CONTRIBUTING.md)。

## 致谢

- [iDroid](https://github.com/tiann/iDroid)：Pision 的内核、固件处理和 Android 应用都来自它，0.1.0 基于 iDroid 0.12.0 及其后的 67 个提交。
- [reims-vgpu](https://github.com/steelbrain/reims-vgpu)、metal2vulkan、Mesa、libadrenotools、LZFSE、liblzraven-rs、OpenXR loader，以及 blacktop 的固件工具。

## 许可证

Copyright (C) 2026 iDroid 与 Pision 的作者（见 Git 提交记录）。

Pision 是自由软件。你可以按照自由软件基金会发布的 GNU 通用公共许可证（GPL）第 3 版或（由你选择）任何更高版本的条款，重新发布和修改它。全文见 [LICENSE](LICENSE)。

发布 Pision 是希望它能有用，但**不提供任何担保**，包括对适销性或特定用途适用性的默示担保。

部分目录包含其他项目的代码，其许可证见文件开头或所在目录的许可证文件。安装包中其他开源组件的许可证，可在应用的“关于和许可证”页面查看。

## 声明

Pision 是非官方项目，与 Apple、PICO 和 iDroid 官方没有关联，也未获得其认可。visionOS 是 Apple 的软件，使用时须遵守 Apple 的许可协议。文中商标归各自所有者所有。iDroid 的名称和图标不在 GPL 授权范围内，见 [TRADEMARKS.md](TRADEMARKS.md)。
