# Copyright (c) Emmo "mo2000" Emminghaus, mo2000 at mo2000 dot de
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU Affero General Public License as published
# by the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU Affero General Public License for more details.
#
# You should have received a copy of the GNU Affero General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
#
# SPDX-License-Identifier: AGPL-3.0-or-later

# Release smoke test (TST-6) as administrator: install the sender MSI and the service MSI with the module
# relay from <dir>, check the version, the running service and its restart after a change of the modules
# (LOAD-4), let the relay forward a packet sent with wolng to a local test socket, uninstall.
# Usage: smoke-windows.ps1 -Dir <dir> -Version X.Y.Z -Arch x64|arm64
param(
    [Parameter(Mandatory)] [string] $Dir,
    [Parameter(Mandatory)] [string] $Version,
    [Parameter(Mandatory)] [ValidateSet('x64', 'arm64')] [string] $Arch
)
$ErrorActionPreference = 'Stop'
$Dir = Resolve-Path $Dir
$port = 47801
$sink = 47802
$bin = "$env:ProgramFiles\WOLng"

function Invoke-Msi([string[]] $Arguments) {
    $p = Start-Process msiexec.exe -ArgumentList $Arguments -Wait -PassThru
    if ($p.ExitCode -ne 0) { throw "msiexec $($Arguments -join ' ') failed: $($p.ExitCode)" }
}
function Assert([bool] $Condition, [string] $What) {
    if (-not $Condition) { throw "smoke test failed: $What" }
}
function Invoke-Program([string] $Program, [string[]] $Arguments) {
    $out = & "$bin\$Program.exe" @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program $($Arguments -join ' ') failed: $LASTEXITCODE" }
    $out
}

$sender = "$Dir\wolng-$Version-$Arch.msi"
$service = "$Dir\wolngd-$Version-$Arch.msi"
Invoke-Msi @('/i', $sender, '/qn')
Invoke-Msi @('/i', $service, 'ADDLOCAL=relay', '/qn')

Assert ((Invoke-Program wolng @('version')) -eq "wolng $Version") 'sender version'
Assert ((Invoke-Program wolngd @('version')) -eq "wolngd $Version") 'service version'
Assert ((Get-Service WOLng).Status -eq 'Running') 'service running after install (SVC-2)'
$machinePath = [Environment]::GetEnvironmentVariable('PATH', 'Machine')
Assert ($machinePath -split ';' -contains "$bin\") 'program folder in PATH'
$acl = Get-Acl 'HKLM:\SOFTWARE\WOLng'
Assert ($acl.AreAccessRulesProtected) 'configuration key protected (SEC-1)'
Assert (-not ($acl.Access | Where-Object { $_.IdentityReference -match 'Users|Benutzer' })) 'no access for users'
Assert ((Invoke-Program wolngd @('module', 'list')) -contains "relay`t$Version`t0`tloaded") 'module relay loaded'
$before = (Get-CimInstance Win32_Service -Filter "Name='WOLng'").ProcessId
Invoke-Msi @('/i', $service, 'ADDLOCAL=docker_container', '/qn')
Assert (Test-Path "$bin\modules\wolng-docker-container.dll") 'module added'
$after = Get-CimInstance Win32_Service -Filter "Name='WOLng'"
Assert ($after.State -eq 'Running' -and $after.ProcessId -ne $before) 'service restarted after a change of the modules (LOAD-4)'
Stop-Service WOLng

Invoke-Program wolngd @('key', 'generate', '1') | Out-Null
$key = (Invoke-Program wolngd @('key', 'show', '1') | Select-Object -First 1).Trim()
Invoke-Program wolngd @('target', 'grant', '02:00:00:00:00:01', '1')
Invoke-Program wolngd @('config', 'set', 'general', 'listen', "$port")
Invoke-Program wolngd @('config', 'set', 'host', 'mac', '02:00:00:00:00:02')
Invoke-Program wolngd @('config', 'set', 'relay', 'forward', "127.0.0.1:$sink")
# Protected and stripped: the relay checks the code, which covers the crypto library (RL-4, RL-5).
Invoke-Program wolngd @('config', 'set', 'relay', 'protect_mode', 'include')
Invoke-Program wolngd @('config', 'set', 'relay', 'protect', '02:00:00:00:00:01')
Invoke-Program wolngd @('config', 'set', 'relay', 'strip_password', 'yes')
# Shortest startup window (CHK-8.3): (2w+1)*30 s with w = 0.
Invoke-Program wolngd @('config', 'set', 'general', 'totp_window', '0')
Invoke-Program wolng @('key', 'set', '1', $key)

$job = Start-Job -ArgumentList $sink -ScriptBlock {
    param($port)
    $udp = New-Object Net.Sockets.UdpClient($port)
    $udp.Client.ReceiveTimeout = 60000
    $from = New-Object Net.IPEndPoint([Net.IPAddress]::Any, 0)
    try { $udp.Receive([ref] $from).Length } catch { 0 } finally { $udp.Close() }
}
$log = Join-Path ([IO.Path]::GetTempPath()) "wolng-smoke-$PID.log"
$process = Start-Process "$bin\wolngd.exe" -ArgumentList 'run', '-log-level', 'debug' -PassThru `
    -RedirectStandardError $log -NoNewWindow
Start-Sleep 33
Invoke-Program wolng @('02:00:00:00:00:01', "127.0.0.1:$port", '-keyid', '1')
$received = Receive-Job -Wait $job
Stop-Process -Id $process.Id
$process.WaitForExit()
$text = Get-Content $log -Raw
$text
Assert ($text -match 'forwarded') 'relay forwarded'
Assert ($text -match 'verified=yes') 'relay checked the code'
Assert ($received -eq 102) "sink received 102 bytes (got $received)"

Invoke-Msi @('/x', $service, '/qn')
Invoke-Msi @('/x', $sender, '/qn')
Assert (-not (Test-Path "$bin\wolngd.exe")) 'service removed'
Assert (-not (Test-Path "$bin\wolng.exe")) 'sender removed'
Assert (-not (Test-Path "$bin\modules")) 'modules removed'
Assert (-not (Get-Service WOLng -ErrorAction SilentlyContinue)) 'service unregistered'
'smoke test ok'
