@echo off
rem Needs: Visual Studio 2022 (Desktop development with C++), CMake and Git
cd /d "%~dp0"
cmake -B build || goto :end
cmake --build build --config Release || goto :end
echo.
echo Done. Your plugin is in build\Scalpel_artefacts\Release\VST3
:end
pause
