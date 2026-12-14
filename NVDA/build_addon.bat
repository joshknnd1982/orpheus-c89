@echo off
rem Build the Orpheus NVDA add-on: the engine DLL for 32-bit and 64-bit
rem NVDA, then the .nvda-addon package.
rem
rem Needs both MinGW-w64 toolchains. Defaults are the MSYS2 locations;
rem override them before running, for example:
rem   set MINGW32=C:\winlibs32\mingw32\bin
rem   set MINGW64=C:\winlibs64\mingw64\bin
rem The language files and sound effects are copied from an Orpheus
rem installation (default C:\Orpheus, the original's install folder):
rem   set ORPHEUS_DIR=D:\Programs\Orpheus
setlocal
cd /d "%~dp0"
if not defined MINGW32 set MINGW32=C:\msys64\mingw32\bin
if not defined MINGW64 set MINGW64=C:\msys64\mingw64\bin
if not defined ORPHEUS_DIR set ORPHEUS_DIR=C:\Orpheus
set ADDON=addon
set LIB=%ADDON%\synthDrivers\orpheus\lib
set SRC=..\src\orpheus.c ..\src\orp_stdio.c ..\src\orp_engine.c ..\src\orp_util.c ..\src\orp_lang.c ..\src\orp_params.c ..\src\orp_text.c ..\src\orp_out.c ..\src\orp_synth.c ..\src\orp_filt.c ..\src\orp_sfx.c ..\src\orp_fp.c ..\src\orp_trans.c
set FLAGS=-std=c89 -O2 -Wall -DORP_BUILD_DLL -I..\include -shared -static -static-libgcc -s

if not exist "%MINGW32%\gcc.exe" (echo 32-bit gcc not found in %MINGW32% - set MINGW32. & goto :fail)
if not exist "%MINGW64%\gcc.exe" (echo 64-bit gcc not found in %MINGW64% - set MINGW64. & goto :fail)
if not exist "%ORPHEUS_DIR%\LANGUAGE\*.tts" (echo No language files in %ORPHEUS_DIR%\LANGUAGE - set ORPHEUS_DIR. & goto :fail)
if not exist "%ORPHEUS_DIR%\SFX" (echo No SFX folder in %ORPHEUS_DIR% - set ORPHEUS_DIR. & goto :fail)

if exist "%LIB%" rmdir /s /q "%LIB%"
mkdir "%LIB%" || goto :fail

echo Building 32-bit engine...
set "OLDPATH=%PATH%"
set "PATH=%MINGW32%;%OLDPATH%"
"%MINGW32%\gcc.exe" %FLAGS% -o "%LIB%\orpheus32.dll" %SRC% || goto :fail

echo Building 64-bit engine...
set "PATH=%MINGW64%;%OLDPATH%"
"%MINGW64%\gcc.exe" %FLAGS% -o "%LIB%\orpheus64.dll" %SRC% || goto :fail
set "PATH=%OLDPATH%"

echo Copying language files and sound effects from %ORPHEUS_DIR%...
mkdir "%LIB%\LANGUAGE" || goto :fail
copy /y "%ORPHEUS_DIR%\LANGUAGE\*.tts" "%LIB%\LANGUAGE\" >nul || goto :fail
xcopy /e /i /q /y "%ORPHEUS_DIR%\SFX" "%LIB%\SFX" >nul || goto :fail

echo Packaging...
for /f "tokens=2 delims== " %%v in ('findstr /b "version" "%ADDON%\manifest.ini"') do set VERSION=%%v
set OUT=orpheus-%VERSION%.nvda-addon
if exist "%OUT%" del "%OUT%"
if exist pkg.zip del pkg.zip
where tar >nul 2>nul || (echo tar.exe not found [Windows 10 1803 or later has it]. & goto :fail)
rem bsdtar writes a standard zip with forward-slash paths
tar -a -c -f pkg.zip -C "%ADDON%" manifest.ini synthDrivers doc || goto :fail
ren pkg.zip "%OUT%" || goto :fail
echo Built %OUT%
exit /b 0

:fail
echo Build failed.
exit /b 1
