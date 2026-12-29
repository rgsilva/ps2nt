@echo off
rem PS2 NT setup disk: puts the drivers and the HAL of this disk into the installed Windows NT.
rem Only files that are installed and different are replaced. Each new file is copied under another
rem name and compared first; then two renames put it in place. The first update keeps the old file
rem as NAME.bak (RESTORE.BAT puts it back).
setlocal
set H=%~dp0
set S=%SystemRoot%\system32
set V=%S%\drivers
set FC=%TEMP%\ps2upd.fc
set CHANGED=0
set ERR=0
set DANGER=0
if not exist "%H%PS2DISK.SYS" goto nofiles
if not exist "%V%\ps2disk.sys" goto noinst
@LIST@
echo.
if "%DANGER%"=="1" goto danger
if "%ERR%"=="1" echo Some files were NOT changed (see the lines above).
if "%CHANGED%"=="0" goto nothing
echo Done. Now restart Windows NT: Start, Shut Down, Restart the computer, Yes.
echo To go back to the old files: RESTORE.BAT on this disk, then restart.
goto end
:nothing
echo No file was changed.
goto end
:danger
echo DANGER: a file is missing (see above). DO NOT restart Windows NT now.
echo Type the copy command that is shown above.
goto end
:nofiles
echo The driver files are not next to UPDATE.BAT. Start it from the setup disk: A:\UPDATE.BAT
goto end
:noinst
echo %V%\ps2disk.sys is not there: this is not a ps2nt installation. Nothing done.
goto end

rem :same A B -> SAME=1 when the two files are equal (fc of NT 4.0 always gives errorlevel 0)
:same
set SAME=0
fc /b %1 %2 > "%FC%"
find "FC: no differences encountered" "%FC%" > nul
if not errorlevel 1 set SAME=1
goto :eof

rem :one BASE EXT SOURCE, folder in D
:one
set N=%1.%2
set B=%1
if not exist "%D%\%N%" goto :eof
if not exist "%H%%3" goto :eof
attrib -r -h -s "%D%\%N%"
call :same "%H%%3" "%D%\%N%"
if "%SAME%"=="1" goto one_done
if exist "%D%\%B%.bak" goto one_copy
copy "%D%\%N%" "%D%\%B%.bak" > nul
call :same "%D%\%N%" "%D%\%B%.bak"
if not "%SAME%"=="1" goto one_failbak
:one_copy
copy "%H%%3" "%D%\%B%.new" > nul
call :same "%H%%3" "%D%\%B%.new"
if not "%SAME%"=="1" goto one_failnew
if exist "%D%\%B%.old" del "%D%\%B%.old"
if exist "%D%\%B%.old" goto one_restart
ren "%D%\%N%" %B%.old
if exist "%D%\%N%" goto one_failnew
ren "%D%\%B%.new" %N%
call :same "%H%%3" "%D%\%N%"
if not "%SAME%"=="1" goto one_back
echo   %N%: new version installed.
set CHANGED=1
goto :eof
:one_done
echo   %N%: already this version.
goto :eof
:one_failbak
if exist "%D%\%B%.bak" del "%D%\%B%.bak"
echo   %N%: cannot write a good backup %D%\%B%.bak: left unchanged.
set ERR=1
goto :eof
:one_restart
del "%D%\%B%.new"
echo   %N%: the file of an earlier update is still in use. Restart Windows NT, then start this again.
set ERR=1
goto :eof
:one_back
if exist "%D%\%N%" del "%D%\%N%"
ren "%D%\%B%.old" %N%
:one_failnew
if exist "%D%\%B%.new" del "%D%\%B%.new"
set ERR=1
if not exist "%D%\%N%" goto one_danger
echo   %N%: the copy FAILED: left unchanged.
goto :eof
:one_danger
set DANGER=1
echo   %N% IS MISSING. Type:  copy "%D%\%B%.bak" "%D%\%N%"
goto :eof

:end
if exist "%FC%" del "%FC%"
endlocal
