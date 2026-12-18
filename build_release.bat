@echo off
setlocal
set "MSBUILD=%ProgramFiles%\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe"
if not exist "%MSBUILD%" set "MSBUILD=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe"
if not exist "%MSBUILD%" (
  echo MSBuild not found. Install Visual Studio 2022 (Desktop development with C++) or Build Tools.
  exit /b 1
)
"%MSBUILD%" "%~dp0framework.sln" /p:Configuration=Release /p:Platform=x64 /m
exit /b %ERRORLEVEL%
