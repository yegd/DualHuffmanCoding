@echo off
rem 作者：叶国栋
rem 单位：开源软件与实时系统教育部工程研究中心
rem SPDX-License-Identifier: MIT

setlocal
cd /d "%~dp0.." || exit /b 1
if not defined BUILD_DIR set "BUILD_DIR=build"
if not defined CONFIG set "CONFIG=Release"
if not defined CMAKE_GENERATOR if not exist "%BUILD_DIR%\CMakeCache.txt" (
    where ninja >nul 2>nul && set "CMAKE_GENERATOR=Ninja"
)
cmake -S . -B "%BUILD_DIR%" -DCMAKE_BUILD_TYPE=%CONFIG% %* || exit /b 1
cmake --build "%BUILD_DIR%" --config %CONFIG% --parallel || exit /b 1
endlocal
