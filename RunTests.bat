@echo off
rem RunTests.bat - 命令行跑全部自动化测试（崩了只崩本进程，不伤编辑器）
rem 结果看最后打印的 Result= 行；完整日志在 Saved\Logs\DreamProject.log
rem 用法：双击运行（需先在 VS 里编译好 Development_Editor）

set EDITOR="D:\Program Files\Epic Games\UE_5.7\Engine\Binaries\Win64\UnrealEditor-Cmd.exe"
set PROJECT="D:\UnrealProjects\DreamProject\DreamProject.uproject"

%EDITOR% %PROJECT% ^
  -ExecCmds="Automation RunTests DreamProject" ^
  -unattended -nopause -nosplash -nullrhi ^
  -TestExit="Automation Test Queue Empty"

echo.
echo ===== 测试结束，结果摘要（完整日志：Saved\Logs\DreamProject.log）=====
findstr /C:"Result=" /C:"Test Completed" "%~dp0Saved\Logs\DreamProject.log"
echo ================================================================
pause
