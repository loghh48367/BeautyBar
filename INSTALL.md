# 安装、升级与卸载

BeautyBar 面向 Windows 10 / 11 x64。两种使用方式均按当前用户运行。不同 Windows 版本和任务栏布局的兼容性还需逐项验证。

## 安装版

1. 在 [GitHub Releases](https://github.com/loghh48367/BeautyBar/releases) 下载文件名以 `-windows-x64-setup.exe` 结尾的安装包。
2. 正在运行旧版时，先右键点击托盘图标，选择「退出并恢复任务栏」。
3. 双击安装包。默认安装到 `%LocalAppData%\Programs\BeautyBar`，并创建开始菜单快捷方式。桌面快捷方式可按需勾选。
4. 从开始菜单启动 BeautyBar。双击托盘图标打开设置。托盘中找不到图标时，先展开任务栏右侧的隐藏图标。
5. 需要开机自启时，在 BeautyBar 设置中勾选「开机自动启动 BeautyBar」，然后应用并保存。

## 便携版

从 Releases 下载 `BeautyBar-windows-x64.zip`，解压到当前用户可写目录，再双击 `BeautyBar.exe`。建议固定文件位置。移动便携版前先关闭开机自启，再正常退出。移动后可在设置中重新开启自启。

## 升级与卸载

- 安装版升级前先从托盘退出，再运行新版安装程序并使用同一目录。
- 安装版卸载前先从托盘退出，然后在 Windows「设置 → 应用」中卸载 BeautyBar。
- 便携版卸载前，在设置里关闭开机自启并保存，然后从托盘退出，最后删除解压目录。
- 如需保留设置，备份程序同目录的 `BeautyBar.ini`。清除设置时，退出程序后手动删除该文件。

## 构建安装包

先按 [README](README.md#从源码编译) 生成仓库根目录的 `BeautyBar.exe`。安装 [Inno Setup](https://jrsoftware.org/isinfo.php) 6.5 或更新版本，然后在 Inno Setup Compiler 中打开并编译 `installer/BeautyBar.iss`。输出位于 `dist`。命令行可用 `ISCC.exe /DMyAppVersion=0.1.0 installer\BeautyBar.iss`，版本号应与对应的 Git 标签一致。
