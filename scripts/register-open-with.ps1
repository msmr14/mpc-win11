param(
    [string]$ExePath = "C:\Users\n300l\.gemini\antigravity\scratch\mpc-win11\build\x64\Release-prod\MpcWin11.exe"
)

if (-not (Test-Path $ExePath)) {
    throw "Executable not found: $ExePath"
}

$exeName = Split-Path -Leaf $ExePath
$appKey = "HKCU:\Software\Classes\Applications\$exeName"
$cmdKey = "$appKey\shell\open\command"
$typesKey = "$appKey\SupportedTypes"

New-Item -Path $cmdKey -Force | Out-Null
New-Item -Path $typesKey -Force | Out-Null

Set-ItemProperty -Path $appKey -Name "FriendlyAppName" -Value "MPC-HC Win11"
Set-ItemProperty -Path $cmdKey -Name "(Default)" -Value "`"$ExePath`" `"%1`""

$extensions = @(
    ".mp4", ".m4v", ".mov", ".mkv", ".avi", ".wmv", ".webm", ".flv", ".ts", ".m2ts",
    ".mp3", ".flac", ".wav", ".aac", ".m4a", ".ogg", ".opus", ".wma"
)

foreach ($ext in $extensions) {
    New-ItemProperty -Path $typesKey -Name $ext -Value "" -PropertyType String -Force | Out-Null
}

Write-Host "Registered $exeName for Open With under HKCU for $($extensions.Count) extensions."
