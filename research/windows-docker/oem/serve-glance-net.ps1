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
#
# SECURITY: glance's control routes (/click, /key, /sequence, /act_verify) inject
# mouse+keyboard into THIS desktop and glance's server has no auth, so serving on
# 0.0.0.0 is an UNAUTHENTICATED remote-input surface. Mitigations: the firewall
# rule is scoped to private/docker source ranges ($RemoteIp) and the dockur VM
# publishes no ports to the host beyond loopback. Adequate ONLY for a trusted
# lab; before wider exposure add a shared-secret token to glance's control routes.
param(
  [int]$Port = 8099,
  [string]$Mapping = "\\host.lan\Data\glance\packages\acr\mappings\spinz3max.json",
  [string]$RemoteIp = "10.0.0.0/8,172.16.0.0/12,192.168.0.0/16,20.20.20.0/24"
)
$ErrorActionPreference = "Continue"
Write-Host "[serve-net] starting (port $Port)"

# 1) Allow inbound TCP on the port, scoped to private/docker sources (admin).
$ruleName = "glance-$Port"
cmd /c "netsh advfirewall firewall delete rule name=$ruleName" 2>&1 | Out-Null
$fw = cmd /c "netsh advfirewall firewall add rule name=$ruleName dir=in action=allow protocol=TCP localport=$Port remoteip=$RemoteIp" 2>&1
if ($LASTEXITCODE -eq 0) { Write-Host "[serve-net] firewall: inbound $Port allowed from $RemoteIp" }
else { Write-Host "[serve-net] firewall rule FAILED (not elevated?) -- external connections may be dropped" }

# 2) Locate glance.exe in the known build output dirs (no full C:\ scan, which is
#    slow and could pick an unexpected binary).
$exe = $null
foreach ($root in @((Join-Path $env:USERPROFILE 'glance-src'), 'C:\glance-src')) {
  $build = Join-Path $root 'glance\build'
  if (Test-Path $build) {
    $exe = Get-ChildItem $build -Recurse -Filter glance.exe -ErrorAction SilentlyContinue |
           Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if ($exe) { break }
  }
}
if (-not $exe) {
  Write-Host "[serve-net] NO glance.exe in %USERPROFILE%\glance-src or C:\glance-src -- run build-and-serve.ps1 first"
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
