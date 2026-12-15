param(
    [string]$ExePath = ""
)

if ([string]::IsNullOrWhiteSpace($ExePath)) {
    $candidates = @(
        (Join-Path $PSScriptRoot '..\MpcWin11.exe'),
        (Join-Path $PSScriptRoot '..\build\x64\Release\MpcWin11.exe')
    )
    $ExePath = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
}

if ([string]::IsNullOrWhiteSpace($ExePath) -or -not (Test-Path $ExePath)) {
    throw "MpcWin11.exe not found. Pass -ExePath <path-to-MpcWin11.exe>."
}

$ExePath = [System.IO.Path]::GetFullPath($ExePath)
$exeName = Split-Path -Leaf $ExePath
$progId = "MpcWin11.Media"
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
Set-ItemProperty -Path "$appKey\shell\open\command" -Name "(Default)" -Value $openCmd

$extensions = @(
    ".mp4", ".m4v", ".mov", ".mkv", ".avi", ".wmv", ".webm", ".flv", ".ts", ".m2ts",
    ".mp3", ".flac", ".wav", ".aac", ".m4a", ".ogg", ".opus", ".wma"
)

# 3. Register both SupportedTypes AND OpenWithProgids for every extension
foreach ($ext in $extensions) {
    New-ItemProperty -Path "$appKey\SupportedTypes" -Name $ext -Value "" -PropertyType String -Force | Out-Null

    $owpKey = "HKCU:\Software\Classes\$ext\OpenWithProgids"
    New-Item -Path $owpKey -Force | Out-Null
    New-ItemProperty -Path $owpKey -Name $progId -Value "" -PropertyType String -Force | Out-Null
}

# 4. Notify Windows 11 Shell/Explorer to refresh Open With cache immediately
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class ShellNotify {
    [DllImport("shell32.dll")]
    public static extern void SHChangeNotify(int wEventId, uint uFlags, IntPtr dwItem1, IntPtr dwItem2);
}
"@ -ErrorAction SilentlyContinue
[ShellNotify]::SHChangeNotify(0x08000000, 0x0000, [IntPtr]::Zero, [IntPtr]::Zero)

Write-Host "Registered $progId and $exeName for Open With for $($extensions.Count) extensions."
