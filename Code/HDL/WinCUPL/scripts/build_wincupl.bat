@echo off
setlocal
if "%~1"=="" (
  echo usage: %~nx0 source.pld [output-dir]
  exit /b 2
)
if "%PYTHON%"=="" set "PYTHON=python"
if "%~2"=="" (
  "%PYTHON%" "%~dp0..\validation\build.py" --source "%~f1"
) else (
  "%PYTHON%" "%~dp0..\validation\build.py" --source "%~f1" --output "%~f2"
)
exit /b %ERRORLEVEL%
