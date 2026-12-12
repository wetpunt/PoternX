$ErrorActionPreference = 'Stop'

$impl   = 'C:\Users\Admin\AppData\Local\Temp\opencode\poternx-tools'
$img    = 'C:\Users\Admin\AppData\Local\Temp\opencode\poternx.img'
$port   = 4592
$serial = 'C:\Users\Admin\AppData\Local\Temp\opencode\visible_serial.log'
$ppm    = Join-Path $impl 'gui_apps_verify.ppm'
$qemu   = 'C:\Program Files\qemu\qemu-system-x86_64.exe'

$server   = Join-Path $impl 'http_server.py'
$sendText = Join-Path $impl 'send_text.py'
$monitor  = Join-Path $impl 'win_monitor_quiet.py'
$analyze  = Join-Path $impl 'analyze_ppm.py'
$ocr      = Join-Path $impl 'ocr_font.py'

function Stop-PortListener([int]$p) {
    $conn = Get-NetTCPConnection -LocalPort $p -State Listen -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if ($conn) { Stop-Process -Id $conn.OwningProcess -Force -ErrorAction SilentlyContinue }
}

function Wait-Text([string]$path, [string]$needle, [int]$seconds) {
    $deadline = (Get-Date).AddSeconds($seconds)
    while ((Get-Date) -lt $deadline) {
        if ((Test-Path $path) -and (Select-String -Path $path -SimpleMatch $needle -Quiet)) {
            return $true
        }
        Start-Sleep -Seconds 2
    }
    return $false
}

function Clear-Line { & python $sendText $port | Out-Null }
function Send-Text([string]$text) { & python $sendText $port $text | Out-Null }
function Mon([string[]]$cmds) {
    & python $monitor $port @cmds | Out-Null
    Start-Sleep -Milliseconds 700
}
function Dump {
    & python $monitor $port "screendump $ppm" | Out-Null
    Start-Sleep -Seconds 1
}
function Ocr-Ratio([string]$target) {
    $out = & python $ocr $ppm $target | Out-String
    $m = [regex]::Match($out, 'score=(\d+)/(\d+)')
    if ($m.Success -and [int]$m.Groups[2].Value -gt 0) {
        return [double]$m.Groups[1].Value / [double]$m.Groups[2].Value
    }
    return 0.0
}

# ---------------------------------------------------------------- relaunch
Get-CimInstance Win32_Process |
    Where-Object { $_.Name -eq 'qemu-system-x86_64.exe' } |
    ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
Stop-PortListener 8123
Start-Sleep -Seconds 1

Remove-Item $serial, $ppm -ErrorAction SilentlyContinue
Remove-Item (Join-Path $impl 'gui_apps_http.log') -ErrorAction SilentlyContinue

Start-Process -FilePath python -ArgumentList @($server) -WindowStyle Hidden `
    -RedirectStandardOutput (Join-Path $impl 'gui_apps_http_stdout.log') `
    -RedirectStandardError (Join-Path $impl 'gui_apps_http_stderr.log')
Start-Sleep -Seconds 1

$args = @(
    '-machine', 'pc', '-m', '256M',
    '-device', 'virtio-vga,xres=1600,yres=900',
    '-no-reboot', '-no-shutdown',
    '-netdev', 'user,id=n0,guestfwd=tcp:10.0.2.100:80-tcp:127.0.0.1:8123',
    '-device', 'virtio-net-pci,netdev=n0',
    '-display', 'gtk',
    '-serial', "file:$($serial -replace '\\','/')",
    '-drive', "file=$img,format=raw,if=ide",
    '-boot', 'c',
    '-monitor', "tcp:127.0.0.1:$port,server=on,wait=off"
)
$p = Start-Process -FilePath $qemu -ArgumentList $args -PassThru `
    -RedirectStandardError (Join-Path $impl 'gui_apps_qemu_stderr.log') `
    -RedirectStandardOutput (Join-Path $impl 'gui_apps_qemu_stdout.log')

if (-not (Wait-Text $serial 'poternx>' 120)) {
    Write-Error 'gui apps: shell prompt did not appear'
    exit 1
}

# ---------------------------------------------------------------- desktop
Clear-Line
Send-Text 'gui'
Start-Sleep -Seconds 3
Dump
$analysis = & python $analyze $ppm | Out-String
$teal = 0
$accent = -1
if ($analysis -match 'teal\s+(\d+)\s+accent\s+(\d+)') {
    $teal = [int]$Matches[1]
    $accent = [int]$Matches[2]
}
$desktopOcr = (Ocr-Ratio 'PoternX') -ge 0.8

# ---------------------------------------------------------------- terminal
Mon @('mouse_button 2', 'mouse_button 0')
Start-Sleep -Seconds 1
Send-Text 'terminal'
Start-Sleep -Seconds 2
Dump
$terminalOpen = (Ocr-Ratio 'poternx:~$') -ge 0.7

Send-Text 'help'
foreach ($i in 1..4) { Send-Text "echo scrollback-$i" }
Start-Sleep -Seconds 1
Mon @('sendkey pgup', 'sendkey pgup')
Start-Sleep -Seconds 1
Dump
$terminalScroll = (Ocr-Ratio 'scroll -') -ge 0.5

# ---------------------------------------------------------------- files editor
Mon @('mouse_button 2', 'mouse_button 0')
Start-Sleep -Seconds 1
Send-Text 'files'
Start-Sleep -Seconds 2
Dump
$filesOpen = (Ocr-Ratio 'notes.txt') -ge 0.6

Mon @('sendkey down', 'sendkey e')
Start-Sleep -Seconds 1
Send-Text ' gui-edit-ok'
Mon @('sendkey ctrl-s')
Start-Sleep -Seconds 2
Dump
$filesSaved = (Ocr-Ratio 'Saved to disk') -ge 0.6

# ---------------------------------------------------------------- summary
[pscustomobject]@{
    QemuPid        = $p.Id
    Monitor        = $port
    Desktop        = ($teal -gt 0 -and $accent -eq 0 -and $desktopOcr)
    TealPixels     = $teal
    AccentPixels   = $accent
    TerminalOpen   = $terminalOpen
    TerminalScroll = $terminalScroll
    FilesOpen      = $filesOpen
    FilesSaved     = $filesSaved
} | Format-List

if (-not ($desktopOcr -and $terminalOpen -and $terminalScroll -and $filesOpen -and $filesSaved)) {
    Write-Error 'gui apps verification failed'
    exit 1
}
exit 0
