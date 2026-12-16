# Fetches the pinned shinchiro/mpv-winbuild-cmake generic x86_64 dev archive,
# verifies its SHA256 checksum, extracts libmpv headers + libmpv-2.dll,
# and generates the MSVC import library (mpv.lib) into third_party/libmpv/.

[CmdletBinding()]
param(
    [string]$Destination = '',
    [string]$ReleaseTag = '20261210',
    [string]$AssetName = 'mpv-dev-x86_64-20261210-git-afd386480c.7z',
    [string]$ExpectedSha256 = '9f7cb0c52e4e1297aa5ab2e33fe59273b81646a8d93b9361042d8d4c875d3af5'
)

$ErrorActionPreference = 'Stop'

if ([IO.Path]::GetFileName($AssetName) -ne $AssetName) { throw "Invalid AssetName (expected plain file name): $AssetName" }
if ($ReleaseTag -notmatch '^[A-Za-z0-9._-]+$') { throw "Invalid ReleaseTag: $ReleaseTag" }

$scriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
if ([string]::IsNullOrWhiteSpace($Destination)) {
    $Destination = Join-Path $scriptDir '..\third_party\libmpv'
}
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

    $mpvHeaders = Get-ChildItem -Path $extractDir -Recurse -File | Where-Object {
        $_.DirectoryName -match '[\\/]include[\\/]mpv$'
    }
    if (-not $mpvHeaders -or $mpvHeaders.Count -eq 0) {
        throw "mpv headers not found inside $AssetName."
    }

    $dll = Get-ChildItem -Path $extractDir -Recurse -Filter 'libmpv-2.dll' -File | Select-Object -First 1
    if (-not $dll) {
        throw "libmpv-2.dll not found inside $AssetName."
    }
    $destDll = Join-Path $destFull 'libmpv-2.dll'
    # Destination is only written at the publish step below, after mpv.lib generation succeeds.

    # Resolve MSVC Hostx64\x64 tools (lib.exe and dumpbin.exe)
    $libExe = Get-Command lib.exe -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
    $dumpbinExe = Get-Command dumpbin.exe -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
    if (-not $libExe -or -not $dumpbinExe) {
        $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
        if (Test-Path $vswhere) {
            $vsRoot = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
            if ($vsRoot) {
                $vcBin = Get-ChildItem -Path "$vsRoot\VC\Tools\MSVC" -Directory -ErrorAction SilentlyContinue |
                    Sort-Object Name -Descending |
                    ForEach-Object { Join-Path $_.FullName 'bin\Hostx64\x64' } |
                    Where-Object { Test-Path (Join-Path $_ 'lib.exe') } |
                    Select-Object -First 1
                if ($vcBin) {
                    if (-not $libExe) { $libExe = Join-Path $vcBin 'lib.exe' }
                    if (-not $dumpbinExe) { $dumpbinExe = Join-Path $vcBin 'dumpbin.exe' }
                }
            }
        }
    }

    $mpvDef = Join-Path $tempDir 'mpv.def'
    $mpvLib = Join-Path $tempDir 'mpv.lib'

    # Generate mpv.def directly from libmpv-2.dll exports if not bundled in archive
    $srcDef = Get-ChildItem -Path $extractDir -Recurse -Filter 'mpv.def' -File | Select-Object -First 1
    if ($srcDef) {
        Copy-Item -Path $srcDef.FullName -Destination $mpvDef -Force
    }
    else {
        if (-not $dumpbinExe -or -not (Test-Path $dumpbinExe)) {
            throw "mpv.def not in archive and dumpbin.exe not found to generate it."
        }
        Write-Host "Generating mpv.def from libmpv-2.dll exports..." -ForegroundColor Cyan
        $exports = & $dumpbinExe /nologo /exports $dll.FullName
        $symbols = @()
        foreach ($line in $exports) {
            if ($line -match '^\s+\d+\s+[0-9A-Fa-f]+\s+[0-9A-Fa-f]+\s+(mpv_[A-Za-z0-9_]+)') {
                $symbols += $Matches[1]
            }
        }
        if ($symbols.Count -lt 10) {
            throw "Failed to extract mpv_* exports from $destDll (found $($symbols.Count))."
        }
        $defLines = @('LIBRARY libmpv-2.dll', 'EXPORTS') + ($symbols | Sort-Object -Unique)
        Set-Content -Path $mpvDef -Value $defLines -Encoding ASCII
    }

    # Always generate fresh MSVC mpv.lib matching the downloaded libmpv-2.dll (in temp, before publishing)
    if (-not $libExe -or -not (Test-Path $libExe)) {
        throw "lib.exe not found; cannot generate MSVC import library mpv.lib."
    }
    Write-Host "Generating MSVC import library mpv.lib via $libExe..." -ForegroundColor Cyan
    & $libExe '/nologo' "/def:$mpvDef" "/out:$mpvLib" '/machine:x64' | Out-Null
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path $mpvLib)) {
        throw "lib.exe failed generating mpv.lib (exit $LASTEXITCODE)."
    }

    # Publish verified files to destination only after generation succeeded.
    New-Item -ItemType Directory -Path $includeDest -Force | Out-Null
    New-Item -ItemType Directory -Path $destFull -Force | Out-Null
    foreach ($hdr in $mpvHeaders) {
        Copy-Item -Path $hdr.FullName -Destination (Join-Path $includeDest $hdr.Name) -Force
    }
    Copy-Item -Path $dll.FullName -Destination $destDll -Force
    foreach ($name in @('libmpv.dll.a', 'libmpv-2.lib')) {
        $f = Get-ChildItem -Path $extractDir -Recurse -Filter $name -File | Select-Object -First 1
        if ($f) {
            Copy-Item -Path $f.FullName -Destination (Join-Path $destFull $name) -Force
        }
    }
    Copy-Item -Path $mpvDef -Destination (Join-Path $destFull 'mpv.def') -Force
    Copy-Item -Path $mpvLib -Destination (Join-Path $destFull 'mpv.lib') -Force

    Write-Host "Pinned libmpv ready in: $destFull (mpv.lib + libmpv-2.dll verified)" -ForegroundColor Green
}
finally {
    if ($tempDir -and (Test-Path $tempDir)) {
        Remove-Item -Path $tempDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}
