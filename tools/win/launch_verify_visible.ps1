$impl = 'C:\Users\Admin\AppData\Local\Temp\opencode\poternx-tools'
$target = Join-Path $impl 'run_verify_visible_task.cmd'
$shell = New-Object -ComObject Shell.Application
$shell.ShellExecute('cmd.exe', "/c `"`"$target`"`"", $impl, 'open', 0)
