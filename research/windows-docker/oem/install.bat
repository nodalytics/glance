@echo off
:: Runs ONCE, automatically, after Windows Server 2022 finishes installing
:: (dockur/windows executes an /oem/install.bat if present). It lays down the
:: glance Windows build toolchain so the VM is ready to build — the same tools
:: the CI windows (msvc) job uses (prebuilt OpenCV via choco, never from source).
::
:: This is heavy (Visual Studio Build Tools + OpenCV are multi-GB); the first
:: boot can take a while. Watch progress in the noVNC viewer at :8006.
::
:: It does NOT build glance — that is build-glance.ps1 (run it after this
:: finishes). We copy build-glance.ps1 next to this file so it is on C:\OEM.
::
:: It also pre-downloads the official ACR Poker client to the Public Desktop so
:: it is ready to run; finishing its wizard + account login is a manual GUI step
:: in the noVNC viewer (see install-acr.ps1 / the README).

echo [glance] pre-downloading the official ACR Poker client to the Desktop...
powershell -NoProfile -ExecutionPolicy Bypass -Command "try { [Net.ServicePointManager]::SecurityProtocol=3072; Invoke-WebRequest 'https://play.acrpoker.eu/installer/SetupACR.exe' -OutFile 'C:\Users\Public\Desktop\SetupACR.exe' -UseBasicParsing; Write-Host '[acr] SetupACR.exe downloaded to the Desktop' } catch { Write-Warning ('[acr] download failed: ' + $_) }"

echo [glance] installing Chocolatey...
powershell -NoProfile -ExecutionPolicy Bypass -Command "[Net.ServicePointManager]::SecurityProtocol=3072; iex ((New-Object System.Net.WebClient).DownloadString('https://community.chocolatey.org/install.ps1'))"

echo [glance] installing git, cmake...
"%ProgramData%\chocolatey\bin\choco" install -y git cmake

echo [glance] installing Visual Studio 2022 Build Tools (VC++ workload)...
"%ProgramData%\chocolatey\bin\choco" install -y visualstudio2022buildtools --package-parameters "--add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"

echo [glance] installing prebuilt OpenCV...
"%ProgramData%\chocolatey\bin\choco" install -y opencv

echo [glance] (optional) tesseract for the OCR numeric checks...
"%ProgramData%\chocolatey\bin\choco" install -y tesseract

echo [glance] toolchain ready. Run C:\OEM\build-glance.ps1 to build + test.
