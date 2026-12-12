# SPDX-License-Identifier: AGPL-3.0-or-later
<#
.SYNOPSIS
  In the test VM: runs tools\hyperv-vm-driver.ps1 under OpenCppCoverage and writes build\coverage-vm.xml.

.DESCRIPTION
  The binaries come built from the host (preset windows-x64-coverage). On the host,
  tools\coverage-vm-store.ps1 turns the report into tests\coverage-data\vm.*, which the
  Coverage job merges (spec TST-5).
#>
[CmdletBinding()]
param([string]$Guest = 'wolng-guest')

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$bin = Join-Path $repo 'build\windows-x64-coverage'
$occ = Join-Path $env:ProgramFiles 'OpenCppCoverage\OpenCppCoverage.exe'
$report = Join-Path $repo 'build\coverage-vm.xml'
Remove-Item $report -ErrorAction SilentlyContinue

& $occ --quiet --sources "$repo\src" --cover_children --working_dir $repo `
    --export_type "cobertura:$report" `
    -- powershell -NoProfile -ExecutionPolicy Bypass -File "$repo\tools\hyperv-vm-driver.ps1" -Bin "$bin\src" -Guest $Guest
$rc = $LASTEXITCODE
if ($rc -ne 0) { throw "The tests in the VM failed (exit $rc)." }
if (-not (Test-Path $report)) { throw 'No coverage report.' }
Write-Host "wrote $report"
