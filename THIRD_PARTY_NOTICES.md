# 来源、技术参考与第三方工具

## BeautyBar 源码与素材

本仓库的 BeautyBar 源码是从本地 TaskbarBeautifier 工作区整理而来。初始源码及图标的进一步出处需由项目维护者核实。仓库附带项目的 [MIT 许可证](LICENSE)。如发现引用了外部源码或素材，应补充原始仓库、版本或提交、使用范围、作者和对应许可证。

## Windows API 与设计参考

- 任务栏布局检测使用 Windows UI Automation。[Microsoft Learn](https://learn.microsoft.com/windows/win32/winauto/entry-uiauto-overview)
- 窗口裁剪和叠加绘制使用 Win32 窗口区域、分层窗口和 GDI+。[SetWindowRgn](https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-setwindowrgn) · [UpdateLayeredWindow](https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-updatelayeredwindow) · [GDI+](https://learn.microsoft.com/windows/win32/gdiplus/-gdiplus-gdi-start)
- 显示时序和窗口外观涉及 Desktop Window Manager。[Microsoft Learn](https://learn.microsoft.com/windows/win32/dwm/dwm-overview)
- 事件观察使用 WinEvent；鼠标监听使用低级鼠标钩子。[SetWinEventHook](https://learn.microsoft.com/windows/win32/api/winuser/nf-winuser-setwineventhook) · [LowLevelMouseProc](https://learn.microsoft.com/windows/win32/winmsg/lowlevelmouseproc)
- Fluent 2 的动效文档可作为缓动设计背景。BeautyBar 的贝塞尔参数是当前实现的参数。[Fluent 2 Motion](https://fluent2.microsoft.design/motion)

## 构建与包装

- 编译脚本使用 WinLibs 提供的 GCC / MinGW-w64，配置了静态 GCC 运行库链接。具体发行二进制涉及的运行库版本和许可证以发布构建所用工具链为准。[WinLibs](https://www.winlibs.com/) · [GCC Runtime Library Exception](https://gcc.gnu.org/licenses/gcc-exception-3.1.html) · [MinGW-w64](https://www.mingw-w64.org/)
- 安装包使用 Inno Setup 的内置英文界面。Antigravity 工作区里另有社区简体中文翻译草稿，准备的安装项目未采用该文件，其公开再分发条款仍需核实。[Inno Setup](https://jrsoftware.org/isinfo.php) · [翻译上游](https://github.com/kira-96/Inno-Setup-Chinese-Simplified-Translation)
- README 徽章由 Shields.io 提供。[Shields.io](https://shields.io/)


## LiquidGlassWinUI

The native liquid-glass lens equations are adapted from [LiquidGlassWinUI](https://github.com/luckyelysia/LiquidGlassWinUI/tree/647fd60c3ded87dc2a7472f813ec86a265529509).

MIT License

Copyright (c) 2026 luckyelysia

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

## ExplorerTAP

BeautyBar's preview packages include the upstream [TranslucentTB ExplorerTAP](https://github.com/TranslucentTB/TranslucentTB/tree/05bbdf57c8a185bfbb44e5f11457e45365994e82/ExplorerTAP), distributed under GPL-3.0. The installed `ExplorerTAP-COPYING.md` contains its license. The corresponding source archive, including the exact upstream snapshot and its build files, is attached to [the same release](https://github.com/loghh48367/BeautyBar/releases/tag/v0.1.3-preview.1).
