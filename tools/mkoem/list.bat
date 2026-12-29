rem system partition of Windows NT (HAL)
set P=
if exist C:\os\winnt40\hal.dll set P=C:
if "%P%"=="" if exist D:\os\winnt40\hal.dll set P=D:
set D=%V%
call :one ps2disk sys PS2DISK.SYS
call :one ps2vid sys PS2VID.SYS
call :one ps2kbd sys PS2KBD.SYS
call :one ps2net sys NET\PS2NET\PS2NET.SYS
call :one ps2snd sys SOUND\PS2SND\PS2SND.SYS
set D=%S%
call :one ps2mix dll SOUND\PS2SND\PS2MIX.DLL
set D=%P%\os\winnt40
if not "%P%"=="" call :one hal dll HALPS2.DLL
if not "%P%"=="" if exist %D%\hal.dll attrib +r +h +s %D%\hal.dll
