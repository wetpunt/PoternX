@echo off
schtasks /create /tn "PoternXVisibleVerify" /tr "C:\Users\Admin\AppData\Local\Temp\opencode\poternx-tools\run_verify_visible_task.cmd" /sc once /st 00:00 /ru Admin /it /f
