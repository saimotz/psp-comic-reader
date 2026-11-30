@echo off
setlocal EnableExtensions
title PSP Comic & Book Reader v3.0 - Conversor

py -3 -c "import pymupdf, PIL, numpy, tkinter" >nul 2>&1
if %errorlevel%==0 (
    where pyw >nul 2>&1
    if %errorlevel%==0 (
        start "" pyw -3 "%~dp0converter_gui.py" %*
        exit /b 0
    )
    py -3 "%~dp0converter_gui.py" %*
    exit /b %errorlevel%
)

python -c "import pymupdf, PIL, numpy, tkinter" >nul 2>&1
if %errorlevel%==0 (
    where pythonw >nul 2>&1
    if %errorlevel%==0 (
        start "" pythonw "%~dp0converter_gui.py" %*
        exit /b 0
    )
    python "%~dp0converter_gui.py" %*
    exit /b %errorlevel%
)

where wsl >nul 2>&1
if %errorlevel%==0 (
    wsl -d Ubuntu python3 -c "import pymupdf, PIL, numpy, tkinter" >nul 2>&1
    if %errorlevel%==0 (
        for /f "delims=" %%I in ('wsl -d Ubuntu wslpath -u "%~dp0converter_gui.py"') do set "WSL_GUI=%%I"
        wsl -d Ubuntu python3 "%WSL_GUI%" %*
        if %errorlevel%==0 exit /b 0
    )
    wsl -d Ubuntu python3 -c "import pymupdf, PIL, numpy" >nul 2>&1
    if %errorlevel%==0 (
        echo [Info] GUI Tkinter nao disponivel; abrindo modo console via WSL...
        for /f "delims=" %%I in ('wsl -d Ubuntu wslpath -u "%~dp0auto_convert.py"') do set "WSL_CLI=%%I"
        wsl -d Ubuntu python3 "%WSL_CLI%" %*
        echo.
        pause
        exit /b %errorlevel%
    )
)

echo [!] Python nativo do Windows ou dependencias (PyMuPDF/Pillow/numpy) nao encontrados.
echo Execute setup_windows.bat uma vez para configurar o ambiente Windows em 1 clique.
echo.
pause
exit /b 1
