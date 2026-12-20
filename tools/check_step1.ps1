# EasyPit, Step 1 test helper (read only: changes nothing).
# Prints: whether the game runs (and which ReShade/VR modules it has loaded),
# ReShade.log (add-on/error/warn lines + last 15 lines), the full EasyPit.log, and both files' timestamps.
# Run:  powershell -NoProfile -ExecutionPolicy Bypass -File tools\check_step1.ps1

param(
    [string]$GameDir = 'C:\Program Files (x86)\Steam\steamapps\common\Automobilista 2'
)

$reshadeLog = Join-Path $GameDir 'ReShade.log'
$modLog     = Join-Path $GameDir 'EasyPit.log'
$addon      = Join-Path $GameDir 'EasyPit.addon64'

function Write-Section([string]$title) { ''; "===== $title =====" }

Write-Section 'Game process'
$procs = Get-Process -Name AMS2, AMS2AVX -ErrorAction SilentlyContinue
if (-not $procs) {
    'AMS2 is not running.'
} else {
    foreach ($p in $procs) {
        "$($p.ProcessName).exe  PID $($p.Id)  started $($p.StartTime)  window '$($p.MainWindowTitle)'"
        $all = @()
        try { $all = @($p.Modules | Where-Object { $_ }) } catch { }
        if ($all.Count -eq 0) {
            '  cannot list its modules (access denied: the game probably runs elevated). Use the ReShade.log timestamp instead:'
            '  ReShade rewrites ReShade.log at every start, so an old timestamp means ReShade did not load.'
        } else {
            $mods = $all | Where-Object { $_.ModuleName -match 'reshade|pitmod|addon|openvr|openxr|dxgi|d3d11' }
            $mods | ForEach-Object { "  module: $($_.FileName)" }
            if (-not ($mods | Where-Object { $_.ModuleName -match 'reshade' })) { '  ReShade is NOT loaded in this process.' }
        }
        if ($p.StartTime -and (Test-Path -LiteralPath $reshadeLog) -and ((Get-Item -LiteralPath $reshadeLog).LastWriteTime -lt $p.StartTime)) {
            '  ReShade.log is older than this game start: ReShade has not loaded in this run.'
        }
    }
}
$vr = Get-Process -Name vrserver, vrmonitor, OVRServer_x64, VirtualDesktop.Streamer -ErrorAction SilentlyContinue
'VR runtime processes: ' + $(if ($vr) { ($vr | ForEach-Object { $_.ProcessName }) -join ', ' } else { 'none' })

Write-Section 'Files'
foreach ($f in @($addon, $reshadeLog, $modLog)) {
    if (Test-Path -LiteralPath $f) {
        $i = Get-Item -LiteralPath $f
        '{0,-22} {1,10:N0} bytes  last written {2:yyyy-MM-dd HH:mm:ss}' -f $i.Name, $i.Length, $i.LastWriteTime
    } else {
        '{0,-22} missing' -f (Split-Path $f -Leaf)
    }
}

Write-Section 'ReShade.log: add-on / error / warn lines'
if (Test-Path -LiteralPath $reshadeLog) {
    # Share-friendly read: ReShade keeps the file open while the game runs.
    $fs = [System.IO.File]::Open($reshadeLog, 'Open', 'Read', 'ReadWrite')
    try { $lines = (New-Object System.IO.StreamReader($fs)).ReadToEnd() -split "`r?`n" } finally { $fs.Dispose() }
    $lines | Where-Object { $_ -match 'add-on|addon|EasyPit|\| ERROR|\| WARN' -and $_ -notmatch 'Successfully compiled|Ignoring LoadLibrary' } | Select-Object -First 40
    Write-Section 'ReShade.log: last 15 lines'
    $lines | Where-Object { $_ -ne '' } | Select-Object -Last 15
} else {
    'ReShade.log missing'
}

Write-Section 'EasyPit.log'
if (Test-Path -LiteralPath $modLog) {
    $fs = [System.IO.File]::Open($modLog, 'Open', 'Read', 'ReadWrite')
    try { (New-Object System.IO.StreamReader($fs)).ReadToEnd() } finally { $fs.Dispose() }
} else {
    'EasyPit.log missing (the add-on has not been loaded yet)'
}
