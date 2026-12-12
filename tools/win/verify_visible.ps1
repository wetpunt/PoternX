$ErrorActionPreference = 'Stop'

$impl    = 'C:\Users\Admin\AppData\Local\Temp\opencode\poternx-tools'
$img     = 'C:\Users\Admin\AppData\Local\Temp\opencode\poternx.img'
$port    = 4592
$serial  = 'C:\Users\Admin\AppData\Local\Temp\opencode\visible_serial.log'
$httplog = 'C:\Users\Admin\AppData\Local\Temp\opencode\win_http_server.log'
$ppm     = Join-Path $impl 'visible_verify.ppm'
$done    = Join-Path $impl 'verify_visible.done'
$qemu    = 'C:\Program Files\qemu\qemu-system-x86_64.exe'

$server    = Join-Path $impl 'http_server.py'
$sendText  = Join-Path $impl 'send_text.py'
$monitor   = Join-Path $impl 'win_monitor_quiet.py'
$analyze   = Join-Path $impl 'analyze_ppm.py'
$ocr       = Join-Path $impl 'ocr_font.py'
$childIn   = Join-Path $impl 'child_stdin.txt'

function Stop-PortListener([int]$p) {
    $conn = Get-NetTCPConnection -LocalPort $p -State Listen -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if ($conn) {
        Stop-Process -Id $conn.OwningProcess -Force -ErrorAction SilentlyContinue
    }
}

function Stop-Visible {
    Get-CimInstance Win32_Process -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -eq 'qemu-system-x86_64.exe' } |
        ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
    Stop-PortListener 8123
}

function Wait-Text([string]$path, [string]$needle, [int]$seconds) {
    $deadline = (Get-Date).AddSeconds($seconds)
    while ((Get-Date) -lt $deadline) {
        if ((Test-Path $path) -and
            (Select-String -Path $path -SimpleMatch $needle -Quiet)) {
            return $true
        }
        Start-Sleep -Seconds 2
    }
    return $false
}

function Clear-Line {
    & python $sendText $port '' | Out-Null
}

function Send-Text([string]$text) {
    & python $sendText $port $text | Out-Null
}

function Dump-Screen {
    & python $monitor $port "screendump $ppm" | Out-Null
    Start-Sleep -Seconds 1
}

"VISIBLE_RUNNING" | Set-Content $done -Encoding ascii -NoNewline

trap {
    "VISIBLE_FAIL" | Set-Content $done -Encoding ascii -NoNewline
    Stop-Visible
    throw
}

# ---------------------------------------------------------------- relaunch
Stop-Visible
Start-Sleep -Seconds 1

Remove-Item $serial, $httplog, $ppm -ErrorAction SilentlyContinue
Remove-Item (Join-Path $impl 'visible_qemu_stderr.log') -ErrorAction SilentlyContinue
Remove-Item (Join-Path $impl 'visible_qemu_stdout.log') -ErrorAction SilentlyContinue
if (-not (Test-Path $childIn)) { New-Item -ItemType File -Path $childIn -Force | Out-Null }

Start-Process -FilePath python -ArgumentList @($server) -WindowStyle Hidden `
    -RedirectStandardInput $childIn `
    -RedirectStandardOutput (Join-Path $impl 'http_server_stdout.log') `
    -RedirectStandardError (Join-Path $impl 'http_server_stderr.log')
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
    -RedirectStandardInput $childIn `
    -RedirectStandardError (Join-Path $impl 'visible_qemu_stderr.log') `
    -RedirectStandardOutput (Join-Path $impl 'visible_qemu_stdout.log')

if (-not (Wait-Text $serial 'poternx>' 150)) {
    Write-Host '--- qemu stderr ---'
    Get-Content (Join-Path $impl 'visible_qemu_stderr.log') -Tail 20 -ErrorAction SilentlyContinue
    Write-Host '--- qemu process ---'
    Get-CimInstance Win32_Process |
        Where-Object { $_.Name -eq 'qemu-system-x86_64.exe' } |
        Select-Object ProcessId, CommandLine | Format-List
    Write-Error 'visible: shell prompt did not appear'
}

# ---------------------------------------------------------------- ring-3 HTTP
$httpOk = $false
$httpLogOk = $false
for ($attempt = 1; $attempt -le 4 -and -not $httpOk; $attempt++) {
    Clear-Line
    Send-Text 'runelf http'
    Start-Sleep -Seconds 3

    $tail = Get-Content $serial -Tail 30 -ErrorAction SilentlyContinue | Out-String
    if ($tail -notmatch 'poternx>\s*runelf http') {
        continue
    }

    $httpOk = Wait-Text $serial 'user http: HTTP/' 120
}

if ($httpOk) {
    $httpLogOk = Select-String -Path $httplog -SimpleMatch 'GET / HTTP/1.0' -Quiet
}

# ---------------------------------------------------------------- teal GUI
$guiOk = $false
$teal = 0
$accent = -1
$ocrOk = $false
for ($attempt = 1; $attempt -le 4 -and -not $guiOk; $attempt++) {
    Clear-Line
    Send-Text 'gui'
    Start-Sleep -Seconds 3
    Dump-Screen

    $analysis = & python $analyze $ppm | Out-String
    if ($analysis -match 'teal\s+(\d+)\s+accent\s+(\d+)') {
        $teal = [int]$Matches[1]
        $accent = [int]$Matches[2]
    }

    $ocrOut = & python $ocr $ppm 'opencode' | Out-String
    $ocrOk = $ocrOut -match 'score='

    if ($teal -gt 0 -and $accent -eq 0 -and $ocrOk) {
        $guiOk = $true
    }
}

# ---------------------------------------------------------------- summary
[pscustomobject]@{
    QemuPid      = $p.Id
    Monitor      = $port
    HttpServer   = [bool](Get-NetTCPConnection -LocalPort 8123 -State Listen -ErrorAction SilentlyContinue)
    Ring3Http    = $httpOk
    HttpLog      = $httpLogOk
    TealGui      = $guiOk
    TealPixels   = $teal
    AccentPixels = $accent
    OpencodeOcr  = $ocrOk
} | Format-List

if (-not ($httpOk -and $httpLogOk -and $guiOk)) {
    Write-Error 'visible verification failed'
}

"VISIBLE_PASS" | Set-Content $done -Encoding ascii -NoNewline
Stop-Visible
Start-Sleep -Seconds 1
exit 0
