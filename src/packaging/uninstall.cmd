@echo off
setlocal
chcp 65001 >nul
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0uninstall.ps1" %*
if errorlevel 1 (
  echo.
  echo 卸载未完成，请查看上面的错误信息。
  pause
  exit /b 1
)
endlocal
