# Lay down the glance Windows build toolchain so the VM can build glance.exe:
# Chocolatey + git + cmake + Visual Studio 2022 Build Tools (VC++ workload) +
# prebuilt OpenCV (+ optional tesseract) -- the same tools the CI windows (msvc)
# job uses (prebuilt OpenCV via choco, never from source). Heavy + multi-GB; the
# first run can take 30+ minutes. ASCII ONLY (Windows PowerShell misparses a
# UTF-8 .ps1 without a BOM when it has non-ASCII chars). Run headlessly with:
#
#   powershell -ep bypass -file //host.lan/data/research/windows-docker/oem/install-toolchain.ps1
#
# After it finishes, build + test glance with build-glance.ps1.

$ErrorActionPreference = "Stop"
[Net.ServicePointManager]::SecurityProtocol = 3072

Write-Host "[glance] installing Chocolatey ..."
if (-not (Get-Command choco.exe -ErrorAction SilentlyContinue)) {
  Invoke-Expression ((New-Object System.Net.WebClient).DownloadString('https://community.chocolatey.org/install.ps1'))
}
$choco = "$env:ProgramData\chocolatey\bin\choco.exe"

Write-Host "[glance] installing git, cmake ..."
& $choco install -y git cmake

Write-Host "[glance] installing Visual Studio 2022 Build Tools (VC++ workload) ..."
& $choco install -y visualstudio2022buildtools --package-parameters "--add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"

Write-Host "[glance] installing prebuilt OpenCV ..."
& $choco install -y opencv

Write-Host "[glance] installing tesseract (optional OCR numeric checks) ..."
& $choco install -y tesseract

Write-Host "[glance] toolchain ready. Next: build-glance.ps1"
