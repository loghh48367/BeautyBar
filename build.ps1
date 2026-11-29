$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$gppItem = Get-ChildItem -Path "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\BrechtSanders.WinLibs.POSIX.UCRT*\mingw64\bin\g++.exe" | Select-Object -First 1
if (-not $gppItem) {
    $gppCmd = Get-Command g++.exe -ErrorAction SilentlyContinue
    if (-not $gppCmd) {
        throw "未找到 g++.exe，请先安装 MinGW-w64 (WinLibs) 或将其加入 PATH。"
    }
    $gpp = $gppCmd.Source
} else {
    $gpp = $gppItem.FullName
}
$binDir  = Split-Path -Parent $gpp
$windres = Join-Path $binDir "windres.exe"
if (-not (Test-Path $windres)) {
    throw "未找到 windres.exe: $windres"
}

Stop-Process -Name BeautyBar -Force -ErrorAction SilentlyContinue

Write-Host "正在编译图标资源 BeautyBar.res ..."
& $windres (Join-Path $Root "assets\BeautyBar.rc") -I (Join-Path $Root "assets") -O coff -o (Join-Path $Root "BeautyBar.res")
if ($LASTEXITCODE -ne 0) { throw "BeautyBar.rc 编译失败" }

Write-Host "正在编译单文件版 BeautyBar.exe ..."
& $gpp -std=c++17 -O2 -s -ffunction-sections -fdata-sections "-Wl,--gc-sections" `
  -Wall -Wextra -pthread -municode -mwindows -static -static-libgcc -static-libstdc++ `
  (Join-Path $Root "src\BeautyBar.cpp") `
  (Join-Path $Root "BeautyBar.res") `
  -o (Join-Path $Root "BeautyBar.exe") `
  -luser32 -lgdi32 -lgdiplus -ldwmapi -luiautomationcore -lole32 -loleaut32 -lshell32 -luuid -lwinmm
if ($LASTEXITCODE -ne 0) { throw "BeautyBar.exe 编译失败" }

Write-Host "编译完成！"
