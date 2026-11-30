# Build and package the Dock outline preview

## BeautyBar and NativeGlassHost

1. From the BeautyBar root, run `powershell -File build.ps1 -OutputDirectory dist\payload` with MinGW-w64 installed. Use PowerShell 7 (`pwsh`) if the system shell misreads UTF-8.
2. With the .NET 8 SDK and the Visual Studio C++ build tools, publish the host with `dotnet publish src/NativeGlassHost/BeautyBarGlassHost.csproj -c Release -r win-x64 --self-contained -p:Platform=x64 -o dist/payload/NativeGlassHost`.
3. Use the unmodified `ExplorerTAP.dll` from the x64 TranslucentTB 2026.4 portable release. Copy `ExplorerTAP.dll` and the upstream `LICENSE.md` (as `ExplorerTAP-COPYING.md`) into `dist/payload`.
4. Compile setup with `ISCC.exe /DMyAppVersion=0.1.3-preview.1 /DPayloadDir=D:\BeautyBar\dist\payload installer\BeautyBar.iss`. Include the .NET and Windows App SDK license and notice files from the resolved NuGet packages in `NativeGlassHost/Licenses`. The payload path is absolute. The portable ZIP contains the same runtime files and the installation and license notices.
