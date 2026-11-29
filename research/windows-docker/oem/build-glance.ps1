# Build + test glance inside the Windows VM. Run this after install.bat has
# finished laying down the toolchain (Chocolatey + VS 2022 Build Tools + OpenCV).
# Mirrors .github/workflows/ci.yml's windows (msvc) job, but on a REAL Windows
# desktop — so the Win32 control backend can eventually be exercised for real
# (issue #23), not just compiler-checked as in CI.
#
# Run from an elevated PowerShell:
#   powershell -ExecutionPolicy Bypass -File C:\OEM\build-glance.ps1

$ErrorActionPreference = "Stop"

# Building over the \\host.lan\Data SMB share is slow; copy the source local
# first (skip .git and any Linux build dirs / the VM disk).
$src = "\\host.lan\Data"
$dst = "C:\glance-src"
Write-Host "[glance] copying source $src -> $dst ..."
robocopy "$src" "$dst" /MIR /XD .git build "research\windows-docker\storage" /NFL /NDL /NJH /NJS /NP | Out-Null

Set-Location "$dst"

# Locate choco's OpenCVConfig.cmake (installed under C:\tools\opencv\build\x64\vcNN\lib)
$cfg = Get-ChildItem C:\tools\opencv\build -Recurse -Filter OpenCVConfig.cmake |
       Where-Object { $_.DirectoryName -match '\\x64\\vc\d+\\lib$' } |
       Sort-Object FullName -Descending | Select-Object -First 1
if (-not $cfg) { throw "OpenCVConfig.cmake not found under C:\tools\opencv\build" }
$env:OpenCV_DIR = $cfg.DirectoryName
$bin = Join-Path (Split-Path $cfg.DirectoryName -Parent) 'bin'
$env:PATH = "$bin;$env:PATH"   # opencv_world*.dll must be on PATH to run the tests
Write-Host "[glance] OpenCV_DIR = $env:OpenCV_DIR"

Write-Host "[glance] configure..."
cmake -B glance\build -S glance -DOpenCV_DIR="$env:OpenCV_DIR"

Write-Host "[glance] build (Release)..."
cmake --build glance\build --config Release --parallel

Write-Host "[glance] ctest..."
ctest --test-dir glance\build -C Release --output-on-failure

Write-Host "[glance] DONE. glance built + tested on real Windows."
