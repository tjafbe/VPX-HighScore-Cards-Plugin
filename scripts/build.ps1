param(
    [ValidateSet('Release', 'Debug')]
    [string]$Config = 'Release',
    [switch]$Clean,
    [switch]$SkipTests
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $repoRoot 'build'

# Resolve cmake.exe (either on PATH or default Kitware / VS Build Tools install path)
$cmakeExe = (Get-Command cmake -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Source)
if (-not $cmakeExe) {
    $candidates = @(
        'C:\Program Files\CMake\bin\cmake.exe',
        'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    )
    foreach ($c in $candidates) {
        if (Test-Path -LiteralPath $c) { $cmakeExe = $c; break }
    }
}
if (-not $cmakeExe) {
    throw 'CMake not found. Install Kitware.CMake or Visual Studio 2022 Build Tools first.'
}

$ctestExe = Join-Path (Split-Path -Parent $cmakeExe) 'ctest.exe'

# Verify Visual Studio 2022 installation via vswhere
$vswhere = 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhere)) {
    throw 'vswhere.exe not found. Install Visual Studio 2022 Build Tools (VCTools workload) first.'
}
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) {
    throw 'Visual Studio 2022 C++ x64 Build Tools (Microsoft.VisualStudio.Component.VC.Tools.x86.x64) not found.'
}

Write-Host "Using CMake: $cmakeExe"
Write-Host "Using VS:    $vsPath"

if ($Clean -and (Test-Path -LiteralPath $buildDir)) {
    Remove-Item -LiteralPath $buildDir -Recurse -Force
}

& $cmakeExe -S $repoRoot -B $buildDir -G "Visual Studio 17 2022" -A x64 "-DCMAKE_POLICY_VERSION_MINIMUM=3.5" "-DHSC_ENABLE_FREETYPE=ON"
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed ($LASTEXITCODE)" }

& $cmakeExe --build $buildDir --config $Config --parallel
if ($LASTEXITCODE -ne 0) { throw "CMake build failed ($LASTEXITCODE)" }

if (-not $SkipTests) {
    & $ctestExe --test-dir $buildDir -C $Config --output-on-failure
    if ($LASTEXITCODE -ne 0) { throw "Unit tests failed ($LASTEXITCODE)" }
}

Write-Host ""
Write-Host "Build succeeded ($Config):"
Get-Item -LiteralPath (Join-Path $buildDir "$Config\plugin-highscorecards64.dll") | Select-Object FullName, Length, LastWriteTime
Get-Item -LiteralPath (Join-Path $buildDir "$Config\highscorecards-cli.exe") | Select-Object FullName, Length, LastWriteTime
