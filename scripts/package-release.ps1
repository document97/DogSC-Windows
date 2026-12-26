[CmdletBinding()]
param(
    [string]$QtRoot = 'D:\Qt',
    [string]$BuildDir = '',
    [string]$Config = '',
    [string]$Version = '',
    [string]$Repo = 'document97/DogSC-Windows',
    [string]$StageDir = '',
    [string]$OutDir = '',
    [switch]$SkipInstaller,
    [switch]$RequireInstaller
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
if (-not $BuildDir) { $BuildDir = Join-Path $RepoRoot 'build' }
if (-not $StageDir) { $StageDir = Join-Path $RepoRoot 'dist\DogSC' }
if (-not $OutDir)   { $OutDir   = Join-Path $RepoRoot 'dist\release' }

if (-not $Version) {
    $cmakeText = Get-Content (Join-Path $RepoRoot 'CMakeLists.txt') -Raw
    if ($cmakeText -match 'project\s*\(\s*DogSCWindows\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+(?:\.[0-9]+)?)') {
        $Version = $Matches[1]
    } else {
        throw 'Unable to detect project version from CMakeLists.txt; pass -Version explicitly.'
    }
}
$Version = $Version.TrimStart('v', 'V')

function Resolve-Windeployqt([string]$Root) {
    $candidates = @()
    if ($env:Qt6_DIR) {
        $candidates += (Join-Path $env:Qt6_DIR '..\..\..\bin\windeployqt.exe')
        $candidates += (Join-Path $env:Qt6_DIR 'bin\windeployqt.exe')
    }
    if ($Root) {
        $candidates += (Join-Path $Root 'bin\windeployqt.exe')
        if (Test-Path $Root) {
            $found = Get-ChildItem -Path $Root -Filter 'windeployqt.exe' -Recurse -Depth 3 -ErrorAction SilentlyContinue |
                Where-Object { $_.FullName -match 'msvc2022_64|msvc2019_64' } |
                Sort-Object FullName -Descending |
                Select-Object -First 1
            if ($found) { $candidates += $found.FullName }
        }
    }
    $cmd = Get-Command windeployqt.exe -ErrorAction SilentlyContinue
    if ($cmd) { $candidates += $cmd.Source }
    foreach ($c in $candidates) {
        if ($c -and (Test-Path $c)) { return (Resolve-Path $c).Path }
    }
    throw "windeployqt.exe not found under '$Root' or PATH."
}

function Resolve-VcCrtDir {
    $roots = @()
    if ($env:VCToolsRedistDir) { $roots += $env:VCToolsRedistDir }
    foreach ($ed in @('Community', 'Professional', 'Enterprise', 'BuildTools')) {
        $base = "C:\Program Files\Microsoft Visual Studio\2022\$ed\VC\Redist\MSVC"
        if (Test-Path $base) {
            $vers = Get-ChildItem $base -Directory -ErrorAction SilentlyContinue |
                Where-Object { $_.Name -match '^[0-9]' } |
                Sort-Object Name -Descending
            foreach ($v in $vers) { $roots += $v.FullName }
        }
    }
    foreach ($r in $roots) {
        $crt = Join-Path $r 'x64\Microsoft.VC143.CRT'
        if (Test-Path (Join-Path $crt 'vcruntime140.dll')) { return $crt }
    }
    return $null
}

function Resolve-Iscc {
    $cmd = Get-Command ISCC.exe -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    foreach ($p in @(
        'C:\Program Files (x86)\Inno Setup 6\ISCC.exe',
        'C:\Program Files\Inno Setup 6\ISCC.exe',
        (Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe')
    )) {
        if ($p -and (Test-Path $p)) { return $p }
    }
    return $null
}

$BinDir = if ($Config) { Join-Path $BuildDir $Config } else { $BuildDir }
$DogscExe = Join-Path $BinDir 'dogsc.exe'
$CliExe   = Join-Path $BinDir 'dogsc-cli.exe'
if (-not (Test-Path $DogscExe)) { throw "Missing $DogscExe. Build the project first." }
if (-not (Test-Path $CliExe))   { throw "Missing $CliExe. Build the project first." }

$Windeployqt = Resolve-Windeployqt $QtRoot
Write-Host "Using windeployqt: $Windeployqt"
Write-Host "Packaging DogSC v$Version from $BinDir"

# 1. Fresh staging directory
if (Test-Path $StageDir) { Remove-Item $StageDir -Recurse -Force }
New-Item -ItemType Directory -Path $StageDir -Force | Out-Null
Copy-Item $DogscExe $StageDir
Copy-Item $CliExe   $StageDir
Copy-Item (Join-Path $RepoRoot 'LICENSE') $StageDir
$SoundtrackSrc = Join-Path $RepoRoot 'resources\soundtrack'
if (Test-Path $SoundtrackSrc) {
    New-Item -ItemType Directory -Path (Join-Path $StageDir 'resources') -Force | Out-Null
    Copy-Item $SoundtrackSrc (Join-Path $StageDir 'resources\soundtrack') -Recurse -Force
}
$AgentSrc = Join-Path $RepoRoot 'resources\agent'
if (Test-Path $AgentSrc) {
    New-Item -ItemType Directory -Path (Join-Path $StageDir 'resources') -Force | Out-Null
    Copy-Item $AgentSrc (Join-Path $StageDir 'resources\agent') -Recurse -Force
}

# 2. Deploy Qt runtime via windeployqt (skip software OpenGL and DXC compiler)
$QmlDir = Join-Path $RepoRoot 'src\app\qml'
& $Windeployqt `
    --release `
    --no-translations `
    --no-compiler-runtime `
    --no-opengl-sw `
    --no-system-dxc-compiler `
    --qmldir $QmlDir `
    (Join-Path $StageDir 'dogsc.exe')
if ($LASTEXITCODE -ne 0) { throw "windeployqt failed with exit code $LASTEXITCODE" }

# Ensure Qt TLS backend exists for HTTPS (AI assistant & update checker)
$TlsBackend = Join-Path $StageDir 'tls\qschannelbackend.dll'
if (-not (Test-Path $TlsBackend)) {
    $QtBinDir = Split-Path $Windeployqt -Parent
    $QtPluginsTls = Join-Path (Split-Path $QtBinDir -Parent) 'plugins\tls\qschannelbackend.dll'
    if (Test-Path $QtPluginsTls) {
        New-Item -ItemType Directory -Path (Join-Path $StageDir 'tls') -Force | Out-Null
        Copy-Item $QtPluginsTls $TlsBackend
    }
}

# 3. Copy app-local MSVC 2022 CRT runtime DLLs for clean Windows machines
$VcCrtDir = Resolve-VcCrtDir
if ($VcCrtDir) {
    Write-Host "Bundling MSVC CRT from: $VcCrtDir"
    $crtFiles = @(
        'vcruntime140.dll',
        'vcruntime140_1.dll',
        'msvcp140.dll',
        'msvcp140_1.dll',
        'msvcp140_2.dll',
        'msvcp140_atomic_wait.dll',
        'msvcp140_codecvt_ids.dll',
        'concrt140.dll'
    )
    foreach ($f in $crtFiles) {
        $src = Join-Path $VcCrtDir $f
        if (Test-Path $src) { Copy-Item $src $StageDir -Force }
    }
} else {
    Write-Warning 'MSVC CRT redist directory not found; portable package will require VC++ 2022 Redistributable on target machine.'
}

# 4. Prune unused Qt bloat (unused QML styles, design-time tooling, software OpenGL/DXC)
$removePaths = @(
    'opengl32sw.dll',
    'dxcompiler.dll',
    'dxil.dll',
    'qmltooling',
    'Qt6QuickControls2Material.dll',
    'Qt6QuickControls2MaterialStyleImpl.dll',
    'Qt6QuickControls2Imagine.dll',
    'Qt6QuickControls2ImagineStyleImpl.dll',
    'Qt6QuickControls2Fusion.dll',
    'Qt6QuickControls2FusionStyleImpl.dll',
    'Qt6QuickControls2Universal.dll',
    'Qt6QuickControls2UniversalStyleImpl.dll',
    'qml\QtQuick\Controls\Material',
    'qml\QtQuick\Controls\Imagine',
    'qml\QtQuick\Controls\Fusion',
    'qml\QtQuick\Controls\Universal',
    'qml\QtQml\DesignSupport',
    'qml\QtQml\XmlListModel',
    'qml\QtQuick\LocalStorage',
    'qml\QtQuick\Particles',
    'qml\QtQuick\tooling',
    'qml\QtQuick\VectorImage',
    'qml\QtQuick\Shapes\DesignHelpers'
)
foreach ($rel in $removePaths) {
    $target = Join-Path $StageDir $rel
    if (Test-Path $target) {
        Remove-Item $target -Recurse -Force
    }
}
Get-ChildItem -Path (Join-Path $StageDir 'qml') -Filter '*.qmltypes' -Recurse -ErrorAction SilentlyContinue |
    Remove-Item -Force

$stageBytes = (Get-ChildItem $StageDir -Recurse -File | Measure-Object -Property Length -Sum).Sum
Write-Host ("Staged payload size: {0:N2} MB" -f ($stageBytes / 1MB))

# 5. Build portable ZIP (wrapping DogSC/ folder at root)
New-Item -ItemType Directory -Path $OutDir -Force | Out-Null
$ZipName = "DogSC-v$Version-win64-portable.zip"
$ZipPath = Join-Path $OutDir $ZipName
if (Test-Path $ZipPath) { Remove-Item $ZipPath -Force }
Compress-Archive -Path $StageDir -DestinationPath $ZipPath -CompressionLevel Optimal
Write-Host ("Created portable archive: {0} ({1:N2} MB)" -f $ZipPath, ((Get-Item $ZipPath).Length / 1MB))

# 6. Build Inno Setup installer EXE if ISCC.exe is available
$Artifacts = @($ZipPath)
if (-not $SkipInstaller) {
    $Iscc = Resolve-Iscc
    if ($Iscc) {
        Write-Host "Building Inno Setup installer with: $Iscc"
        $IssPath = Join-Path $RepoRoot 'installer\DogSC.iss'
        & $Iscc `
            "/DAppVersion=$Version" `
            "/DSourceDir=$StageDir" `
            "/DOutputDir=$OutDir" `
            "/DRepoUrl=https://github.com/$Repo" `
            $IssPath
        if ($LASTEXITCODE -ne 0) { throw "ISCC failed with exit code $LASTEXITCODE" }
        $SetupPath = Join-Path $OutDir "DogSC-v$Version-win64-setup.exe"
        if (Test-Path $SetupPath) {
            $Artifacts += $SetupPath
            Write-Host ("Created installer: {0} ({1:N2} MB)" -f $SetupPath, ((Get-Item $SetupPath).Length / 1MB))
        }
    } elseif ($RequireInstaller) {
        throw 'ISCC.exe (Inno Setup 6) not found, and -RequireInstaller was specified.'
    } else {
        Write-Warning 'ISCC.exe (Inno Setup 6) not found locally; skipped setup.exe. Install Inno Setup 6 or run via GitHub Actions release workflow.'
    }
}

# 7. Write SHA256SUMS.txt
$SumsPath = Join-Path $OutDir 'SHA256SUMS.txt'
$lines = foreach ($file in $Artifacts) {
    $hash = (Get-FileHash -Path $file -Algorithm SHA256).Hash.ToLowerInvariant()
    "{0}  {1}" -f $hash, (Split-Path $file -Leaf)
}
Set-Content -Path $SumsPath -Value $lines -Encoding Ascii
Write-Host "Wrote checksums: $SumsPath"
Get-Content $SumsPath
