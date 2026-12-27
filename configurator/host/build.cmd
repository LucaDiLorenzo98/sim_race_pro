@echo off
rem Builds host\build\SimRacePro2.exe with Visual Studio 2022. Run "npm run build" first.
setlocal
cd /d "%~dp0"
set VSWHERE="%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq tokens=*" %%i in (`%VSWHERE% -latest -products * -find VC\Auxiliary\Build\vcvars64.bat`) do call "%%i" >nul
if not exist build mkdir build
rc /nologo /fo build\host.res host.rc || exit /b 1
cl /nologo /std:c++20 /EHsc /O2 /MT /utf-8 /W3 /DUNICODE /Fobuild\ /Febuild\SimRacePro2.exe main.cpp server.cpp telemetry.cpp usb.cpp build\host.res ^
  /link /SUBSYSTEM:WINDOWS ws2_32.lib bcrypt.lib crypt32.lib hid.lib setupapi.lib winmm.lib ole32.lib shell32.lib user32.lib advapi32.lib
