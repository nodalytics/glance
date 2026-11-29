# Download + launch the official ACR Poker Windows client in the VM, so glance
# can grab, read and drive a real ACR window end to end (issue #23 / the north
# star). OFFICIAL SOURCE ONLY: acrpoker.eu's /download/ page links the Windows
# installer at play.acrpoker.eu — we never use a mirror or a download portal.
#
# The installer is an attended GUI wizard, and playing needs a real account, so
# finish the wizard (and any login) in the noVNC viewer at http://127.0.0.1:8006
# (tunnel it from the host: ssh -L 8006:127.0.0.1:8006 <host>).
#
# Run from PowerShell in the VM:
#   powershell -ExecutionPolicy Bypass -File C:\OEM\install-acr.ps1

$ErrorActionPreference = "Stop"
$url = "https://play.acrpoker.eu/installer/SetupACR.exe"   # from acrpoker.eu/download/
$dst = "$env:USERPROFILE\Downloads\SetupACR.exe"
New-Item -ItemType Directory -Force (Split-Path $dst) | Out-Null

Write-Host "[acr] downloading $url ..."
try {
  Invoke-WebRequest -Uri $url -OutFile $dst -UseBasicParsing
  $mb = [math]::Round((Get-Item $dst).Length / 1MB, 1)
  Write-Host "[acr] downloaded $mb MB -> $dst"
  Write-Host "[acr] launching the installer — finish the wizard in the noVNC viewer."
  Start-Process -FilePath $dst
} catch {
  Write-Warning "[acr] direct download failed: $_"
  Write-Warning "[acr] open the official download page in the VM and use the Windows button:"
  Start-Process "https://www.acrpoker.eu/download/"
}
