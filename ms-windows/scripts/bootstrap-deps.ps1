param(
    [string]$VcpkgDir = (Join-Path $PSScriptRoot '..\.deps\vcpkg'),
    [string]$Commit = '8d16c216d5f23070cd9c384273e9d917e35d1835',
    [switch]$Force
)

$ErrorActionPreference = 'Stop'
$repo = 'https://github.com/microsoft/vcpkg.git'

$vcpkgDir = [System.IO.Path]::GetFullPath($VcpkgDir)
$vcpkgExe = Join-Path $vcpkgDir 'vcpkg.exe'
$toolchain = Join-Path $vcpkgDir 'scripts\buildsystems\vcpkg.cmake'

if ($Force -and (Test-Path $vcpkgDir)) {
    Remove-Item -Recurse -Force $vcpkgDir
}

if (-not (Test-Path (Join-Path $vcpkgDir '.git'))) {
    if (Test-Path $vcpkgDir) {
        Remove-Item -Recurse -Force $vcpkgDir
    }
    New-Item -ItemType Directory -Force -Path (Split-Path $vcpkgDir -Parent) | Out-Null
    git clone --filter=blob:none --no-checkout $repo $vcpkgDir
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

git -C $vcpkgDir fetch --depth 1 origin $Commit
if ($LASTEXITCODE -ne 0) {
    # Some servers reject fetching an arbitrary SHA directly; fall back to a
    # full fetch before checking out the pinned commit.
    git -C $vcpkgDir fetch origin
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
git -C $vcpkgDir checkout --detach $Commit
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if (-not (Test-Path $vcpkgExe)) {
    & (Join-Path $vcpkgDir 'bootstrap-vcpkg.bat') -disableMetrics
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}

if (-not (Test-Path $vcpkgExe)) { throw "vcpkg.exe not found at $vcpkgExe" }
if (-not (Test-Path $toolchain)) { throw "vcpkg CMake toolchain not found at $toolchain" }

Write-Host "vcpkg ready: $vcpkgExe"
Write-Host "toolchain  : $toolchain"
