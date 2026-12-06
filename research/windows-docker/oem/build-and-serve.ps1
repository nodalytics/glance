# build-and-serve.ps1 -- copy the current source from the share, build just the
# glance CLI (Release, MSVC), open the firewall, and serve it on the VM guest so
# Kestrel (joined to this VM's docker network by glance-net-setup.sh) can poll it.
# ASCII ONLY. Run elevated (the Run dialog on this guest already elevates):
#   powershell -ep bypass -file //host.lan/data/research/windows-docker/oem/build-and-serve.ps1
param(
  [int]$Port = 8099,
  [string]$Mapping = "\\host.lan\Data\glance\packages\acr\mappings\spinz3max.json"
)
$ErrorActionPreference = "Stop"
# Build into a user-writable dir so no elevation is needed (C:\ root write is
# admin-only). The 8099 inbound firewall rule was already added in an elevated
# run; a non-elevated serve reuses it.
$src = "\\host.lan\Data"; $dst = Join-Path $env:USERPROFILE 'glance-src'

Write-Host "[b+s] copying source $src -> $dst ..."
# Exclude the VM disk (lives under research\windows-docker\storage ON this share)
# by full path AND by extension, plus build dirs -- same guard as build-glance.ps1.
robocopy "$src" "$dst" /MIR /XD "$src\.git" "$src\research\windows-docker\storage" build build-wuffs node_modules /XF *.img *.iso *.rom *.vars *.base *.mac *.ver /NFL /NDL /NJH /NJS /NP | Out-Null
if (Test-Path "$dst\research\windows-docker\storage\data.img") { throw "VM disk leaked into $dst -- aborting" }
Set-Location $dst

$cfg = Get-ChildItem C:\tools\opencv\build -Recurse -Filter OpenCVConfig.cmake |
       Where-Object { $_.DirectoryName -match '\\x64\\vc\d+\\lib$' } |
       Sort-Object FullName -Descending | Select-Object -First 1
if (-not $cfg) { throw "OpenCVConfig.cmake not found under C:\tools\opencv\build" }
$env:OpenCV_DIR = $cfg.DirectoryName
$bin = Join-Path (Split-Path $cfg.DirectoryName -Parent) 'bin'
$env:PATH = "$bin;$env:PATH"
Write-Host "[b+s] OpenCV_DIR = $env:OpenCV_DIR"

Write-Host "[b+s] configure..."
cmake -B glance\build -S glance -DOpenCV_DIR="$env:OpenCV_DIR"
Write-Host "[b+s] build glance CLI (Release)..."
cmake --build glance\build --config Release --target glance --parallel

$exe = Get-ChildItem (Join-Path $dst 'glance\build') -Recurse -Filter glance.exe -ErrorAction SilentlyContinue |
       Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $exe) { throw "glance.exe was not produced by the build" }
Write-Host "[b+s] EXE = $($exe.FullName)"

# Firewall + serve (build succeeded, so switch off fail-fast for the serve loop).
$ErrorActionPreference = "Continue"
$rule = "glance-$Port"
cmd /c "netsh advfirewall firewall delete rule name=$rule" 2>&1 | Out-Null
cmd /c "netsh advfirewall firewall add rule name=$rule dir=in action=allow protocol=TCP localport=$Port" 2>&1 | Out-Null
Write-Host "[b+s] firewall: inbound $Port allowed"
Write-Host "[b+s] mapping = $Mapping exists = $(Test-Path $Mapping)"
Write-Host "[b+s] SERVING on 0.0.0.0:$Port"
& $exe.FullName serve --mapping $Mapping --host 0.0.0.0 --port $Port
