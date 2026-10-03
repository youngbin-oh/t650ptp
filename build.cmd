@echo off
call D:\BuildEnv\SetupBuildEnv.cmd
cd /d %~dp0driver
msbuild T650Ptp.vcxproj /p:Configuration=Release;Platform=x64 /v:m
exit /b %ERRORLEVEL%
