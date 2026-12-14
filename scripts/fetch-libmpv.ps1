# Fetches the latest shinchiro/mpv-winbuild-cmake x86_64 dev archive
# and extracts libmpv headers, libmpv-2.dll, and import library into third_party/libmpv/.

[CmdletBinding()]
param(
    [string]$Destination = (Join-Path $PSScriptRoot '..\third_party\libmpv'),
    [switch]$PreferGenericX64
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$destFull = [System.IO.Path]::GetFullPath($Destination)
$apiUrl = 'https://api.github.com/repos/shinchiro/mpv-winbuild-cmake/releases/latest'

Write-Host "Querying latest release: $apiUrl" -ForegroundColor Cyan
$headers = @{
    'User-Agent' = 'mpc-win11-fetch-libmpv/1.0'
    'Accept'     = 'application/vnd.github+json'
}
$release = Invoke-RestMethod -Uri $apiUrl -Headers $headers -Method Get

$asset = $null
if (-not $PreferGenericX64) {
    $asset = $release.assets | Where-Object { $_.name -match '^mpv-dev-x86_64-v3-.*\.7z$' } | Select-Object -First 1
}
if (-not $asset) {
    $asset = $release.assets | Where-Object { $_.name -match '^mpv-dev-x86_64-(?!v3-).*\.7z$' } | Select-Object -First 1
}
if (-not $asset) {
    Write-Error "No matching mpv-dev-x86_64 archive found in release $($release.tag_name)."
    exit 1
}

Write-Host "Selected asset: $($asset.name) (tag: $($release.tag_name))" -ForegroundColor Green

$tempDir = Join-Path ([System.IO.Path]::GetTempPath()) ("mpc-win11-libmpv-" + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $tempDir -Force | Out-Null

try {
    $archivePath = Join-Path $tempDir $asset.name
    Write-Host "Downloading $($asset.browser_download_url)..." -ForegroundColor Cyan
    Invoke-WebRequest -Uri $asset.browser_download_url -OutFile $archivePath -UseBasicParsing

    $hash = Get-FileHash -Path $archivePath -Algorithm SHA256
    Write-Host "Archive SHA256: $($hash.Hash)" -ForegroundColor Yellow

    $sevenZip = Get-Command 7z -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source
    if (-not $sevenZip) {
        $candidates = @(
            'C:\Program Files\7-Zip\7z.exe',
            'C:\Program Files (x86)\7-Zip\7z.exe'
        )
        $sevenZip = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
    }

    if (-not $sevenZip) {
        Write-Warning '7-Zip (7z.exe) was not found. Install it (e.g. choco install 7zip -y) and extract manually.'
        Write-Host "Downloaded archive kept at: $archivePath"
        Write-Host "Target directory: $destFull"
        # Prevent cleanup so the user can extract it manually.
        $tempDir = $null
        exit 2
    }

    $extractDir = Join-Path $tempDir 'extracted'
    New-Item -ItemType Directory -Path $extractDir -Force | Out-Null
    Write-Host "Extracting archive using $sevenZip..." -ForegroundColor Cyan
    & $sevenZip x $archivePath "-o$extractDir" -y | Out-Null
    if ($LASTEXITCODE -ne 0) {
        Write-Error "7z extraction failed with exit code $LASTEXITCODE."
        exit $LASTEXITCODE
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
    if ($dll) {
        Copy-Item -Path $dll.FullName -Destination (Join-Path $destFull 'libmpv-2.dll') -Force
        $dllHash = Get-FileHash -Path (Join-Path $destFull 'libmpv-2.dll') -Algorithm SHA256
        Write-Host "libmpv-2.dll SHA256: $($dllHash.Hash)" -ForegroundColor Yellow
    }

    $importLibs = Get-ChildItem -Path $extractDir -Recurse -File | Where-Object {
        $_.Name -in @('libmpv.dll.a', 'mpv.lib', 'libmpv-2.lib')
    }
    foreach ($lib in $importLibs) {
        Copy-Item -Path $lib.FullName -Destination (Join-Path $destFull $lib.Name) -Force
    }

    Write-Host "libmpv dev files extracted to: $destFull" -ForegroundColor Green
    Write-Host "Repo root: $repoRoot"
}
finally {
    if ($tempDir -and (Test-Path $tempDir)) {
        Remove-Item -Path $tempDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}
