@echo off
REM Replay ONE named command file headless (fast). Usage: run_replay.cmd <commands_YYYYMMDD_HHMMSS.replay> [logname]
REM
REM Why this file exists (2026-09-21): the editor command line carries spaces and quotes, and hand-built
REM arguments get mangled - that attempt started the editor with a broken project path, it never even
REM wrote a log, and the project was left in a "module needs rebuild" state for the next open. Run
REM recipes belong in a .cmd: only the one thing that changes is a parameter, everything else is fixed.
REM
REM Split of duties vs run_long_fast.cmd: that one always replays the FIXED baseline file (accept [1]),
REM this one replays ANY file (round-trip verification, reproducing a particular recording).
REM ASCII-ONLY on purpose (cmd.exe reads .cmd as ANSI/GBK - see run_long_fast.cmd for the full note).
setlocal
if "%~1"=="" (
    echo Usage: run_replay.cmd ^<commands_YYYYMMDD_HHMMSS.replay^> [logname]
    echo   e.g. run_replay.cmd commands_20260921_104328.replay roundtrip
    exit /b 2
)
set REPLAY=d:/UnrealProjects/DreamProject/Saved/Replay/%~1
set LOGNAME=%~2
if "%LOGNAME%"=="" set LOGNAME=roundtrip
"D:\Program Files\Epic Games\UE_5.7\Engine\Binaries\Win64\UnrealEditor-Cmd.exe" d:\UnrealProjects\DreamProject\DreamProject.uproject -game -nullrhi -unattended -nosplash -Map=/Game/Variant_Strategy/LVL_Strategy -abslog=d:/UnrealProjects/DreamProject/Saved/Replay/%LOGNAME%.log -ExecCmds="HexReplay.Play %REPLAY%"
endlocal
