@echo off
rem PS2 NT setup disk: puts the files that UPDATE.BAT saved (NAME.bak) back.
setlocal
set H=%~dp0
set S=%SystemRoot%\system32
set V=%S%\drivers
set FC=%TEMP%\ps2upd.fc
set CHANGED=0
set ERR=0
set DANGER=0
@LIST@
echo.
if "%DANGER%"=="1" goto danger
if "%ERR%"=="1" echo Some files were NOT changed (see the lines above).
if "%CHANGED%"=="0" goto nothing
echo The old files are back. Now restart Windows NT.
goto end
:nothing
echo No file was changed.
goto end
:danger
echo DANGER: a file is missing (see above). DO NOT restart Windows NT now.
echo Type the copy command that is shown above.
goto end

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
if not exist "%D%\%B%.bak" goto :eof
if exist "%D%\%N%" attrib -r -h -s "%D%\%N%"
call :same "%D%\%B%.bak" "%D%\%N%"
if "%SAME%"=="1" goto :eof
copy "%D%\%B%.bak" "%D%\%B%.new" > nul
call :same "%D%\%B%.bak" "%D%\%B%.new"
if not "%SAME%"=="1" goto one_failnew
if exist "%D%\%B%.old" del "%D%\%B%.old"
if exist "%D%\%B%.old" goto one_restart
if exist "%D%\%N%" ren "%D%\%N%" %B%.old
if exist "%D%\%N%" goto one_failnew
ren "%D%\%B%.new" %N%
if not exist "%D%\%N%" goto one_back
echo   %N%: old version back.
set CHANGED=1
if "%B%"=="ps2vid" regedit /s "%H%RESTORE.REG"
goto :eof
:one_restart
del "%D%\%B%.new"
echo   %N%: the file of an earlier update is still in use. Restart Windows NT, then start this again.
set ERR=1
goto :eof
:one_back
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
