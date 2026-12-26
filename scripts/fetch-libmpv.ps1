# Fetches the pinned shinchiro/mpv-winbuild-cmake dev archive for x64 or ARM64,
# verifies its SHA256 checksum, extracts libmpv headers + libmpv-2.dll,
# verifies the DLL PE machine type, and generates the MSVC import library (mpv.lib)
# into third_party/libmpv/.

[CmdletBinding()]
param(
    [ValidateSet('x64', 'arm64')]
    [string]$Arch = 'x64',
    [string]$Destination = '',
    [string]$ReleaseTag = '20261210',
    [string]$AssetName = '',
    [string]$ExpectedSha256 = ''
)

$ErrorActionPreference = 'Stop'

if ([string]::IsNullOrWhiteSpace($AssetName) -or [string]::IsNullOrWhiteSpace($ExpectedSha256)) {
    if ($Arch -eq 'arm64') {
        $AssetName = 'mpv-dev-aarch64-20261210-git-afd386480c.7z'
        $ExpectedSha256 = '2d6c2be4386b90a7f93340df0382272b16769849e1002a055a85dbc7a31786d9'
    }
    else {
        $AssetName = 'mpv-dev-x86_64-20261210-git-afd386480c.7z'
        $ExpectedSha256 = '9f7cb0c52e4e1297aa5ab2e33fe59273b81646a8d93b9361042d8d4c875d3af5'
    }
}

$expectedMachine = if ($Arch -eq 'arm64') { 0xAA64 } else { 0x8664 }
$libMachineArg = if ($Arch -eq 'arm64') { '/machine:ARM64' } else { '/machine:x64' }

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

function Get-PeMachine([string]$Path) {
    $fs = [System.IO.File]::OpenRead($Path)
    try {
        $br = New-Object System.IO.BinaryReader($fs)
        $mz = $br.ReadUInt16()
        if ($mz -ne 0x5A4D) { throw "Invalid PE header (no MZ signature): $Path" }
        $fs.Seek(0x3C, [System.IO.SeekOrigin]::Begin) | Out-Null
        $peOffset = $br.ReadUInt32()
        $fs.Seek($peOffset, [System.IO.SeekOrigin]::Begin) | Out-Null
        $peSig = $br.ReadUInt32()
        if ($peSig -ne 0x00004550) { throw "Invalid PE signature: $Path" }
        return $br.ReadUInt16()
    }
    finally {
        $fs.Dispose()
    }
}

try {
    $archivePath = Join-Path $tempDir $AssetName
    Write-Host "Downloading pinned $Arch libmpv ($ReleaseTag / $AssetName)..." -ForegroundColor Cyan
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
    $dllMachine = Get-PeMachine $dll.FullName
    if ($dllMachine -ne $expectedMachine) {
        throw ("libmpv-2.dll architecture mismatch! Expected 0x{0:X4} ({1}), got 0x{2:X4}." -f $expectedMachine, $Arch, $dllMachine)
    }
    Write-Host ("libmpv-2.dll PE machine verified: 0x{0:X4} ({1})" -f $dllMachine, $Arch) -ForegroundColor Green

    $destDll = Join-Path $destFull 'libmpv-2.dll'

    # Resolve MSVC lib.exe and dumpbin.exe (native ARM64 host, x64->ARM64 cross, or x64 host)
    $libExe = Get-Command lib.exe -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
    $dumpbinExe = Get-Command dumpbin.exe -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
    if (-not $libExe -or -not $dumpbinExe) {
        $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
        if (-not (Test-Path $vswhere)) {
            $vswhere = "$env:ProgramFiles\Microsoft Visual Studio\Installer\vswhere.exe"
        }
        if (Test-Path $vswhere) {
            $vsRoot = & $vswhere -latest -products * -property installationPath
            if ($vsRoot) {
                $hostSubDirs = if ($Arch -eq 'arm64') {
                    @('bin\Hostarm64\arm64', 'bin\Hostx64\arm64', 'bin\Hostarm64\x64', 'bin\Hostx64\x64')
                }
                else {
                    @('bin\Hostx64\x64', 'bin\Hostarm64\x64')
                }
                $vcBin = Get-ChildItem -Path "$vsRoot\VC\Tools\MSVC" -Directory -ErrorAction SilentlyContinue |
                    Sort-Object Name -Descending |
                    ForEach-Object {
                        $verDir = $_.FullName
                        foreach ($sub in $hostSubDirs) {
                            $candidate = Join-Path $verDir $sub
                            if (Test-Path (Join-Path $candidate 'lib.exe')) {
                                $candidate
                                break
                            }
                        }
                    } |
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

    if (-not $libExe -or -not (Test-Path $libExe)) {
        throw "lib.exe not found; cannot generate MSVC import library mpv.lib."
    }
    Write-Host "Generating MSVC import library mpv.lib ($libMachineArg) via $libExe..." -ForegroundColor Cyan
    & $libExe '/nologo' "/def:$mpvDef" "/out:$mpvLib" $libMachineArg | Out-Null
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path $mpvLib)) {
        throw "lib.exe failed generating mpv.lib (exit $LASTEXITCODE)."
    }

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

    Write-Host "Pinned $Arch libmpv ready in: $destFull (mpv.lib + libmpv-2.dll verified)" -ForegroundColor Green
}
finally {
    if ($tempDir -and (Test-Path $tempDir)) {
        Remove-Item -Path $tempDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}
