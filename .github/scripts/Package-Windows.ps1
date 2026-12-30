#Requires -Version 7.0
<#
.SYNOPSIS
    Packages SonicMorph (obs-sonicmorph) into a portable OBS 33+ ZIP, Inno Setup 6 Windows x64 Installer EXE,
    and SHA-256 CHECKSUMS.txt.

.DESCRIPTION
    Verifies staged plugin binaries, manifest.json, HLSL .effect shaders, and locale files, creates
    programdata\ and portable\ staging trees, emits obs-sonicmorph-<ver>-windows-x64.zip and
    obs-sonicmorph-<ver>-windows-x64-Installer.exe, and writes CHECKSUMS.txt.
#>

[CmdletBinding()]
param(
    [ValidateSet('Release', 'RelWithDebInfo', 'Debug', 'MinSizeRel')]
    [string] $Configuration = 'RelWithDebInfo',

    [string] $BuildDir = 'build_x64',

    [string] $InstallPrefix = '',

    [string] $OutputDir = 'release\packages',

    [switch] $SkipInstaller,

    [switch] $Local
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Write-Step {
    param([string] $Message)
    Write-Host "`n==> $Message" -ForegroundColor Cyan
}

function Find-Iscc {
    $Cmd = Get-Command iscc -ErrorAction SilentlyContinue
    if ($Cmd) {
        return $Cmd.Source
    }

    $Candidates = [System.Collections.Generic.List[string]]::new()
    if (${env:ProgramFiles(x86)}) {
        $Candidates.Add((Join-Path ${env:ProgramFiles(x86)} 'Inno Setup 6\ISCC.exe'))
    }
    if ($env:ProgramFiles) {
        $Candidates.Add((Join-Path $env:ProgramFiles 'Inno Setup 6\ISCC.exe'))
    }
    $Candidates.Add('C:\Program Files (x86)\Inno Setup 6\ISCC.exe')
    $Candidates.Add('C:\ProgramData\chocolatey\bin\ISCC.exe')
    foreach ($Path in $Candidates) {
        if ($Path -and (Test-Path $Path)) {
            return $Path
        }
    }
    return $null
}

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
Push-Location $RepoRoot
try {
    $BuildSpecPath = Join-Path $RepoRoot 'buildspec.json'
    if (-not (Test-Path $BuildSpecPath)) {
        throw "buildspec.json not found at $BuildSpecPath"
    }

    $BuildSpec = Get-Content -Raw -Path $BuildSpecPath | ConvertFrom-Json
    $ModuleName = [string]$BuildSpec.name
    $Version = [string]$BuildSpec.version

    if ([string]::IsNullOrWhiteSpace($InstallPrefix)) {
        $InstallPrefix = Join-Path $RepoRoot "release\$Configuration"
    } elseif (-not [System.IO.Path]::IsPathRooted($InstallPrefix)) {
        $InstallPrefix = Join-Path $RepoRoot $InstallPrefix
    }

    $BuildDirFull = if ([System.IO.Path]::IsPathRooted($BuildDir)) { $BuildDir } else { Join-Path $RepoRoot $BuildDir }
    $OutputDirFull = if ([System.IO.Path]::IsPathRooted($OutputDir)) { $OutputDir } else { Join-Path $RepoRoot $OutputDir }
    $StagingDir = Join-Path $RepoRoot 'release\staging'
    $PluginRoot = Join-Path $InstallPrefix $ModuleName

    Write-Step "Verifying staged OBS 33+ plugin files in $PluginRoot"

    $RequiredFiles = @(
        (Join-Path $PluginRoot "$ModuleName.dll"),
        (Join-Path $PluginRoot 'data\manifest.json'),
        (Join-Path $PluginRoot 'data\locale\en-US.ini')
    )
    foreach ($Req in $RequiredFiles) {
        if (-not (Test-Path -PathType Leaf $Req)) {
            throw "Required staged plugin file is missing: $Req"
        }
    }

    # Validate manifest.json is well-formed JSON with no leftover CMake @placeholders@
    $ManifestRaw = Get-Content -Raw -Path (Join-Path $PluginRoot 'data\manifest.json')
    if ($ManifestRaw -match '@[A-Za-z0-9_]+@') {
        throw "Unexpanded CMake placeholder found in staged manifest.json:`n$ManifestRaw"
    }
    $null = $ManifestRaw | ConvertFrom-Json

    # Verify HLSL .effect shaders exist
    $EffectsDir = Join-Path $PluginRoot 'data\effects'
    if (-not (Test-Path -PathType Container $EffectsDir)) {
        throw "Required staged effects directory is missing: $EffectsDir"
    }
    $EffectFiles = @(Get-ChildItem -Path $EffectsDir -Filter '*.effect' -File)
    if ($EffectFiles.Count -eq 0) {
        throw "No .effect shader files found in $EffectsDir"
    }
    Write-Host "Verified $ModuleName.dll, manifest.json, en-US.ini, and $($EffectFiles.Count) .effect shader(s)." -ForegroundColor Green

    Write-Step "Preparing ProgramData and Portable staging trees under $StagingDir"
    if (Test-Path $StagingDir) {
        Remove-Item -Recurse -Force -Path $StagingDir
    }
    $ProgramDataModuleDir = Join-Path $StagingDir "programdata\$ModuleName"
    $PortableModuleDir = Join-Path $StagingDir "portable\plugins\$ModuleName"

    New-Item -ItemType Directory -Force -Path $ProgramDataModuleDir | Out-Null
    New-Item -ItemType Directory -Force -Path $PortableModuleDir | Out-Null
    New-Item -ItemType Directory -Force -Path $OutputDirFull | Out-Null

    # Copy plugin DLL and data/ (exclude .pdb from end-user distribution packages)
    foreach ($DestDir in @($ProgramDataModuleDir, $PortableModuleDir)) {
        Copy-Item -Path (Join-Path $PluginRoot "$ModuleName.dll") -Destination $DestDir -Force
        Copy-Item -Path (Join-Path $PluginRoot 'data') -Destination $DestDir -Recurse -Force
    }

    Write-Step "Creating portable flattened ZIP package"
    $ZipName = "$ModuleName-$Version-windows-x64.zip"
    $ZipPath = Join-Path $OutputDirFull $ZipName
    if (Test-Path $ZipPath) {
        Remove-Item -Force -Path $ZipPath
    }

    Compress-Archive -Path $ProgramDataModuleDir -DestinationPath $ZipPath -CompressionLevel Optimal -Force

    # Sanity-check ZIP entries
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $ZipArchive = [System.IO.Compression.ZipFile]::OpenRead($ZipPath)
    try {
        $EntryNames = @($ZipArchive.Entries | ForEach-Object { $_.FullName.Replace('\', '/') })
        foreach ($ExpectedEntry in @("$ModuleName/$ModuleName.dll", "$ModuleName/data/manifest.json", "$ModuleName/data/locale/en-US.ini")) {
            if ($EntryNames -notcontains $ExpectedEntry) {
                throw "ZIP sanity check failed: missing entry '$ExpectedEntry' in $ZipPath"
            }
        }
    }
    finally {
        $ZipArchive.Dispose()
    }
    Write-Host "Created $ZipPath" -ForegroundColor Green

    $PackagedArtifacts = [System.Collections.Generic.List[System.IO.FileInfo]]::new()
    $PackagedArtifacts.Add((Get-Item $ZipPath))

    if (-not $SkipInstaller) {
        Write-Step "Building Inno Setup 6 Windows x64 Installer (.exe)"
        $GeneratedIss = Join-Path $BuildDirFull 'installer-Windows.generated.iss'
        if (-not (Test-Path -PathType Leaf $GeneratedIss)) {
            throw "Generated Inno Setup script not found: $GeneratedIss (run Build-Windows.ps1 first)."
        }

        $IsccPath = Find-Iscc
        if (-not $IsccPath) {
            throw 'Inno Setup 6 compiler (iscc.exe) not found. Install Inno Setup 6 or pass -SkipInstaller locally.'
        }

        $IsccArgs = @(
            "/DSourceRoot=$RepoRoot",
            "/DStagingDir=$StagingDir",
            "/DOutputDir=$OutputDirFull",
            $GeneratedIss
        )
        Write-Host "+ $IsccPath $($IsccArgs -join ' ')" -ForegroundColor DarkGray
        & $IsccPath @IsccArgs
        if ($LASTEXITCODE -ne 0) {
            throw "Inno Setup compiler failed with exit code $LASTEXITCODE"
        }

        $InstallerName = "$ModuleName-$Version-windows-x64-Installer.exe"
        $InstallerPath = Join-Path $OutputDirFull $InstallerName
        if (-not (Test-Path -PathType Leaf $InstallerPath)) {
            throw "Expected installer was not produced: $InstallerPath"
        }
        Write-Host "Created $InstallerPath" -ForegroundColor Green
        $PackagedArtifacts.Insert(0, (Get-Item $InstallerPath))
    }

    Write-Step "Generating SHA-256 CHECKSUMS.txt"
    $ChecksumLines = foreach ($Artifact in $PackagedArtifacts) {
        $Hash = (Get-FileHash -Path $Artifact.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
        "$Hash  $($Artifact.Name)"
    }
    $ChecksumsPath = Join-Path $OutputDirFull 'CHECKSUMS.txt'
    $Utf8NoBom = [System.Text.UTF8Encoding]::new($false)
    [System.IO.File]::WriteAllText($ChecksumsPath, ($ChecksumLines -join "`n") + "`n", $Utf8NoBom)

    Write-Host "`nPackaged artifacts in ${OutputDirFull}:" -ForegroundColor Green
    foreach ($Line in $ChecksumLines) {
        Write-Host "  $Line"
    }
    Write-Step "Windows packaging completed successfully."
}
finally {
    Pop-Location
}
