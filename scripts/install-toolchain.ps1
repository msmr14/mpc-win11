# Idempotent elevated installer for the MPC-Win11 native C++/WinRT x64 toolchain.
# Requires Administrator PowerShell and Chocolatey (choco).

[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'

function Test-IsAdmin {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object Security.Principal.WindowsPrincipal($identity)
    return $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

if (-not (Test-IsAdmin)) {
    Write-Error 'Please run this script from an elevated (Administrator) PowerShell prompt.'
    exit 1
}

if (-not (Get-Command choco -ErrorAction SilentlyContinue)) {
    Write-Error 'Chocolatey (choco) is required but was not found in PATH.'
    exit 1
}

$vsWhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$hasVcTools = $false
if (Test-Path $vsWhere) {
    $installPath = & $vsWhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not [string]::IsNullOrWhiteSpace($installPath)) {
        $hasVcTools = $true
    }
}

$sdkRoot = "${env:ProgramFiles(x86)}\Windows Kits\10\Include\10.0.26100.0"
$hasSdk26100 = Test-Path $sdkRoot

if ($hasVcTools -and $hasSdk26100) {
    Write-Host 'Visual Studio Build Tools (VCTools) and Windows 11 SDK 10.0.26100 are already installed.' -ForegroundColor Green
    exit 0
}

Write-Host 'Installing Visual Studio 2022 Build Tools with VCTools and Windows 11 SDK 26100...' -ForegroundColor Cyan
$params = '--add Microsoft.VisualStudio.Workload.VCTools --add Microsoft.VisualStudio.Component.Windows11SDK.26100 --includeRecommended --quiet'
choco install visualstudio2022buildtools --package-parameters $params -y

if ($LASTEXITCODE -ne 0) {
    Write-Error "Chocolatey installation failed with exit code $LASTEXITCODE."
    exit $LASTEXITCODE
}

Write-Host 'Toolchain installation complete. Open a Developer Command Prompt or run msbuild -restore.' -ForegroundColor Green
