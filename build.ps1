# Compila MyFolderSize con Visual Studio 2022 (x64).
#   .\build.ps1            -> Release (build\Release\MyFolderSize.exe y mfs.exe)
#   .\build.ps1 -Debug     -> Debug
param([switch]$Debug)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$cfg = if ($Debug) { 'Debug' } else { 'Release' }
if (-not (Test-Path "$root\build\CMakeCache.txt")) {
    cmake -S $root -B "$root\build" -G "Visual Studio 17 2022" -A x64
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
cmake --build "$root\build" --config $cfg --parallel -- /nologo /v:minimal
exit $LASTEXITCODE
