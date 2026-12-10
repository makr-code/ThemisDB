# Extract compile warnings and errors from CMake build output
# Filters to only show issues in src/ modules (not vcpkg, external)

$ErrorActionPreference = [System.Management.Automation.ActionPreference]::Continue
$PSNativeCommandUseErrorActionPreference = $false

$configurePreset = "vscode-windows-release"
$userPresetsPath = Join-Path $PSScriptRoot "..\CMakeUserPresets.json"
if (-not (Test-Path $userPresetsPath) -or
    -not ((Get-Content $userPresetsPath -Raw | ConvertFrom-Json).configurePresets.name -contains $configurePreset)) {
    $configurePreset = "windows-release"
}
$buildDir = & (Join-Path $PSScriptRoot "Get-CMakePresetBinaryDirectory.ps1") `
    -PresetName $configurePreset `
    -FallbackPresetName "windows-release"
if (-not $buildDir) {
    exit 1
}

if (-not (Test-Path (Join-Path $buildDir "CMakeCache.txt"))) {
    Write-Host "Build directory not found. Running CMake configure..."
    & cmake --preset $configurePreset 2>&1 | Select-Object -Last 20
    if ($LASTEXITCODE -ne 0) {
        exit $LASTEXITCODE
    }
}

Write-Host "Running clean build to capture all warnings..."
$buildOutput = & cmake --build --preset $configurePreset --parallel 16 2>&1
$buildExitCode = $LASTEXITCODE
$warningsByModule = @{}
$errorsByModule = @{}

# Process output line by line
$currentModule = "unknown"
foreach ($line in $buildOutput) {
    $lineStr = "$line"
    
    # Skip noise
    if ($lineStr -eq "" -or $lineStr -match "^\[|^Built|^Linking|^Consolidating") {
        continue
    }
    
    # Detect module from file path
    if ($lineStr -match "src\\([a-z_]+)" ) {
        $currentModule = $matches[1]
    }
    
    # Detect warnings and errors in our source code (not vcpkg/external)
    if ($lineStr -match "warning:|error:" -and $lineStr -match "src\\" -and $lineStr -notmatch "vcpkg|external") {
        if ($lineStr -match "error:") {
            if (-not $errorsByModule[$currentModule]) {
                $errorsByModule[$currentModule] = @()
            }
            $errorsByModule[$currentModule] += $lineStr
            Write-Host "[ERROR] $lineStr" -ForegroundColor Red
        } else {
            if (-not $warningsByModule[$currentModule]) {
                $warningsByModule[$currentModule] = @()
            }
            $warningsByModule[$currentModule] += $lineStr
            Write-Host "[WARN] $lineStr" -ForegroundColor Yellow
        }
    }
}

Write-Host ""
Write-Host "======== SUMMARY ========" -ForegroundColor Cyan

if ($errorsByModule.Count -gt 0) {
    Write-Host "ERRORS BY MODULE:" -ForegroundColor Red
    foreach ($module in ($errorsByModule.Keys | Sort-Object)) {
        Write-Host "  ${module}: $($errorsByModule[$module].Count) error(s)"
    }
}

if ($warningsByModule.Count -gt 0) {
    Write-Host "WARNINGS BY MODULE:" -ForegroundColor Yellow
    foreach ($module in ($warningsByModule.Keys | Sort-Object)) {
        Write-Host "  ${module}: $($warningsByModule[$module].Count) warning(s)"
    }
}

if ($errorsByModule.Count -gt 0) {
    Write-Error "Found errors in build. See details above."
    exit 1
}

if ($buildExitCode -ne 0) {
    Write-Error "CMake build failed with exit code $buildExitCode."
    exit $buildExitCode
}

Write-Host ""
Write-Host "[OK] Build completed." -ForegroundColor Green
if ($warningsByModule.Count -gt 0) {
    Write-Host "  $($warningsByModule.Values | Measure-Object -Sum).Sum warnings remain in $($warningsByModule.Count) module(s)."
}
exit 0
