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

<#
.SYNOPSIS
  Runs all tests in the test VM, then breaks WMI step by step for the error paths of the WMI adapter (TST-4).

.DESCRIPTION
  Only for the throwaway test VM with Hyper-V and the guest VM -Guest: it ends the WMI service, deletes the
  Hyper-V namespace and changes the registration of the WMI locator. tools\coverage-vm.ps1 runs it under
  OpenCppCoverage.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Bin,
    [string]$Guest = 'wolng-guest'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$failed = @()

function Invoke-Tests([string]$what, [string]$exe, [string[]]$arguments, [hashtable]$environment = @{}) {
    Write-Host "==== $what"
    foreach ($k in $environment.Keys) { Set-Item "Env:$k" $environment[$k] }
    & (Join-Path $Bin $exe) @arguments
    if ($LASTEXITCODE -ne 0) { $script:failed += $what }
    foreach ($k in $environment.Keys) { Remove-Item "Env:$k" }
}

function Test-Broken([string]$what, [string]$expected) {
    Invoke-Tests $what 'wolng_tests.exe' @('--gtest_filter=HyperVVmBroken.*') @{ WOLNG_HYPERV_VM_BROKEN = $expected }
}

$env:WOLNG_HYPERV_VM = $Guest
Invoke-Tests 'unit tests' 'wolng_tests.exe' @()
Invoke-Tests 'integration tests' 'wolng_integration_tests.exe' @()
Invoke-Tests 'job wait interrupted' 'wolng_tests.exe' @('--gtest_filter=HyperVVm.WaitJobInterrupted') @{ WOLNG_HYPERV_VM_INTERRUPT = '1' }
Start-Service Winmgmt

# The WMI locator points to a missing DLL.
Add-Type -Namespace Wolng -Name Privilege -MemberDefinition @'
[DllImport("advapi32.dll", SetLastError = true)] static extern bool OpenProcessToken(IntPtr process, uint access, out IntPtr token);
[DllImport("advapi32.dll", SetLastError = true, CharSet = CharSet.Unicode)] static extern bool LookupPrivilegeValue(string system, string name, out long luid);
[DllImport("advapi32.dll", SetLastError = true)] static extern bool AdjustTokenPrivileges(IntPtr token, bool disableAll, ref TokenPrivileges state, int length, IntPtr previous, IntPtr returned);
[DllImport("kernel32.dll")] static extern IntPtr GetCurrentProcess();
[StructLayout(LayoutKind.Sequential, Pack = 1)] struct TokenPrivileges { public int Count; public long Luid; public int Attributes; }
public static void Enable(string name) {
    IntPtr token;
    if (!OpenProcessToken(GetCurrentProcess(), 0x28, out token)) throw new System.ComponentModel.Win32Exception();
    var state = new TokenPrivileges { Count = 1, Attributes = 2 };
    if (!LookupPrivilegeValue(null, name, out state.Luid)) throw new System.ComponentModel.Win32Exception();
    if (!AdjustTokenPrivileges(token, false, ref state, 0, IntPtr.Zero, IntPtr.Zero)) throw new System.ComponentModel.Win32Exception();
}
'@
[Wolng.Privilege]::Enable('SeTakeOwnershipPrivilege')
$path = 'SOFTWARE\Classes\CLSID\{4590F811-1D3A-11D0-891F-00AA004B2E24}\InprocServer32'
$key = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($path,
    [Microsoft.Win32.RegistryKeyPermissionCheck]::ReadWriteSubTree, [Security.AccessControl.RegistryRights]::TakeOwnership)
$admins = New-Object Security.Principal.SecurityIdentifier('S-1-5-32-544')
$acl = $key.GetAccessControl([Security.AccessControl.AccessControlSections]::None)
$acl.SetOwner($admins)
$key.SetAccessControl($acl)
$key.Close()
$key = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($path,
    [Microsoft.Win32.RegistryKeyPermissionCheck]::ReadWriteSubTree, [Security.AccessControl.RegistryRights]::ChangePermissions)
$acl = $key.GetAccessControl()
$acl.AddAccessRule((New-Object Security.AccessControl.RegistryAccessRule($admins, 'FullControl', 'Allow')))
$key.SetAccessControl($acl)
$key.Close()
$key = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey($path, $true)
$original = $key.GetValue('')
$key.SetValue('', 'C:\wolng-missing\wbemprox.dll')
Test-Broken 'locator missing' 'CoCreateInstance'
$key.SetValue('', $original)
$key.Close()

# No Hyper-V namespace.
Get-CimInstance -Namespace root/virtualization -ClassName __Namespace -Filter "Name='v2'" | Remove-CimInstance
Test-Broken 'namespace missing' 'err_hyperv_missing'

# No WMI service.
Set-Service Winmgmt -StartupType Disabled
Stop-Service Winmgmt -Force
Test-Broken 'service missing' 'ConnectServer'

if ($failed) {
    Write-Host "FAILED: $($failed -join ', ')"
    exit 1
}
Write-Host 'All runs passed'
