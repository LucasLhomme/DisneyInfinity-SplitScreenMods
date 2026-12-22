param(
    [string]$GamePath = "D:\SteamLibrary\steamapps\common\Disney Infinity 3.0 Gold Edition",
    [switch]$Build
)

$ErrorActionPreference = "Stop"

$nativeDir = Join-Path $PSScriptRoot "native"
$buildDir = Join-Path $nativeDir "build"
$asi = Join-Path $buildDir "Release\splitscreen.asi"

if ($Build) {
    cmake -S $nativeDir -B $buildDir -G "Visual Studio 17 2022" -A Win32
    if ($LASTEXITCODE -ne 0) { throw "CMake configure failed ($LASTEXITCODE)" }
    cmake --build $buildDir --config Release
    if ($LASTEXITCODE -ne 0) { throw "Build failed ($LASTEXITCODE)" }
}

if (-not (Test-Path $asi)) {
    throw "Build the plugin first (or run with -Build): $asi is missing"
}

$dest = Join-Path $GamePath "mods\splitscreen"
if (Test-Path $dest) { Remove-Item -Recurse -Force $dest }
New-Item -ItemType Directory -Force $dest | Out-Null
Copy-Item -Recurse (Join-Path $PSScriptRoot "mod\*") $dest
Copy-Item $asi $dest
Write-Host "[OK] Deployed to $dest"
