# Builds MPC-Win11 Release x64 (unpackaged self-contained) and packages a portable ZIP in dist/.

[CmdletBinding()]
param(
    [switch]$WithLibMpv,
    [string]$Configuration = 'Release',
    [string]$Platform = 'x64'
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$slnPath = Join-Path $repoRoot 'MpcWin11.sln'
$libMpvDir = Join-Path $repoRoot 'third_party\libmpv'
$distDir = Join-Path $repoRoot 'dist'

$vsWhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $vsWhere)) {
    Write-Error 'vswhere.exe not found. Run scripts\install-toolchain.ps1 in an elevated PowerShell first.'
    exit 1
}

$vsPath = & $vsWhere -latest -products * -requires Microsoft.Component.MSBuild -property installationPath
if ([string]::IsNullOrWhiteSpace($vsPath)) {
    Write-Error 'Visual Studio / Build Tools with MSBuild not found. Run scripts\install-toolchain.ps1.'
    exit 1
}

$msbuild = Join-Path $vsPath 'MSBuild\Current\Bin\MSBuild.exe'
if (-not (Test-Path $msbuild)) {
    $msbuild = Join-Path $vsPath 'MSBuild\Current\Bin\amd64\MSBuild.exe'
}
if (-not (Test-Path $msbuild)) {
    Write-Error "MSBuild.exe not found under $vsPath."
    exit 1
}

Write-Host "Using MSBuild: $msbuild" -ForegroundColor Cyan

$msbuildArgs = @(
    $slnPath,
    '-restore',
    "-p:Configuration=$Configuration",
    "-p:Platform=$Platform",
    '-p:WindowsPackageType=None',
    '-p:WindowsAppSDKSelfContained=true',
    '-m'
)

if ($WithLibMpv) {
    if (-not (Test-Path (Join-Path $libMpvDir 'include\mpv\client.h'))) {
        Write-Error "third_party\libmpv headers not found. Run scripts\fetch-libmpv.ps1 first."
        exit 1
    }
    $msbuildArgs += '-p:MPC_HAS_LIBMPV=1'
    Write-Host 'Building with MPC_HAS_LIBMPV=1' -ForegroundColor Yellow
}

& $msbuild @msbuildArgs
if ($LASTEXITCODE -ne 0) {
    Write-Error "MSBuild failed with exit code $LASTEXITCODE."
    exit $LASTEXITCODE
}

$outDir = Join-Path $repoRoot "build\$Platform\$Configuration"
if (-not (Test-Path $outDir)) {
    Write-Error "Expected build output directory not found: $outDir"
    exit 1
}

$stagingDir = Join-Path $distDir "staging-$Platform-$Configuration"
if (Test-Path $stagingDir) {
    Remove-Item -Path $stagingDir -Recurse -Force
}
New-Item -ItemType Directory -Path $stagingDir -Force | Out-Null

Copy-Item -Path (Join-Path $outDir '*') -Destination $stagingDir -Recurse -Force

if ($WithLibMpv -and (Test-Path (Join-Path $libMpvDir 'libmpv-2.dll'))) {
    Copy-Item -Path (Join-Path $libMpvDir 'libmpv-2.dll') -Destination (Join-Path $stagingDir 'libmpv-2.dll') -Force
}

Set-Content -Path (Join-Path $stagingDir 'portable.flag') -Value 'MPC-Win11 portable mode enabled.' -Encoding ASCII

$zipName = "MpcWin11-$Platform-$Configuration-portable.zip"
$zipPath = Join-Path $distDir $zipName
if (Test-Path $zipPath) {
    Remove-Item -Path $zipPath -Force
}

Compress-Archive -Path (Join-Path $stagingDir '*') -DestinationPath $zipPath -CompressionLevel Optimal
Remove-Item -Path $stagingDir -Recurse -Force

$zipHash = Get-FileHash -Path $zipPath -Algorithm SHA256
Write-Host "Portable package created: $zipPath" -ForegroundColor Green
Write-Host "ZIP SHA256: $($zipHash.Hash)" -ForegroundColor Yellow
