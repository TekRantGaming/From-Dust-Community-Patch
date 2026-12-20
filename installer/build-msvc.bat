@echo off
rem Builds the Windows setup with Visual Studio's compiler: 64-bit, with the Visual C++ runtime as DLLs (/MD)
rem and the debug information in a separate PDB, which is not shipped.
rem build-installer.sh runs this after it has written build\payload.rc. Argument: the exe to write.
rem Why not MinGW like the patch: antivirus engines that score files with machine learning flagged every
rem 32-bit static MinGW build of the setup (Trapmine, Microsoft "Wacatac.B!ml"), whatever its code did,
rem and passed this build (0 of 69 on VirusTotal, December 2026).
setlocal
set "OUT=%~f1"
if "%OUT%"=="" echo usage: build-msvc.bat ^<setup.exe^>& exit /b 1
set "WHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%WHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS echo Visual Studio with the C++ tools was not found.& exit /b 1
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x64 >nul 2>nul
cd /d "%~dp0.."
if not exist build\setup64 mkdir build\setup64
rc /nologo /I installer /I build /fo build\setup64\installer.res installer\installer.rc || exit /b 1
cl /nologo /std:c++17 /O2 /MD /Zi /W3 /EHsc /DUNICODE /D_UNICODE /D_CRT_SECURE_NO_WARNINGS installer\installer.cpp build\setup64\installer.res ^
   /Fobuild\setup64\ /Fdbuild\setup64\vc.pdb /Fe"%OUT%" ^
   /link /DEBUG /PDB:build\setup64\setup.pdb /ILK:build\setup64\setup.ilk /SUBSYSTEM:WINDOWS user32.lib gdi32.lib shell32.lib ole32.lib advapi32.lib version.lib winhttp.lib || exit /b 1
