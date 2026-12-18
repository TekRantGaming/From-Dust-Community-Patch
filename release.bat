@echo off
rem Packs build\dinput8.dll, the settings, the button artwork, the texture model and the licenses into dist\FromDust.CommunityPatch.zip
setlocal
cd /d "%~dp0"
if not exist build\dinput8.dll echo Run build.bat first.& exit /b 1
if exist dist rmdir /s /q dist
mkdir dist\pack
copy /y build\dinput8.dll dist\pack >nul
copy /y FromDust.CommunityPatch.ini dist\pack >nul
copy /y prompts\*.dds dist\pack >nul
copy /y data\FromDust.CommunityPatch.esrgan.bin dist\pack >nul
copy /y THIRD-PARTY-NOTICES.txt dist\pack\FromDust.CommunityPatch.third-party.txt >nul
copy /y LICENSE dist\pack\FromDust.CommunityPatch.license.txt >nul
powershell -NoProfile -Command "Compress-Archive -Path dist\pack\* -DestinationPath dist\FromDust.CommunityPatch.zip -Force; (Get-FileHash dist\FromDust.CommunityPatch.zip).Hash"
rmdir /s /q dist\pack
