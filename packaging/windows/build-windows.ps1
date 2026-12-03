# SPDX-License-Identifier: AGPL-3.0-or-later
# Builds the Windows packages (PKG-1) from release programs: one MSI per service, the sender MSI and the
# portable sender ZIP. Usage: build-windows.ps1 -BinDir <dir> -Version X.Y.Z -Arch x64|arm64 -OutDir <dir>
param(
    [Parameter(Mandatory)] [string] $BinDir,
    [Parameter(Mandatory)] [string] $Version,
    [Parameter(Mandatory)] [ValidateSet('x64', 'arm64')] [string] $Arch,
    [Parameter(Mandatory)] [string] $OutDir
)
$ErrorActionPreference = 'Stop'
$root = Resolve-Path "$PSScriptRoot\..\.."
$here = $PSScriptRoot
New-Item -ItemType Directory -Force $OutDir | Out-Null
$OutDir = Resolve-Path $OutDir
$BinDir = Resolve-Path $BinDir

Push-Location $root
try {
    dotnet tool restore | Out-Null
    if (-not ((dotnet tool run wix extension list) -match 'WixToolset.Util.wixext 5.0.2')) {
        dotnet tool run wix extension add WixToolset.Util.wixext/5.0.2 | Out-Null
    }

    function Invoke-Wix([string] $Source, [string] $Msi, [string[]] $Defines) {
        $arguments = @('build', '-ext', 'WixToolset.Util.wixext', '-arch', $Arch, '-pdbtype', 'none', '-o', $Msi, $Source)
        foreach ($define in $Defines) { $arguments += @('-d', $define) }
        dotnet tool run wix @arguments
        if ($LASTEXITCODE -ne 0) { throw "wix build failed: $Msi" }
    }

    $services = @(
        @{ Program = 'wolng-hyperv'; Service = 'WOLngHyperV'; Title = 'WOLng Hyper-V service'
           Description = 'Starts and stops Hyper-V VMs, Docker containers and this host on WOLng packets.'
           UpgradeCode = '575B77F2-E716-44D7-9454-7EEE4772F11A' },
        @{ Program = 'wolng-relay'; Service = 'WOLngRelay'; Title = 'WOLng relay'
           Description = 'Forwards WOLng packets to other networks.'
           UpgradeCode = '5C155CCF-D71F-4D2B-A1EB-A2F7B40F0CD9' },
        @{ Program = 'wolng-hostd'; Service = 'WOLngHost'; Title = 'WOLng host service'
           Description = 'Shuts down and restarts this host on WOLng packets.'
           UpgradeCode = 'E055F461-6B85-444A-8EA4-58F5092E6304' }
    )
    foreach ($s in $services) {
        Invoke-Wix "$here\service.wxs" "$OutDir\$($s.Program)-$Version-$Arch.msi" @(
            "Program=$($s.Program)", "Service=$($s.Service)", "Title=$($s.Title)",
            "Description=$($s.Description)", "UpgradeCode=$($s.UpgradeCode)", "Version=$Version",
            "Exe=$BinDir\$($s.Program).exe")
    }
    Invoke-Wix "$here\wolng.wxs" "$OutDir\wolng-$Version-$Arch.msi" @("Version=$Version", "Exe=$BinDir\wolng.exe")

    $stage = Join-Path ([IO.Path]::GetTempPath()) "wolng-zip-$PID"
    New-Item -ItemType Directory -Force $stage | Out-Null
    Copy-Item "$BinDir\wolng.exe", "$root\LICENSE", "$root\NOTICE" $stage
    Compress-Archive -Path "$stage\*" -DestinationPath "$OutDir\wolng-$Version-windows-$Arch.zip" -Force
    Remove-Item -Recurse -Force $stage
    Get-ChildItem $OutDir -Filter "*$Version*" | Where-Object { $_.Extension -in '.msi', '.zip' } |
        ForEach-Object { $_.Name }
}
finally {
    Pop-Location
}
