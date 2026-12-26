param(
    [string]$ExePath = "",
    [switch]$Unregister,
    [switch]$IncludePlaylists,
    [switch]$IncludeSubtitles
)

$progId = "MpcWin11.Media"
$videoExts = @(".mp4", ".m4v", ".mov", ".mkv", ".avi", ".wmv", ".webm", ".flv", ".ts", ".m2ts")
$audioExts = @(".mp3", ".flac", ".wav", ".aac", ".m4a", ".ogg", ".opus", ".wma")
$playlistExts = @(".m3u", ".m3u8", ".pls", ".mpcpl")
$subExts = @(".srt", ".ass", ".ssa", ".vtt", ".sub")
$allExts = $videoExts + $audioExts + $playlistExts + $subExts

function Notify-ShellChanged {
    Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class ShellNotify {
    [DllImport("shell32.dll")]
    public static extern void SHChangeNotify(int wEventId, uint uFlags, IntPtr dwItem1, IntPtr dwItem2);
}
"@ -ErrorAction SilentlyContinue
    [ShellNotify]::SHChangeNotify(0x08000000, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero)
}

if ($Unregister) {
    $exeName = if (-not [string]::IsNullOrWhiteSpace($ExePath)) { Split-Path -Leaf $ExePath } else { "MpcWin11.exe" }
    foreach ($ext in $allExts) {
        $owpKey = "HKCU:\Software\Classes\$ext\OpenWithProgids"
        if (Test-Path $owpKey) {
            Remove-ItemProperty -Path $owpKey -Name $progId -ErrorAction SilentlyContinue
        }
    }
    Remove-Item -Path "HKCU:\Software\Classes\$progId" -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item -Path "HKCU:\Software\Classes\Applications\$exeName" -Recurse -Force -ErrorAction SilentlyContinue
    Notify-ShellChanged
    Write-Host "Unregistered $progId and $exeName from HKCU Open With."
    exit 0
}

if ([string]::IsNullOrWhiteSpace($ExePath)) {
    $candidates = @(
        (Join-Path $PSScriptRoot '..\MpcWin11.exe'),
        (Join-Path $PSScriptRoot '..\build\x64\Release-v26\MpcWin11.exe'),
        (Join-Path $PSScriptRoot '..\build\x64\Release\MpcWin11.exe')
    )
    $ExePath = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
}

if ([string]::IsNullOrWhiteSpace($ExePath) -or -not (Test-Path $ExePath)) {
    throw "MpcWin11.exe not found. Pass -ExePath <path-to-MpcWin11.exe>."
}

$ExePath = [System.IO.Path]::GetFullPath($ExePath)
$exeName = Split-Path -Leaf $ExePath
$openCmd = "`"$ExePath`" `"%1`""

# 1. Register ProgID under HKCU\Software\Classes
$progKey = "HKCU:\Software\Classes\$progId"
New-Item -Path "$progKey\shell\open\command" -Force | Out-Null
New-Item -Path "$progKey\DefaultIcon" -Force | Out-Null
Set-ItemProperty -Path $progKey -Name "(Default)" -Value "MPC-HC Win11 Media File"
Set-ItemProperty -Path $progKey -Name "FriendlyTypeName" -Value "MPC-HC Win11 Media File"
Set-ItemProperty -Path "$progKey\DefaultIcon" -Name "(Default)" -Value "`"$ExePath`",0"
Set-ItemProperty -Path "$progKey\shell\open\command" -Name "(Default)" -Value $openCmd

# 2. Register Applications entry
$appKey = "HKCU:\Software\Classes\Applications\$exeName"
New-Item -Path "$appKey\shell\open\command" -Force | Out-Null
New-Item -Path "$appKey\SupportedTypes" -Force | Out-Null
Set-ItemProperty -Path $appKey -Name "FriendlyAppName" -Value "MPC-HC Win11"
Set-ItemProperty -Path "$appKey\DefaultIcon" -Name "(Default)" -Value "`"$ExePath`",0" -ErrorAction SilentlyContinue
Set-ItemProperty -Path "$appKey\shell\open\command" -Name "(Default)" -Value $openCmd

$extensions = $videoExts + $audioExts
if ($IncludePlaylists) { $extensions += $playlistExts }
if ($IncludeSubtitles) { $extensions += $subExts }

# 3. Register both SupportedTypes AND OpenWithProgids for every selected extension
foreach ($ext in $extensions) {
    New-ItemProperty -Path "$appKey\SupportedTypes" -Name $ext -Value "" -PropertyType String -Force | Out-Null

    $owpKey = "HKCU:\Software\Classes\$ext\OpenWithProgids"
    New-Item -Path $owpKey -Force | Out-Null
    New-ItemProperty -Path $owpKey -Name $progId -Value "" -PropertyType String -Force | Out-Null
}

Notify-ShellChanged
Write-Host "Registered $progId and $exeName for Open With ($($extensions.Count) extensions)."
