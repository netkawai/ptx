param(
    [Parameter(Mandatory = $true)]
    [string]$ToolchainRoot,
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Debug',
    [string]$BuildDir = 'ms-windows\build-portable',
    [string]$CMake = 'cmake',
    [string]$Ninja = 'ninja',
    [switch]$NoConfigure
)

# Builds ptx with a portable MSVC + Windows SDK toolchain (for machines where
# the Visual Studio Build Tools installer cannot elevate). The normal
# build.ps1 / windows-x64 preset use the Visual Studio generator instead.

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$toolchain = [System.IO.Path]::GetFullPath($ToolchainRoot)
$build = if ([System.IO.Path]::IsPathRooted($BuildDir)) {
    [System.IO.Path]::GetFullPath($BuildDir)
} else {
    [System.IO.Path]::GetFullPath((Join-Path $root $BuildDir))
}

$vcpkg = Join-Path $root 'ms-windows\.deps\vcpkg'
$vcpkgExe = Join-Path $vcpkg 'vcpkg.exe'
$vcpkgToolchain = Join-Path $vcpkg 'scripts\buildsystems\vcpkg.cmake'
$vcpkgInstalled = Join-Path $root 'ms-windows\vcpkg_installed'
if (-not (Test-Path $vcpkgExe) -or -not (Test-Path $vcpkgToolchain)) {
    throw "vcpkg is not bootstrapped. Run ms-windows\scripts\bootstrap-deps.ps1 first."
}

$cmakeExe = (Get-Command $CMake -ErrorAction Stop).Source
$ninjaExe = (Get-Command $Ninja -ErrorAction Stop).Source
$cmakeDir = Split-Path $cmakeExe -Parent
$ninjaDir = Split-Path $ninjaExe -Parent

$envBat = Join-Path $toolchain 'devcmd.bat'
$envArgs = ''
if (-not (Test-Path $envBat)) {
    $envBat = Join-Path $toolchain 'VC\Auxiliary\Build\vcvarsall.bat'
    $envArgs = ' amd64'
}
if (-not (Test-Path $envBat)) {
    throw "No devcmd.bat or vcvarsall.bat found under $toolchain"
}

New-Item -ItemType Directory -Force -Path $build | Out-Null
$runBat = Join-Path $build 'run-build.cmd'
$common7 = Join-Path $toolchain 'Common7\Tools'
$lines = @(
    '@echo off',
    "call `"$envBat`"$envArgs",
    'if errorlevel 1 exit /b %errorlevel%',
    "set `"VS170COMNTOOLS=$common7`"",
    "set `"VCPKG_VISUAL_STUDIO_PATH=$toolchain`"",
    'set "VCPKG_PLATFORM_TOOLSET=v143"',
    "set `"PATH=$cmakeDir;$ninjaDir;%PATH%`"",
    "if exist `"$vcpkgInstalled\x64-windows-static-md\include\SDL3`" goto deps_ok",
    "`"$vcpkgExe`" install --triplet x64-windows-static-md `"--x-manifest-root=$root\ms-windows`" `"--x-install-root=$vcpkgInstalled`"",
    'if errorlevel 1 exit /b %errorlevel%',
    ':deps_ok'
)
if (-not $NoConfigure) {
    $lines += "`"$cmakeExe`" -S `"$root`" -B `"$build`" -G Ninja -DCMAKE_BUILD_TYPE=$Configuration `"-DCMAKE_TOOLCHAIN_FILE=$vcpkgToolchain`" -DVCPKG_TARGET_TRIPLET=x64-windows-static-md `"-DVCPKG_MANIFEST_DIR=$root\ms-windows`" `"-DVCPKG_INSTALLED_DIR=$root\ms-windows\vcpkg_installed`" -DVCPKG_MANIFEST_INSTALL=OFF"
    $lines += 'if errorlevel 1 exit /b %errorlevel%'
}
$lines += "`"$cmakeExe`" --build `"$build`" --parallel"
Set-Content -Path $runBat -Value $lines -Encoding ASCII

& cmd.exe /c "`"$runBat`""
exit $LASTEXITCODE
