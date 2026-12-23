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

# Builds the Windows packages (PKG-1) from release programs: the service MSI with one feature per module, the
# sender MSI and the portable sender ZIP. Usage: build-windows.ps1 -BinDir <dir> -Version X.Y.Z -Arch x64|arm64 -OutDir <dir>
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
    $extensions = dotnet tool run wix extension list
    foreach ($extension in 'WixToolset.Util.wixext', 'WixToolset.UI.wixext') {
        if (-not ($extensions -match "$extension 5.0.2")) {
            dotnet tool run wix extension add "$extension/5.0.2" | Out-Null
        }
    }

    function Invoke-Wix([string] $Source, [string] $Msi, [string[]] $Defines, [string[]] $Localization) {
        $arguments = @('build', '-ext', 'WixToolset.Util.wixext', '-ext', 'WixToolset.UI.wixext', '-arch', $Arch,
            '-pdbtype', 'none', '-o', $Msi, $Source) + $Localization
        foreach ($define in $Defines) { $arguments += @('-d', $define) }
        dotnet tool run wix @arguments
        if ($LASTEXITCODE -ne 0) { throw "wix build failed: $Msi" }
    }

    # The license as RTF for the license page of the installer.
    $rtf = Join-Path ([IO.Path]::GetTempPath()) "wolng-license-$PID.rtf"
    $lines = (Get-Content "$root\LICENSE") | ForEach-Object {
        $_.Replace('\', '\\').Replace('{', '\{').Replace('}', '\}')
    }
    $body = '{\rtf1\ansi\deff0{\fonttbl{\f0 Consolas;}}\f0\fs16 ' + ($lines -join "\par`r`n") + '}'
    [IO.File]::WriteAllText($rtf, $body, [Text.Encoding]::ASCII)

    Invoke-Wix "$here\service.wxs" "$OutDir\wolngd-$Version-$Arch.msi" @(
        'Program=wolngd', 'Service=WOLng', 'Title=WOLng service',
        'Description=Starts and stops this host, VMs and containers and forwards WOLng packets.',
        'UpgradeCode=575B77F2-E716-44D7-9454-7EEE4772F11A', "Version=$Version", "Exe=$BinDir\wolngd.exe",
        "BinDir=$BinDir", "Assets=$root\assets", "LicenseRtf=$rtf") @('-culture', 'en-US', '-loc', "$here\bitmaps.wxl")
    Remove-Item $rtf
    Invoke-Wix "$here\wolng.wxs" "$OutDir\wolng-$Version-$Arch.msi" @(
        "Version=$Version", "Exe=$BinDir\wolng.exe", "Assets=$root\assets")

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
