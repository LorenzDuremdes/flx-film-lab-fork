@echo off
rem Draws the lens contact sheets on this PC's GPU: builds the app
rem (build.cmd), installs it into dist\FLX Film Lab without the installer,
rem and runs tools\compare\lens_profiles.py on it, every lens in the menu or
rem only those named:
rem
rem     windows\tools\pc\lens-sheets.cmd
rem     windows\tools\pc\lens-sheets.cmd 1932-zeiss-sonnar-50 1956-nikkor-n-50
rem
rem The sheets go into windows\build\lens-sheets. GitHub's release workflow
rem draws only the lenses a pull request adds or changes (hours on its
rem software GPU); this is the whole set. A heavy job: close FLX Film Lab and
rem run no export beside it. docs/lens-checks.md.
setlocal
set "ROOT=%~dp0..\.."
set "REPO=%~dp0..\..\.."
if not defined QT_DIR set "QT_DIR=C:\Qt\6.12.0\msvc2022_64"
where python >nul 2>&1 || (echo error: no Python on the PATH & exit /b 1)
call "%~dp0build.cmd" || exit /b 1
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -products * -latest -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cmake --install "%ROOT%\build\win" --prefix "%ROOT%\dist\FLX Film Lab" > "%ROOT%\build\win-install.log" 2>&1 || (type "%ROOT%\build\win-install.log" & exit /b 1)
python -m pip install --quiet numpy tifffile imagecodecs pillow || exit /b 1
set "PATH=%QT_DIR%\bin;%PATH%"
set "LENSES="
if not "%~1"=="" set "LENSES=--lenses %*"
echo Drawing contact sheets into %ROOT%\build\lens-sheets
python "%REPO%\windows\tools\compare\lens_profiles.py" "%ROOT%\dist\FLX Film Lab\FLXFilmLab.exe" --out "%ROOT%\build\lens-sheets" %LENSES% || exit /b 1
echo Contact sheets: %ROOT%\build\lens-sheets
