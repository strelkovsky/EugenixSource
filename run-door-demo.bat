@echo off
setlocal EnableExtensions DisableDelayedExpansion

for %%D in (build cmake-build-debug cmake-build-release build\Debug build\Release) do (
    if exist "%~dp0%%D\Eugenix.exe" (
        set "build_dir=%~dp0%%D"
        goto :launch
    )
)

>&2 echo Eugenix.exe was not found. Build the Eugenix target in CLion first.
exit /b 1

:launch
pushd "%build_dir%" || exit /b 1
".\Eugenix.exe" --level "assets:/Levels/door_demo.json"
set "result=%errorlevel%"
popd
exit /b %result%
