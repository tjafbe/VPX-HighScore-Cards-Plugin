param(
    [ValidateSet('Release', 'Debug')]
    [string]$Config = 'Release',
    [string]$ThemeDir = '',
    [string]$BackupRoot = '',
    [switch]$SkipTheme,
    [switch]$NoBackup
)

$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$buildOut = Join-Path $repoRoot "build\$Config"
$dllSrc = Join-Path $buildOut 'plugin-highscorecards64.dll'
$cfgSrc = Join-Path $repoRoot 'plugin\plugin.cfg'
$fontsSrc = Join-Path $repoRoot 'assets\fonts'
$aliasesSrc = Join-Path $repoRoot 'assets\rom_aliases.json'
$customMapsSrc = Join-Path $repoRoot 'assets\custom_maps'
$themeSrc = Join-Path $repoRoot 'assets\themes\base-highscores'

if (-not (Test-Path -LiteralPath $dllSrc)) {
    throw "Built plugin DLL not found at $dllSrc. Run scripts\build.ps1 first."
}

$vpxPrefDir = Join-Path $env:APPDATA 'VPinballX\10.9'
$pluginDst = Join-Path $vpxPrefDir 'plugins\HighScoreCards'
$timestamp = Get-Date -Format 'yyyyMMdd_HHmmss'
if (-not $BackupRoot) {
    $BackupRoot = Join-Path $vpxPrefDir "backups\HighScoreCards_deploy_$timestamp"
}

if (-not $SkipTheme -and -not $ThemeDir) {
    $vpxIni = Join-Path $vpxPrefDir 'VPinballX.ini'
    if (Test-Path -LiteralPath $vpxIni) {
        $inFrontend = $false
        foreach ($line in Get-Content -LiteralPath $vpxIni) {
            $trimmed = $line.Trim()
            if ($trimmed -match '^\[(.+)\]$') {
                $inFrontend = ($Matches[1] -ieq 'Frontend')
            } elseif ($inFrontend -and $trimmed -match '^ThemeFolders\s*=\s*(.+)$') {
                $firstFolder = ($Matches[1] -split ';')[0].Trim()
                if ($firstFolder) {
                    $ThemeDir = Join-Path $firstFolder 'base-highscores'
                    break
                }
            }
        }
    }
}

function Backup-IfExists {
    param([string]$PathToBackup, [string]$RelativeDest)
    if ($NoBackup) { return }
    if (Test-Path -LiteralPath $PathToBackup) {
        $dst = Join-Path $BackupRoot $RelativeDest
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $dst) | Out-Null
        if (Test-Path -LiteralPath $PathToBackup -PathType Container) {
            Copy-Item -LiteralPath $PathToBackup -Destination $dst -Recurse -Force
        } else {
            Copy-Item -LiteralPath $PathToBackup -Destination $dst -Force
        }
        Write-Host "Backed up $PathToBackup -> $dst"
    }
}

# 1. Deploy upgrade-safe user plugin & runtime assets into AppData
Backup-IfExists -PathToBackup (Join-Path $pluginDst 'plugin-highscorecards64.dll') -RelativeDest 'AppData\plugins\HighScoreCards\plugin-highscorecards64.dll'
Backup-IfExists -PathToBackup (Join-Path $pluginDst 'plugin.cfg') -RelativeDest 'AppData\plugins\HighScoreCards\plugin.cfg'
Backup-IfExists -PathToBackup (Join-Path $pluginDst 'rom_aliases.json') -RelativeDest 'AppData\plugins\HighScoreCards\rom_aliases.json'
Backup-IfExists -PathToBackup (Join-Path $pluginDst 'custom_maps') -RelativeDest 'AppData\plugins\HighScoreCards\custom_maps'
Backup-IfExists -PathToBackup (Join-Path $pluginDst 'fonts') -RelativeDest 'AppData\plugins\HighScoreCards\fonts'

New-Item -ItemType Directory -Force -Path $pluginDst | Out-Null
Copy-Item -LiteralPath $dllSrc -Destination (Join-Path $pluginDst 'plugin-highscorecards64.dll') -Force
Copy-Item -LiteralPath $cfgSrc -Destination (Join-Path $pluginDst 'plugin.cfg') -Force

if (Test-Path -LiteralPath $aliasesSrc) {
    Copy-Item -LiteralPath $aliasesSrc -Destination (Join-Path $pluginDst 'rom_aliases.json') -Force
}
if (Test-Path -LiteralPath $fontsSrc) {
    $fontsDst = Join-Path $pluginDst 'fonts'
    New-Item -ItemType Directory -Force -Path $fontsDst | Out-Null
    Get-ChildItem -LiteralPath $fontsSrc -File | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $fontsDst $_.Name) -Force
    }
}
if (Test-Path -LiteralPath $customMapsSrc) {
    $cmDst = Join-Path $pluginDst 'custom_maps'
    New-Item -ItemType Directory -Force -Path $cmDst | Out-Null
    Get-ChildItem -LiteralPath $customMapsSrc -Filter '*.json' -File | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $cmDst $_.Name) -Force
    }
}

Write-Host "Deployed plugin + assets to $pluginDst"

# 2. Deploy upgrade-safe custom frontend theme into the resolved Frontend.ThemeFolders directory
if (-not $SkipTheme) {
    if (-not $ThemeDir) {
        Write-Warning "Could not auto-detect Frontend.ThemeFolders from VPinballX.ini. Pass -ThemeDir <path> to deploy the base-highscores theme."
    } else {
        Backup-IfExists -PathToBackup $ThemeDir -RelativeDest 'themes\base-highscores'
        New-Item -ItemType Directory -Force -Path $ThemeDir | Out-Null
        Get-ChildItem -LiteralPath $themeSrc -File | ForEach-Object {
            Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $ThemeDir $_.Name) -Force
        }
        Write-Host "Deployed custom theme to $ThemeDir"
    }
}

Write-Host ""
Write-Host "Deployment complete. Contents of ${pluginDst}:"
Get-ChildItem -LiteralPath $pluginDst | Select-Object Name, Length, LastWriteTime
