@echo off
set IMPL=C:\Users\Admin\AppData\Local\Temp\opencode\poternx-tools
start "" /B powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%IMPL%\verify_visible.ps1" > "%IMPL%\verify_visible_wrapper.log" 2>&1
