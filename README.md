# BeautyBar

![Platform](https://img.shields.io/badge/Platform-Windows%2010%20%2F%2011%20x64-0078D4)
![Language](https://img.shields.io/badge/Language-C%2B%2B17-00599C)
![License](https://img.shields.io/badge/License-MIT-10B981)

BeautyBar 将 Windows 任务栏的应用区和托盘区裁成独立的悬浮 Dock。图标和时钟沿用系统控件，两个区域之间可以透出壁纸或下方窗口。
<img width="2878" height="1798" alt="image" src="https://github.com/user-attachments/assets/717379b0-4871-40b8-a468-1e1d8af7c1a2" />

---

## 核心特性

- **Dock 材质**：右键 BeautyBar 托盘图标，使用“Dock 材质”切换外观，或直接开关“点击空白处打开任务视图”。v0.1.4 新增“凝露玻璃”，在圆角左上和右下形成方向性高光，并根据 Dock 附近的背景亮度调整系统图标下方的底色。便携运行时请将随附的 `ExplorerTAP.dll` 与 `BeautyBar.exe` 放在同一目录。
- **Dock 悬浮胶囊与抗锯齿圆角**：应用区四角 `8px` 抗锯齿圆角悬浮；右侧系统托盘区左侧双圆角、右侧紧贴屏幕边缘，独立防抖。
- **透明空白区点击打开任务视图**：应用区与系统托盘之间的空白区域完全透明显示壁纸/底层窗口；左键点击透明空白区域即可打开 Windows 任务视图（`Win + Tab`），自动排除 Dock 本体、上下留白条及任何遮挡浮窗。
- **跟随 Windows 任务栏布局变化的分场景动画**：
  - 打开应用：Dock 左右边缘同步缓动至新位置。
  - 关闭最右侧应用：先锁定左边界收缩右边界，再整体右移。
  - 关闭中间应用：先保持外框等待应用下滑消失，再两侧同时向内收缩。
  - 统一采用 自定义位移曲线 `cubic-bezier(0.33, 0.00, 0.15, 1.00)`，自动读取系统动画开关（`SPI_GETCLIENTAREAANIMATION`）与显示器刷新率（`DwmGetCompositionTimingInfo`）。
- **原生 DPI 自适应设置界面**：支持 Per-Monitor DPI 缩放（多屏不同缩放比实时自适应），设置文件为 `BeautyBar.ini`：
  - 启用/暂停任务栏美化、透明区点击任务视图开关、开机自动启动
  - Dock 圆角半径（`2 ~ 20 px`）、胶囊左右留白（`2 ~ 24 px`）、上下悬浮留白（`0 ~ 8 px`）
  - 动画速度倍率（`50 ~ 150 %`）

## 下载与安装

从 [BeautyBar v0.1.4](https://github.com/loghh48367/BeautyBar/releases/tag/v0.1.4) 获取 Windows x64 安装包或便携版。安装版可选择仅为我安装或为所有用户安装，并提供开始菜单入口。便携版解压到可写目录后双击 `BeautyBar.exe` 即可使用。查看 [安装、升级与卸载](INSTALL.md)。

如遇到兼容性问题，可提交 [Issue](https://github.com/loghh48367/BeautyBar/issues)，附上 Windows 版本、任务栏布局、显示缩放和复现步骤。

## 从源码编译

在安装有 WinLibs MinGW-w64 (`g++` + `windres`) 的 Windows 环境下运行：

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

## 来源与许可证

查看 [来源及第三方说明](THIRD_PARTY_NOTICES.md) 和 [MIT 许可证](LICENSE)。
