@echo off
call "F:\BuildEnv\SetupBuildEnv.cmd" amd64
@echo off
cd /d "%~dp0"
set "INCLUDE=%WindowsSdkDir%Include\10.0.26100.0\ucrt;%WindowsSdkDir%Include\10.0.26100.0\shared;%WindowsSdkDir%Include\10.0.26100.0\um;%INCLUDE%"
set "LIB=%WindowsSdkDir%Lib\10.0.26100.0\ucrt\x64;%WindowsSdkDir%Lib\10.0.26100.0\um\x64;%LIB%"
if not exist test-output mkdir test-output
cl /nologo /W4 /WX /TC /Od /Zi tests\ptp_core_test.c driver\ptp_core.c /Fo:test-output\ /Fe:test-output\ptp_core_test.exe
if errorlevel 1 exit /b 1
test-output\ptp_core_test.exe
if errorlevel 1 exit /b 1
cl /nologo /W4 /WX /TC tests\replay_capture.c driver\ptp_core.c /Fo:test-output\ /Fe:test-output\replay_capture.exe
if errorlevel 1 exit /b 1
if exist test-output\captured-packets.txt (
    test-output\replay_capture.exe test-output\captured-packets.txt
    if errorlevel 1 exit /b 1
) else (
    echo Replay skipped: local captured-packets.txt is not present.
)
msbuild driver\T650Ptp.vcxproj /p:Configuration=Release;Platform=x64 /m /v:m /nologo
exit /b %errorlevel%
