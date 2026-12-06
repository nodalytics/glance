# serve-glance-net.ps1 -- open the firewall and serve glance on the Windows VM
# guest so Kestrel (on the lab's docker network) can poll it. The lab-side half
# is research/kestrel/glance-net-setup.sh, which joins this VM to Kestrel's
# network; dockur's QEMU_DNAT then forwards <vm-ip>:PORT to this guest.
#
# ASCII ONLY (PowerShell misparses a non-BOM UTF-8 .ps1 with non-ASCII chars).
#
# Run from an ELEVATED PowerShell (the firewall rule needs admin):
#   powershell -ep bypass -file //host.lan/data/research/windows-docker/oem/serve-glance-net.ps1
# Optional: -Port 8099  -Mapping <unc-or-local path to a mapping json>
param(
  [int]$Port = 8099,
  [string]$Mapping = "\\host.lan\Data\glance\packages\acr\mappings\spinz3max.json"
)
$ErrorActionPreference = "Continue"
Write-Host "[serve-net] starting (port $Port)"

# 1) Allow inbound TCP on the port (idempotent; needs admin).
$ruleName = "glance-$Port"
cmd /c "netsh advfirewall firewall delete rule name=$ruleName" 2>&1 | Out-Null
$fw = cmd /c "netsh advfirewall firewall add rule name=$ruleName dir=in action=allow protocol=TCP localport=$Port" 2>&1
if ($LASTEXITCODE -eq 0) { Write-Host "[serve-net] firewall: inbound $Port allowed" }
else { Write-Host "[serve-net] firewall rule FAILED (not elevated?) -- external connections may be dropped" }

# 2) Locate glance.exe from the earlier Windows build (build-glance.ps1).
$exe = Get-ChildItem C:\glance-src\glance\build -Recurse -Filter glance.exe -ErrorAction SilentlyContinue |
       Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $exe) {
  $exe = Get-ChildItem C:\ -Recurse -Filter glance.exe -ErrorAction SilentlyContinue | Select-Object -First 1
}
if (-not $exe) {
  Write-Host "[serve-net] NO glance.exe FOUND -- run build-glance.ps1 first"
  Start-Sleep -Seconds 30
  exit 1
}
Write-Host "[serve-net] exe = $($exe.FullName)"

# 3) OpenCV runtime DLLs (opencv_world*.dll) on PATH, as build-glance.ps1 does.
$cfg = Get-ChildItem C:\tools\opencv\build -Recurse -Filter OpenCVConfig.cmake -ErrorAction SilentlyContinue |
       Where-Object { $_.DirectoryName -match '\\x64\\vc\d+\\lib$' } |
       Sort-Object FullName -Descending | Select-Object -First 1
if ($cfg) {
  $bin = Join-Path (Split-Path $cfg.DirectoryName -Parent) 'bin'
  $env:PATH = "$bin;$env:PATH"
  Write-Host "[serve-net] opencv bin = $bin"
}

# 4) Serve. --host 0.0.0.0 so the forwarded connection from the lab is accepted.
Write-Host "[serve-net] mapping = $Mapping exists = $(Test-Path $Mapping)"
Write-Host "[serve-net] SERVING on 0.0.0.0:$Port  (Ctrl+C to stop)"
& $exe.FullName serve --mapping $Mapping --host 0.0.0.0 --port $Port
