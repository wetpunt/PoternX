$port = 4592
$helper = 'C:\Users\Admin\AppData\Local\Temp\opencode\poternx-tools\win_monitor_quiet.py'
$server = 'C:\Users\Admin\AppData\Local\Temp\opencode\poternx-tools\win_http_server_log.py'
$qemu = 'C:\Program Files\qemu\qemu-system-x86_64.exe'
$img = 'C:\Users\Admin\AppData\Local\Temp\opencode\poternx.img'

Get-CimInstance Win32_Process |
    Where-Object { $_.Name -eq 'qemu-system-x86_64.exe' } |
    ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
Start-Sleep -Seconds 1

$conn = Get-NetTCPConnection -LocalPort 8123 -State Listen -ErrorAction SilentlyContinue | Select-Object -First 1
if ($conn) { Stop-Process -Id $conn.OwningProcess -Force -ErrorAction SilentlyContinue }
Start-Sleep -Seconds 1

Remove-Item 'C:\Users\Admin\AppData\Local\Temp\opencode\visible_serial.log' -ErrorAction SilentlyContinue
Remove-Item 'C:\Users\Admin\AppData\Local\Temp\opencode\win_http_server.log' -ErrorAction SilentlyContinue
Remove-Item 'C:\Users\Admin\AppData\Local\Temp\opencode\visible_qemu_stderr.log' -ErrorAction SilentlyContinue
Remove-Item 'C:\Users\Admin\AppData\Local\Temp\opencode\visible_qemu_stdout.log' -ErrorAction SilentlyContinue

Start-Process -FilePath python -ArgumentList @($server) -WindowStyle Hidden
Start-Sleep -Seconds 1

$args = @(
    '-machine', 'pc', '-m', '256M',
    '-device', 'virtio-vga,xres=1600,yres=900',
    '-no-reboot', '-no-shutdown',
    '-netdev', 'user,id=n0,guestfwd=tcp:10.0.2.100:80-tcp:127.0.0.1:8123',
    '-device', 'virtio-net-pci,netdev=n0',
    '-display', 'gtk',
    '-serial', 'file:C:/Users/Admin/AppData/Local/Temp/opencode/visible_serial.log',
    '-drive', "file=$img,format=raw,if=ide",
    '-boot', 'c',
    '-monitor', "tcp:127.0.0.1:$port,server=on,wait=off"
)
$p = Start-Process -FilePath $qemu -ArgumentList $args -PassThru `
    -RedirectStandardError 'C:\Users\Admin\AppData\Local\Temp\opencode\visible_qemu_stderr.log' `
    -RedirectStandardOutput 'C:\Users\Admin\AppData\Local\Temp\opencode\visible_qemu_stdout.log'
Start-Sleep -Seconds 8
[pscustomobject]@{
    Pid = $p.Id
    Monitor = (Get-NetTCPConnection -LocalPort $port -State Listen -ErrorAction SilentlyContinue |
        Select-Object -First 1 -ExpandProperty OwningProcess)
    HttpServer = [bool](Get-NetTCPConnection -LocalPort 8123 -State Listen -ErrorAction SilentlyContinue)
} | Format-List
