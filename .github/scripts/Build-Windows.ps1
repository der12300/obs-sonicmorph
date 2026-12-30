#Requires -Version 7.0
<#
.SYNOPSIS
    Configures, builds, tests, and stages SonicMorph (obs-sonicmorph) for OBS Studio 33+ on Windows x64.

.DESCRIPTION
    Usable both in GitHub Actions (CI=true) and locally on Windows workstations.
    In CI mode, defaults to the 'windows-ci-x64' preset (warnings as errors).
    Locally (or with -Local), defaults to 'windows-x64' (or pass -Preset windows-vs2022-x64 for VS 2022).
#>

[CmdletBinding()]
param(
    [ValidateSet('Release', 'RelWithDebInfo', 'Debug', 'MinSizeRel')]
    [string] $Configuration = 'RelWithDebInfo',

    [string] $Preset = '',

    [switch] $Local,

    [switch] $SkipTests,

    [switch] $SkipInstall,

    [string] $InstallPrefix = ''
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Write-Step {
    param([string] $Message)
    Write-Host "`n==> $Message" -ForegroundColor Cyan
}

function Invoke-Checked {
    param(
        [Parameter(Mandatory)]
        [string] $FilePath,

        [Parameter(Mandatory)]
        [string[]] $ArgumentList
    )

    Write-Host "+ $FilePath $($ArgumentList -join ' ')" -ForegroundColor DarkGray
    & $FilePath @ArgumentList
    if ($LASTEXITCODE -ne 0) {
        throw "Command failed with exit code ${LASTEXITCODE}: $FilePath $($ArgumentList -join ' ')"
    }
}

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
Push-Location $RepoRoot
try {
    $IsCi = ($env:CI -eq 'true') -and (-not $Local.IsPresent)
    if ([string]::IsNullOrWhiteSpace($Preset)) {
        $Preset = if ($IsCi) { 'windows-ci-x64' } else { 'windows-x64' }
    }

    if ([string]::IsNullOrWhiteSpace($InstallPrefix)) {
        $InstallPrefix = Join-Path $RepoRoot "release\$Configuration"
    }

    # Resolve binaryDir from CMakePresets.json when present (fallback: build_x64)
    $BinaryDir = Join-Path $RepoRoot 'build_x64'
    $PresetsPath = Join-Path $RepoRoot 'CMakePresets.json'
    if (Test-Path $PresetsPath) {
        $PresetsJson = Get-Content -Raw -Path $PresetsPath | ConvertFrom-Json
        $PresetMap = @{}
        foreach ($p in $PresetsJson.configurePresets) {
            $PresetMap[$p.name] = $p
        }

        $CurrentName = $Preset
        $Visited = [System.Collections.Generic.HashSet[string]]::new()
        while ($CurrentName -and $PresetMap.ContainsKey($CurrentName) -and $Visited.Add($CurrentName)) {
            $Entry = $PresetMap[$CurrentName]
            if ($Entry.PSObject.Properties['binaryDir'] -and -not [string]::IsNullOrWhiteSpace($Entry.binaryDir)) {
                $BinaryDir = $Entry.binaryDir.Replace('${sourceDir}', $RepoRoot)
                break
            }
            if ($Entry.PSObject.Properties['inherits']) {
                $CurrentName = if ($Entry.inherits -is [array]) { $Entry.inherits[0] } else { [string]$Entry.inherits }
            } else {
                $CurrentName = $null
            }
        }
    }

    if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
        throw 'cmake was not found on PATH. Install CMake 3.28+ and retry.'
    }
    if ((-not $SkipTests) -and (-not (Get-Command ctest -ErrorAction SilentlyContinue))) {
        throw 'ctest was not found on PATH. Install CMake 3.28+ and retry.'
    }

    Write-Step "Configuring SonicMorph (preset: $Preset, config: $Configuration)"
    Invoke-Checked -FilePath 'cmake' -ArgumentList @('--preset', $Preset)

    Write-Step "Building SonicMorph ($Configuration)"
    Invoke-Checked -FilePath 'cmake' -ArgumentList @(
        '--build', '--preset', $Preset,
        '--config', $Configuration,
        '--parallel'
    )

    if (-not $SkipTests) {
        Write-Step "Running C++17 core unit tests (CTest)"
        Invoke-Checked -FilePath 'ctest' -ArgumentList @(
            '--test-dir', $BinaryDir,
            '-C', $Configuration,
            '--output-on-failure'
        )
    }

    if (-not $SkipInstall) {
        Write-Step "Installing staged plugin output to $InstallPrefix"
        if (Test-Path $InstallPrefix) {
            Remove-Item -Recurse -Force -Path $InstallPrefix
        }
        Invoke-Checked -FilePath 'cmake' -ArgumentList @(
            '--install', $BinaryDir,
            '--prefix', $InstallPrefix,
            '--config', $Configuration
        )

        Write-Host "`nStaged files under ${InstallPrefix}:" -ForegroundColor Green
        Get-ChildItem -Recurse -File -Path $InstallPrefix | ForEach-Object {
            $Rel = [System.IO.Path]::GetRelativePath($InstallPrefix, $_.FullName)
            Write-Host "  $Rel ($($_.Length) bytes)"
        }
    }

    Write-Step "Windows build completed successfully."
}
finally {
    Pop-Location
}
