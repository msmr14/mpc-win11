param(
    [Parameter(Mandatory=$true)][int]$PidToWait,
    [Parameter(Mandatory=$true)][ValidateSet("app","libmpv")][string]$Kind,
    [Parameter(Mandatory=$true)][string]$Archive,
    [Parameter(Mandatory=$true)][string]$TargetDir,
    [Parameter(Mandatory=$true)][string]$RelaunchExe
)

$ErrorActionPreference = "Stop"
$logDir = Join-Path $env:LOCALAPPDATA "MpcWin11\logs"
New-Item -ItemType Directory -Force -Path $logDir | Out-Null
$log = Join-Path $logDir "updater.log"

function Log([string]$msg) {
    $ts = (Get-Date).ToUniversalTime().ToString("yyyy-MM-ddTHH:mm:ssZ")
    Add-Content -Path $log -Value "$ts [$Kind] $msg" -Encoding UTF8
}

$extractDir = Join-Path (Split-Path $Archive -Parent) ("extract-" + [Guid]::NewGuid().ToString("N"))
$backups = @()

try {
    Log "Waiting for PID $PidToWait to exit..."
    $proc = Get-Process -Id $PidToWait -ErrorAction SilentlyContinue
    if ($proc) {
        if (-not $proc.WaitForExit(15000)) {
            Stop-Process -Id $PidToWait -Force -ErrorAction SilentlyContinue
            Start-Sleep -Milliseconds 500
        }
    }
    Start-Sleep -Milliseconds 300

    New-Item -ItemType Directory -Force -Path $extractDir | Out-Null
    Log "Extracting $Archive using bsdtar..."
    & tar.exe -xf $Archive -C $extractDir
    if ($LASTEXITCODE -ne 0) {
        throw "tar.exe extraction failed with exit code $LASTEXITCODE"
    }

    # Verify extracted paths stay strictly inside extractDir (Zip-Slip guard).
    $base = [System.IO.Path]::GetFullPath($extractDir).TrimEnd('\') + '\'
    $allFiles = Get-ChildItem -Path $extractDir -Recurse -File
    foreach ($f in $allFiles) {
        $full = [System.IO.Path]::GetFullPath($f.FullName)
        if (-not $full.StartsWith($base, [System.StringComparison]::OrdinalIgnoreCase)) {
            throw "Blocked path traversal entry: $full"
        }
    }

    if ($Kind -eq "libmpv") {
        $dll = $allFiles | Where-Object { $_.Name -ieq "libmpv-2.dll" } | Select-Object -First 1
        if (-not $dll) {
            throw "libmpv-2.dll not found inside archive"
        }
        $dst = Join-Path $TargetDir "libmpv-2.dll"
        if (Test-Path $dst) {
            $bak = "$dst.bak"
            Copy-Item $dst $bak -Force
            $backups += @{ Dst = $dst; Bak = $bak }
        }
        Copy-Item $dll.FullName $dst -Force
        Log "Updated libmpv-2.dll successfully"
    }
    else {
        # Locate app root (folder containing MpcWin11.exe)
        $newExe = $allFiles | Where-Object { $_.Name -ieq "MpcWin11.exe" } | Select-Object -First 1
        if (-not $newExe) {
            throw "MpcWin11.exe not found inside archive"
        }
        $srcRoot = $newExe.Directory.FullName.TrimEnd('\') + '\'
        $srcFiles = Get-ChildItem -Path $srcRoot -Recurse -File
        foreach ($sf in $srcFiles) {
            $rel = $sf.FullName.Substring($srcRoot.Length)
            $dst = Join-Path $TargetDir $rel
            $dstParent = Split-Path $dst -Parent
            New-Item -ItemType Directory -Force -Path $dstParent | Out-Null
            if (Test-Path $dst) {
                $bak = "$dst.upd.bak"
                Copy-Item $dst $bak -Force
                $backups += @{ Dst = $dst; Bak = $bak }
            }
            Copy-Item $sf.FullName $dst -Force
        }
        foreach ($b in $backups) {
            Remove-Item $b.Bak -Force -ErrorAction SilentlyContinue
        }
        Log "Updated app successfully ($($srcFiles.Count) files)"
    }

    Remove-Item $Archive -Force -ErrorAction SilentlyContinue
    Remove-Item $extractDir -Recurse -Force -ErrorAction SilentlyContinue

    if (Test-Path $RelaunchExe) {
        Start-Process -FilePath $RelaunchExe | Out-Null
        Log "Relaunched $RelaunchExe"
    }
}
catch {
    Log "ERROR: $_"
    foreach ($b in $backups) {
        if (Test-Path $b.Bak) {
            Copy-Item $b.Bak $b.Dst -Force -ErrorAction SilentlyContinue
            Remove-Item $b.Bak -Force -ErrorAction SilentlyContinue
        }
    }
    Remove-Item $extractDir -Recurse -Force -ErrorAction SilentlyContinue
    if (Test-Path $RelaunchExe) {
        Start-Process -FilePath $RelaunchExe | Out-Null
    }
    exit 1
}
