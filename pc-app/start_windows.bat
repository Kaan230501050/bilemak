@echo off
setlocal
cd /d "%~dp0"
if exist ".venv\Scripts\python.exe" (
  set "PY=.venv\Scripts\python.exe"
) else if exist "..\.venv\Scripts\python.exe" (
  set "PY=..\.venv\Scripts\python.exe"
) else (
  echo No existing virtual environment found. Creating .venv...
  py -3 -m venv .venv
  if errorlevel 1 python -m venv .venv
  set "PY=.venv\Scripts\python.exe"
)
%PY% -m pip install -r requirements.txt
if errorlevel 1 (
  pause
  exit /b 1
)
%PY% check_environment.py
if errorlevel 1 (
  pause
  exit /b 1
)
%PY% main.py
if errorlevel 1 pause
