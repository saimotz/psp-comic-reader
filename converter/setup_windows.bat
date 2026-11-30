@echo off
setlocal EnableExtensions
title PSP Comic Reader - Configuracao Windows

echo ============================================================
echo   PSP Comic Reader v2 - Instalador de Dependencias (Windows)
echo ============================================================
echo.

set "PY_CMD="

py -3 --version >nul 2>&1
if %errorlevel%==0 (
    set "PY_CMD=py -3"
    goto :found_python
)

python --version >nul 2>&1
if %errorlevel%==0 (
    set "PY_CMD=python"
    goto :found_python
)

echo [!] Python nativo do Windows nao foi encontrado.
where winget >nul 2>&1
if %errorlevel%==0 (
    echo Tentando instalar Python 3.12 via winget...
    winget install -e --id Python.Python.3.12 --accept-package-agreements --accept-source-agreements
    echo.
    py -3 --version >nul 2>&1
    if %errorlevel%==0 (
        set "PY_CMD=py -3"
        goto :found_python
    )
)

echo.
echo [ERRO] Instale o Python 3 (marque "Add Python to PATH") em:
echo        https://www.python.org/downloads/windows/
echo Depois execute este setup_windows.bat novamente.
pause
exit /b 1

:found_python
echo Python encontrado:
%PY_CMD% --version
echo.
echo Instalando PyMuPDF, Pillow e numpy...
%PY_CMD% -m pip install --upgrade pip
%PY_CMD% -m pip install -r "%~dp0requirements.txt"

if %errorlevel% neq 0 (
    echo.
    echo [ERRO] Falha ao instalar dependencias. Verifique sua conexao e tente novamente.
    pause
    exit /b 1
)

echo.
echo ============================================================
echo   Tudo pronto!
echo   Agora arraste PDFs ou pastas direto para o windows_drop.bat
echo   (voce pode criar um atalho dele na Area de Trabalho).
echo ============================================================
pause
exit /b 0
