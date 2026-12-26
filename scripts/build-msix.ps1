# Builds a Microsoft Store-ready MSIX package from a Release build directory.
# Usage:
#   pwsh -File .\scripts\build-msix.ps1 -Arch x64 -SourceDir .\build\x64\Release `
#     -IdentityName "n300l.LightgatePlayer" -Publisher "CN=DE5C2C62-3601-470B-A33E-BA9F1697A08A" `
#     -PublisherDisplayName "n300l" -Version "1.1.0.0"

[CmdletBinding()]
param(
    [ValidateSet('x64', 'arm64')]
    [string]$Arch = 'x64',
    [string]$SourceDir = '',
    [string]$OutputDir = '',
    [string]$IdentityName = 'n300l.LightgatePlayer',
    [string]$Publisher = 'CN=DE5C2C62-3601-470B-A33E-BA9F1697A08A',
    [string]$PublisherDisplayName = 'n300l',
    [string]$Version = '1.1.1.0',
    [string]$DisplayName = 'Lightgate Player'
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
if ([string]::IsNullOrWhiteSpace($SourceDir)) {
    $plat = if ($Arch -eq 'arm64') { 'ARM64' } else { 'x64' }
    $SourceDir = Join-Path $repoRoot "build\$plat\Release"
}
if ([string]::IsNullOrWhiteSpace($OutputDir)) {
    $OutputDir = Join-Path $repoRoot 'dist'
}
$srcFull = [System.IO.Path]::GetFullPath($SourceDir)
$outFull = [System.IO.Path]::GetFullPath($OutputDir)

if (-not (Test-Path (Join-Path $srcFull 'MpcWin11.exe'))) {
    throw "MpcWin11.exe not found in $srcFull"
}
if ($Version -notmatch '^\d+\.\d+\.\d+\.\d+$') {
    throw "MSIX Version must be 4-part (e.g. 1.0.8.0), got: $Version"
}

$makeappx = Get-Command makeappx.exe -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
if (-not $makeappx) {
    $makeappx = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin" -Recurse -Filter 'makeappx.exe' -ErrorAction SilentlyContinue |
        Where-Object { $_.FullName -match '\\x64\\' } |
        Sort-Object FullName -Descending |
        Select-Object -First 1 -ExpandProperty FullName
}
if (-not $makeappx) {
    throw 'makeappx.exe not found. Install Windows 10/11 SDK.'
}

$stage = Join-Path ([System.IO.Path]::GetTempPath()) ("mpc-win11-msix-" + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $stage -Force | Out-Null
New-Item -ItemType Directory -Path $outFull -Force | Out-Null

try {
    Copy-Item -Path (Join-Path $srcFull '*') -Destination $stage -Recurse -Force

    # Remove files disallowed or unwanted in Microsoft Store MSIX packages
    # (apply-update.ps1 violates Store Policy 10.2.2; register-open-with.ps1 conflicts with fileTypeAssociation)
    Get-ChildItem -Path $stage -Recurse -Directory -Filter '__pycache__' | Remove-Item -Recurse -Force
    Get-ChildItem -Path $stage -Recurse -File -Include '*.pdb','*.lib','*.exp','*.ilk','*.iobj','*.ipdb','*.pyc','portable.flag','settings.json','positions.json','*.dmp','apply-update.ps1','register-open-with.ps1' |
        Remove-Item -Force -ErrorAction SilentlyContinue
    Remove-Item -Path (Join-Path $stage 'logs') -Recurse -Force -ErrorAction SilentlyContinue

    # Legal docs required for GPL-3.0 + Store Policy 10.5.1
    foreach ($doc in @('LICENSE', 'THIRD_PARTY_NOTICES.txt', 'PRIVACY.md', 'SECURITY.md', 'CODE_SIGNING_POLICY.md')) {
        $p = Join-Path $repoRoot $doc
        if (Test-Path $p) {
            Copy-Item -Path $p -Destination $stage -Force
        }
    }

    # Copy Microsoft Store tile/logo PNG assets
    $assetsDst = Join-Path $stage 'Assets'
    New-Item -ItemType Directory -Path $assetsDst -Force | Out-Null
    Copy-Item -Path (Join-Path $repoRoot 'Assets\Store\*.png') -Destination $assetsDst -Force

    # Render AppxManifest.xml with exact Partner Center identity fields
    $escDisplay = [System.Security.SecurityElement]::Escape($DisplayName)
    $manifestTpl = Get-Content -Path (Join-Path $repoRoot 'installer\msix\Package.appxmanifest') -Raw -Encoding UTF8
    $manifestOut = $manifestTpl.
        Replace('__IDENTITY_NAME__', [System.Security.SecurityElement]::Escape($IdentityName)).
        Replace('__PUBLISHER__', [System.Security.SecurityElement]::Escape($Publisher)).
        Replace('__PUBLISHER_DISPLAY_NAME__', [System.Security.SecurityElement]::Escape($PublisherDisplayName)).
        Replace('__VERSION__', $Version).
        Replace('__ARCH__', $Arch).
        Replace('DisplayName="MPC-HC Win11"', "DisplayName=`"$escDisplay`"").
        Replace('ShortName="MPC-HC Win11"', "ShortName=`"$escDisplay`"").
        Replace('<DisplayName>MPC-HC Win11</DisplayName>', "<DisplayName>$escDisplay</DisplayName>")
    Set-Content -Path (Join-Path $stage 'AppxManifest.xml') -Value $manifestOut -Encoding UTF8

    $safePrefix = ($DisplayName -replace '[^A-Za-z0-9._-]', '')
    if ([string]::IsNullOrWhiteSpace($safePrefix)) { $safePrefix = 'MpcWin11' }
    $msixPath = Join-Path $outFull "$safePrefix-$Version-$Arch.msix"
    Write-Host "Packing MSIX via $makeappx -> $msixPath ..." -ForegroundColor Cyan
    & $makeappx pack /d $stage /p $msixPath /o
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path $msixPath)) {
        throw "makeappx.exe failed with exit code $LASTEXITCODE"
    }

    $hash = (Get-FileHash -Path $msixPath -Algorithm SHA256).Hash
    Write-Host "MSIX created: $msixPath" -ForegroundColor Green
    Write-Host "SHA256:       $hash" -ForegroundColor Yellow
}
finally {
    if ($stage -and (Test-Path $stage)) {
        Remove-Item -Path $stage -Recurse -Force -ErrorAction SilentlyContinue
    }
}
