param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Release',
    [string]$CTest = 'ctest'
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$build = Join-Path $root 'ms-windows\build'

if (-not (Test-Path (Join-Path $build 'CTestTestfile.cmake'))) {
    throw "No configured build found at $build. Run ms-windows\scripts\build.ps1 first."
}

& $CTest --test-dir $build -C $Configuration --output-on-failure
exit $LASTEXITCODE
