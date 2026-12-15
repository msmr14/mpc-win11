# Fetches the pinned shinchiro/mpv-winbuild-cmake generic x86_64 dev archive,
# verifies its SHA256 checksum, extracts libmpv headers + libmpv-2.dll,
# and generates the MSVC import library (mpv.lib) into third_party/libmpv/.

[CmdletBinding()]
param(
    [string]$Destination = (Join-Path $PSScriptRoot '..\third_party\libmpv'),
    [string]$ReleaseTag = '20261210',
    [string]$AssetName = 'mpv-dev-x86_64-20261210-git-afd386480c.7z',
    [string]$ExpectedSha256 = '9f7cb0c52e4e1297aa5ab2e33fe59273b81646a8d93b9361042d8d4c875d3af5'
)

$ErrorActionPreference = 'Stop'

$destFull = [System.IO.Path]::GetFullPath($Destination)
$downloadUrl = "https://github.com/shinchiro/mpv-winbuild-cmake/releases/download/$ReleaseTag/$AssetName"

$tempDir = Join-Path ([System.IO.Path]::GetTempPath()) ("mpc-win11-libmpv-" + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $tempDir -Force | Out-Null

try {
    $archivePath = Join-Path $tempDir $AssetName
    Write-Host "Downloading pinned libmpv ($ReleaseTag / $AssetName)..." -ForegroundColor Cyan
    Invoke-WebRequest -Uri $downloadUrl -OutFile $archivePath -UseBasicParsing

    $actualSha256 = (Get-FileHash -Path $archivePath -Algorithm SHA256).Hash.ToLowerInvariant()
    $expectedLower = $ExpectedSha256.ToLowerInvariant()
    Write-Host "Archive SHA256: $actualSha256" -ForegroundColor Yellow
    if ($actualSha256 -ne $expectedLower) {
        throw "SHA256 mismatch for $AssetName! Expected $expectedLower, got $actualSha256"
    }
    Write-Host "SHA256 verified OK." -ForegroundColor Green

    $sevenZip = Get-Command 7z -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
    if (-not $sevenZip) {
        $candidates = @(
            'C:\Program Files\7-Zip\7z.exe',
            'C:\Program Files (x86)\7-Zip\7z.exe'
        )
        $sevenZip = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
    }
    if (-not $sevenZip) {
        throw '7-Zip (7z.exe) was not found. Install 7-Zip (e.g. winget install 7zip.7zip) and re-run.'
    }

    $extractDir = Join-Path $tempDir 'extracted'
    New-Item -ItemType Directory -Path $extractDir -Force | Out-Null
    Write-Host "Extracting archive using $sevenZip..." -ForegroundColor Cyan
    & $sevenZip x $archivePath "-o$extractDir" -y | Out-Null
    if ($LASTEXITCODE -ne 0) {
        throw "7z extraction failed with exit code $LASTEXITCODE."
    }

    $includeDest = Join-Path $destFull 'include\mpv'
    New-Item -ItemType Directory -Path $includeDest -Force | Out-Null

    $mpvHeaders = Get-ChildItem -Path $extractDir -Recurse -File | Where-Object {
        $_.DirectoryName -match '[\\/]include[\\/]mpv$'
    }
    foreach ($hdr in $mpvHeaders) {
        Copy-Item -Path $hdr.FullName -Destination (Join-Path $includeDest $hdr.Name) -Force
    }

    $dll = Get-ChildItem -Path $extractDir -Recurse -Filter 'libmpv-2.dll' -File | Select-Object -First 1
    if (-not $dll) {
        throw "libmpv-2.dll not found inside $AssetName."
    }
    Copy-Item -Path $dll.FullName -Destination (Join-Path $destFull 'libmpv-2.dll') -Force

    foreach ($name in @('libmpv.dll.a', 'mpv.def', 'mpv.lib', 'libmpv-2.lib')) {
        $f = Get-ChildItem -Path $extractDir -Recurse -Filter $name -File | Select-Object -First 1
        if ($f) {
            Copy-Item -Path $f.FullName -Destination (Join-Path $destFull $name) -Force
        }
    }

    # Generate MSVC import library mpv.lib from mpv.def if not already provided
    $mpvDef = Join-Path $destFull 'mpv.def'
    $mpvLib = Join-Path $destFull 'mpv.lib'
    if ((Test-Path $mpvDef) -and -not (Test-Path $mpvLib)) {
        $libExe = Get-Command lib.exe -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
        if (-not $libExe) {
            $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
            if (Test-Path $vswhere) {
                $vsRoot = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
                if ($vsRoot) {
                    $libExe = Get-ChildItem -Path "$vsRoot\VC\Tools\MSVC" -Recurse -Filter 'lib.exe' -ErrorAction SilentlyContinue |
                        Where-Object { $_.FullName -match 'Hostx64\\x64\\lib\.exe$' } |
                        Select-Object -First 1 -ExpandProperty FullName
                }
            }
        }
        if ($libExe) {
            Write-Host "Generating MSVC import library mpv.lib via $libExe..." -ForegroundColor Cyan
            & $libExe "/def:$mpvDef" "/out:$mpvLib" '/machine:x64' | Out-Null
            if ($LASTEXITCODE -ne 0) {
                throw "lib.exe failed generating mpv.lib (exit $LASTEXITCODE)."
            }
        }
        else {
            Write-Warning "lib.exe not found; run from a VS Developer Prompt to generate mpv.lib from mpv.def."
        }
    }

    Write-Host "Pinned libmpv ready in: $destFull" -ForegroundColor Green
}
finally {
    if ($tempDir -and (Test-Path $tempDir)) {
        Remove-Item -Path $tempDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}
