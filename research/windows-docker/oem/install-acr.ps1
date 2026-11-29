# Download + launch the official ACR Poker Windows client in the VM so glance
# can grab, read and drive a real ACR window (issue #23 / the north star).
# OFFICIAL SOURCE ONLY: acrpoker.eu/download links the installer at
# play.acrpoker.eu -- never a mirror. The installer wizard and the account login
# are manual GUI steps (playing needs a real account). ASCII only: Windows
# PowerShell misparses a UTF-8 script without a BOM, so no fancy dashes/quotes.
#
#   powershell -ExecutionPolicy Bypass -File C:\OEM\install-acr.ps1

$ErrorActionPreference = "Stop"
$url = "https://play.acrpoker.eu/installer/SetupACR.exe"
$dst = "$env:USERPROFILE\Downloads\SetupACR.exe"
New-Item -ItemType Directory -Force (Split-Path $dst) | Out-Null
Write-Host "[acr] downloading $url ..."
try {
  Invoke-WebRequest -Uri $url -OutFile $dst -UseBasicParsing
  $mb = [math]::Round((Get-Item $dst).Length / 1MB, 1)
  Write-Host "[acr] downloaded $mb MB to $dst"
  Write-Host "[acr] launching the installer ..."
  Start-Process -FilePath $dst
} catch {
  Write-Warning "[acr] direct download failed: $_"
  Start-Process "https://www.acrpoker.eu/download/"
}
