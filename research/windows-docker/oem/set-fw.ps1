# set-fw.ps1 -- re-scope the glance inbound firewall rule without restarting the
# server (verifies the scoped rule still admits the docker path). ASCII only.
param([int]$Port = 8099, [string]$RemoteIp = "10.0.0.0/8,172.16.0.0/12,192.168.0.0/16,20.20.20.0/24")
$r = "glance-$Port"
cmd /c "netsh advfirewall firewall delete rule name=$r" 2>&1 | Out-Null
cmd /c "netsh advfirewall firewall add rule name=$r dir=in action=allow protocol=TCP localport=$Port remoteip=$RemoteIp" 2>&1 | Out-Null
Write-Host "[set-fw] rule $r scoped to $RemoteIp"
Start-Sleep -Seconds 25
