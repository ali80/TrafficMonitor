@echo off
REM Line 1: the time of the build in seconds since 1970 (UTC), so the program can show it in local time.
REM Line 2: the commit, if git is available.
powershell -NoProfile -ExecutionPolicy Bypass -Command "[DateTimeOffset]::UtcNow.ToUnixTimeSeconds()" > compile_time.txt
git rev-parse --short HEAD >> compile_time.txt 2>nul
exit /b 0
