@echo off
setlocal
set BIN="D:\Program Files\Windows Kits\10\bin\10.0.28000.0\x64"
set SRC=%~dp0driver\x64\Release\T650Ptp
set DIST=%~dp0dist
if not exist %DIST% mkdir %DIST%
copy /y %SRC%\T650Ptp.dll %DIST%\
copy /y %SRC%\t650ptp.inf %DIST%\
copy /y %SRC%\t650ptp.cat %DIST%\

rem sign with our own test cert (thumbprint from mkcert.ps1)
set CERT=BCF0C3EE52D2A77E114EA5BF70147F41CC6C635D
%BIN%\signtool.exe sign /fd sha256 /sha1 %CERT% %DIST%\T650Ptp.dll
if errorlevel 1 goto fail
%BIN%\signtool.exe sign /fd sha256 /sha1 %CERT% %DIST%\t650ptp.cat
if errorlevel 1 goto fail
echo === signed with T650PtpTest ===
dir %DIST%
exit /b 0
:fail
echo signing failed
exit /b 1
