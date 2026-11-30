# BeautyBar Dock 描边审阅

2026-12-01

## 审阅结论

新版已编译。带诊断的版本在 Windows 开始菜单和任务视图中均显示了应用区及托盘区的细描边。复测期间出现 Explorer 崩溃，稳定性验收待完成。最近一次核查时，系统已恢复运行原预览版，任务栏可见且胶囊裁切有效。

## 代码改动

- 本地候选版的 `src/BeautyBar.cpp` 检测到开始菜单或任务视图后，通过原有 ExplorerTAP 材质接口触发共用描边。切回桌面后恢复对应材质原有的边框行为。
- 本地候选版的 `src/ExplorerTAP-DockOutline.patch` 在 Explorer 的 XAML 线程读取任务栏裁切区域，按应用区和托盘区分别生成半透明轮廓，并挂到原生任务栏背景层。退出对应界面、恢复默认外观或移除任务栏时清理描边。
- 上游补丁基线为 TranslucentTB 2026.4，提交号为 05bbdf57c8a185bfbb44e5f11457e45365994e82。

## 实测证据

| 场景 | 结果 |
| --- | --- |
| 开始菜单 | 两处描边可见，截图保存在本地 `build/shell-outline/trace-confirmed-start.png` |
| 任务视图 | 两处描边可见，截图保存在本地 `build/shell-outline/trace-confirmed-task-view.png` |
| 切回桌面 | 诊断记录确认 Explorer 收到关闭共用描边的调用 |

截图使用液态玻璃档位。共用描边入口覆盖其余材质，尚未逐档实测。开始菜单或任务视图保持打开时，Dock 宽度变化后的描边同步也尚未验证。

## 稳定性与版本位置

Windows 应用程序日志记录了 Explorer 在 SearchUx.UI.dll（版本 2609.12000.100.6000，偏移 0x00000000002d54c0）中出现访问冲突（0xc0000005）。原 BeautyBar 于 00:02:41 恢复运行后也有同模块同偏移崩溃记录（00:02:53 至 00:04:00），现有记录不足以确认触发原因。

代码审阅补充：
- 线程安全：`RefreshDockOutline` 与 `RemoveDockOutline` 均在 Explorer XAML 线程通过 COM 调用执行，描边对象在这条 XAML 调用路径上创建与清理。
- 已知缺口：`RefreshDockOutline` 仅在 `SetTaskbarBorderVisibility(taskbar, 2)` 调用时触发；开始菜单或任务视图保持打开期间若 Dock 宽度变化，描边不会自动刷新。

- 原版目录为 dist/native-mica-shared-layer-preview。
- 无诊断的测试版位于 dist/shell-outline-native。
- 诊断版位于 dist/shell-outline-trace，取证日志位于 build/shell-outline/material-probe.log。

## 发布状态

GitHub 当前正式版为 v0.1.2。新版安装脚本尚未纳入 ExplorerTAP.dll 和 NativeGlassHost。发布前还需完成安装与卸载验证、Explorer 稳定性复测，以及修改版 ExplorerTAP 的 GPL-3.0 对应源码和构建材料准备。
