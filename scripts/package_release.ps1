param(
    [ValidateSet('Release', 'Debug')]
    [string]$Config = 'Release',
    [switch]$SkipBuild
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$cfgPath  = Join-Path $repoRoot 'plugin\plugin.cfg'
if (-not (Test-Path -LiteralPath $cfgPath)) {
    throw "plugin.cfg not found at $cfgPath"
}

$cfgText = Get-Content -LiteralPath $cfgPath -Raw
if ($cfgText -notmatch 'version\s*=\s*"([^"]+)"') {
    throw "Unable to parse version from $cfgPath"
}
$version = $Matches[1]
Write-Host "Packaging VPX HighScore Cards v$version ($Config, win64)..."

# 1. Build Release x64 & run CTest
if (-not $SkipBuild) {
    & (Join-Path $PSScriptRoot 'build.ps1') -Config $Config
    if ($LASTEXITCODE -ne 0) { throw "Build or tests failed ($LASTEXITCODE)" }
}

$buildOut = Join-Path $repoRoot "build\$Config"
$dllPath  = Join-Path $buildOut 'plugin-highscorecards64.dll'
$cliPath  = Join-Path $buildOut 'highscorecards-cli.exe'
foreach ($bin in @($dllPath, $cliPath)) {
    if (-not (Test-Path -LiteralPath $bin)) {
        throw "Expected binary not found: $bin"
    }
}

# 2. Verify plugin-highscorecards64.dll imports KERNEL32.dll only via MSVC dumpbin.exe
$vswhere = 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhere)) {
    throw "vswhere.exe not found; cannot locate dumpbin.exe to verify DLL dependencies."
}
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$dumpbin = Get-ChildItem -LiteralPath (Join-Path $vsPath 'VC\Tools\MSVC') -Recurse -Filter 'dumpbin.exe' -ErrorAction SilentlyContinue |
    Where-Object { $_.FullName -match 'Hostx64\\x64\\dumpbin\.exe$' } |
    Select-Object -First 1 -ExpandProperty FullName
if (-not $dumpbin) {
    throw "dumpbin.exe not found under $vsPath"
}

Write-Host "Verifying PE imports via $dumpbin..."
$dumpOut = & $dumpbin /NOLOGO /DEPENDENTS $dllPath
if ($LASTEXITCODE -ne 0) { throw "dumpbin failed ($LASTEXITCODE)" }

$importedDlls = @()
$inSection = $false
foreach ($line in $dumpOut) {
    if ($line -match 'Image has the following dependencies:') { $inSection = $true; continue }
    if ($inSection -and $line -match '^\s*Summary\s*$') { break }
    if ($inSection -and $line -match '^\s+([A-Za-z0-9._-]+\.dll)\s*$') {
        $importedDlls += $Matches[1]
    }
}
Write-Host "  plugin-highscorecards64.dll imports: $($importedDlls -join ', ')"
if ($importedDlls.Count -ne 1 -or $importedDlls[0].ToUpperInvariant() -ne 'KERNEL32.DLL') {
    throw "Unexpected DLL dependencies on plugin-highscorecards64.dll: $($importedDlls -join ', '). Expected KERNEL32.dll only."
}

# 3. Stage clean community distribution layout
$distDir    = Join-Path $repoRoot 'dist'
$stageRoot  = Join-Path $distDir "stage_v$version"
$zipName    = "HighScoreCards-v$version-win64.zip"
$zipPath    = Join-Path $distDir $zipName

if (Test-Path -LiteralPath $stageRoot) { Remove-Item -LiteralPath $stageRoot -Recurse -Force }
if (Test-Path -LiteralPath $zipPath)   { Remove-Item -LiteralPath $zipPath -Force }
New-Item -ItemType Directory -Force -Path $stageRoot | Out-Null

# 3a. plugins\HighScoreCards\
$pluginStage = Join-Path $stageRoot 'plugins\HighScoreCards'
New-Item -ItemType Directory -Force -Path $pluginStage | Out-Null
Copy-Item -LiteralPath $cfgPath -Destination (Join-Path $pluginStage 'plugin.cfg') -Force
Copy-Item -LiteralPath $dllPath -Destination (Join-Path $pluginStage 'plugin-highscorecards64.dll') -Force
Copy-Item -LiteralPath (Join-Path $repoRoot 'assets\rom_aliases.json') -Destination (Join-Path $pluginStage 'rom_aliases.json') -Force

$cmStage = Join-Path $pluginStage 'custom_maps'
New-Item -ItemType Directory -Force -Path $cmStage | Out-Null
Get-ChildItem -LiteralPath (Join-Path $repoRoot 'assets\custom_maps') -File | ForEach-Object {
    Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $cmStage $_.Name) -Force
}

$fontsStage = Join-Path $pluginStage 'fonts'
New-Item -ItemType Directory -Force -Path $fontsStage | Out-Null
Get-ChildItem -LiteralPath (Join-Path $repoRoot 'assets\fonts') -File | ForEach-Object {
    Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $fontsStage $_.Name) -Force
}

# 3b. themes\base-highscores\
$themeStage = Join-Path $stageRoot 'themes\base-highscores'
New-Item -ItemType Directory -Force -Path $themeStage | Out-Null
Get-ChildItem -LiteralPath (Join-Path $repoRoot 'assets\themes\base-highscores') -File | ForEach-Object {
    Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $themeStage $_.Name) -Force
}

# 3c. cli\highscorecards-cli.exe
$cliStage = Join-Path $stageRoot 'cli'
New-Item -ItemType Directory -Force -Path $cliStage | Out-Null
Copy-Item -LiteralPath $cliPath -Destination (Join-Path $cliStage 'highscorecards-cli.exe') -Force

# 3d. Top-level documentation & license files
foreach ($doc in @('README.md', 'INSTALL.md', 'LICENSE', 'THIRD_PARTY_LICENSES.md')) {
    $srcDoc = Join-Path $repoRoot $doc
    if (-not (Test-Path -LiteralPath $srcDoc)) {
        throw "Required release doc missing: $srcDoc"
    }
    Copy-Item -LiteralPath $srcDoc -Destination (Join-Path $stageRoot $doc) -Force
}

# 4. Automated privacy guard across staged text files
Write-Host "Running privacy guard on staged text files..."
$textExts = @('.md', '.txt', '.cfg', '.json', '.yaml', '.yml', '')
$piiPattern = '(?i)(C:\\Users\\|local_fixtures)'
$piiHits = @()
Get-ChildItem -LiteralPath $stageRoot -Recurse -File | ForEach-Object {
    if ($textExts -contains $_.Extension.ToLowerInvariant()) {
        $matchesFound = Select-String -LiteralPath $_.FullName -Pattern $piiPattern -AllMatches
        if ($matchesFound) {
            $piiHits += $matchesFound
        }
    }
}
if ($piiHits.Count -gt 0) {
    $piiHits | ForEach-Object { Write-Error "Privacy guard hit in $($_.Path):$($_.LineNumber): $($_.Line)" }
    throw "Release packaging aborted due to privacy guard violations."
}

# 5. Create versioned zip archive
Compress-Archive -Path (Join-Path $stageRoot '*') -DestinationPath $zipPath -CompressionLevel Optimal
Remove-Item -LiteralPath $stageRoot -Recurse -Force

# 6. Report archive manifest & SHA-256
Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [System.IO.Compression.ZipFile]::OpenRead($zipPath)
try {
    Write-Host ""
    Write-Host "Archive created: $zipPath"
    Write-Host ("Total size:      {0:N2} MB ({1} entries)" -f ((Get-Item -LiteralPath $zipPath).Length / 1MB), $archive.Entries.Count)
    $sha = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash
    Write-Host "SHA-256:         $sha"
    Write-Host ""
    Write-Host "Manifest:"
    foreach ($e in ($archive.Entries | Sort-Object FullName)) {
        Write-Host ("  {0,-62} {1,10:N0} bytes" -f $e.FullName, $e.Length)
    }
} finally {
    $archive.Dispose()
}
