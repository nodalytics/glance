# diag-glance.ps1 -- report the guest's glance build state (ASCII only).
# Run from the Run dialog:
#   powershell -ep bypass -file //host.lan/data/research/windows-docker/oem/diag-glance.ps1
$ErrorActionPreference = "Continue"
Write-Host "=== glance build-state diag ==="
Write-Host ("glance-src exists:        " + (Test-Path C:\glance-src))
Write-Host ("glance-src build exists:  " + (Test-Path C:\glance-src\glance\build))
$ex = Get-ChildItem C:\glance-src -Recurse -Filter glance*.exe -ErrorAction SilentlyContinue | Select-Object -First 6
if ($ex) { $ex | ForEach-Object { Write-Host ("  EXE: " + $_.FullName) } } else { Write-Host "  (no glance*.exe under C:\glance-src)" }
$cm = (Get-Command cmake -ErrorAction SilentlyContinue).Source
Write-Host ("cmake:                    " + $cm)
Write-Host ("opencv (C:\tools\opencv): " + (Test-Path C:\tools\opencv\build))
$vs = @(Get-ChildItem "C:\Program Files*\Microsoft Visual Studio\2022" -Directory -ErrorAction SilentlyContinue) | Select-Object -First 1
Write-Host ("VS2022 BuildTools:        " + ($(if ($vs) { $vs.FullName } else { "MISSING" })))
Write-Host ("choco:                    " + (Test-Path C:\ProgramData\chocolatey\bin\choco.exe))
Write-Host "=== done; window holds 120s ==="
Start-Sleep -Seconds 120
