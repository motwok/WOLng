# SPDX-License-Identifier: AGPL-3.0-or-later
# Release smoke test (TST-6) as administrator: install the sender and relay MSIs from <dir>, check the
# version and the running service, let the relay forward a packet sent with wolng to a local test socket,
# uninstall. Usage: smoke-windows.ps1 -Dir <dir> -Version X.Y.Z -Arch x64|arm64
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
$relay = "$Dir\wolng-relay-$Version-$Arch.msi"
Invoke-Msi @('/i', $sender, '/qn')
Invoke-Msi @('/i', $relay, '/qn')

Assert ((Invoke-Program wolng @('version')) -eq "wolng $Version") 'sender version'
Assert ((Invoke-Program wolng-relay @('version')) -eq "wolng-relay $Version") 'relay version'
Assert ((Get-Service WOLngRelay).Status -eq 'Running') 'service running after install (SVC-2)'
$machinePath = [Environment]::GetEnvironmentVariable('PATH', 'Machine')
Assert ($machinePath -split ';' -contains "$bin\") 'program folder in PATH'
$acl = Get-Acl 'HKLM:\SOFTWARE\WOLng'
Assert ($acl.AreAccessRulesProtected) 'configuration key protected (SEC-1)'
Assert (-not ($acl.Access | Where-Object { $_.IdentityReference -match 'Users|Benutzer' })) 'no access for users'
Stop-Service WOLngRelay

Invoke-Program wolng-relay @('key', 'generate', '1') | Out-Null
$key = (Invoke-Program wolng-relay @('key', 'show', '1') | Select-Object -First 1).Trim()
Invoke-Program wolng-relay @('target', 'grant', '02:00:00:00:00:01', '1')
Invoke-Program wolng-relay @('config', 'set', 'general', 'listen', "$port")
Invoke-Program wolng-relay @('config', 'set', 'host', 'mac', '02:00:00:00:00:02')
Invoke-Program wolng-relay @('config', 'set', 'relay', 'forward', "127.0.0.1:$sink")
# Protected and stripped: the relay checks the code, which covers the crypto library (RL-4, RL-5).
Invoke-Program wolng-relay @('config', 'set', 'relay', 'protect_mode', 'include')
Invoke-Program wolng-relay @('config', 'set', 'relay', 'protect', '02:00:00:00:00:01')
Invoke-Program wolng-relay @('config', 'set', 'relay', 'strip_password', 'yes')
# Shortest startup window (CHK-8.3): (2w+1)*30 s with w = 0.
Invoke-Program wolng-relay @('config', 'set', 'general', 'totp_window', '0')
Invoke-Program wolng @('key', 'set', '1', $key)

$job = Start-Job -ArgumentList $sink -ScriptBlock {
    param($port)
    $udp = New-Object Net.Sockets.UdpClient($port)
    $udp.Client.ReceiveTimeout = 60000
    $from = New-Object Net.IPEndPoint([Net.IPAddress]::Any, 0)
    try { $udp.Receive([ref] $from).Length } catch { 0 } finally { $udp.Close() }
}
$log = Join-Path ([IO.Path]::GetTempPath()) "wolng-smoke-$PID.log"
$process = Start-Process "$bin\wolng-relay.exe" -ArgumentList 'run', '-log-level', 'debug' -PassThru `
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

Invoke-Msi @('/x', $relay, '/qn')
Invoke-Msi @('/x', $sender, '/qn')
Assert (-not (Test-Path "$bin\wolng-relay.exe")) 'relay removed'
Assert (-not (Test-Path "$bin\wolng.exe")) 'sender removed'
Assert (-not (Get-Service WOLngRelay -ErrorAction SilentlyContinue)) 'service removed'
'smoke test ok'
