param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Debug',
    [string]$Generator = 'Visual Studio 17 2022',
    [string]$CMake = 'cmake',
    [switch]$NoConfigure
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$build = Join-Path $root 'ms-windows\build'
$vcpkg = Join-Path $root 'ms-windows\.deps\vcpkg'
$vcpkgExe = Join-Path $vcpkg 'vcpkg.exe'
$toolchain = Join-Path $vcpkg 'scripts\buildsystems\vcpkg.cmake'

if (-not (Test-Path $vcpkgExe) -or -not (Test-Path $toolchain)) {
    throw "vcpkg is not bootstrapped. Run ms-windows\scripts\bootstrap-deps.ps1 first."
}

if (-not $NoConfigure) {
    & $CMake -S $root -B $build -G $Generator -A x64 `
        "-DCMAKE_TOOLCHAIN_FILE=$toolchain" `
        "-DVCPKG_TARGET_TRIPLET=x64-windows-static-md" `
        "-DVCPKG_MANIFEST_DIR=$root\ms-windows" `
        "-DVCPKG_INSTALLED_DIR=$root\ms-windows\vcpkg_installed"
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

& $CMake --build $build --config $Configuration --parallel
exit $LASTEXITCODE
