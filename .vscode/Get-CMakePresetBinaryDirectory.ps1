param(
    [Parameter(Mandatory = $true)]
    [string]$PresetName,

    [Parameter(Mandatory = $true)]
    [string]$FallbackPresetName
)

$workspaceRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$presetFiles = @(
    (Join-Path $workspaceRoot "CMakeUserPresets.json"),
    (Join-Path $workspaceRoot "CMakePresets.json")
)

$preset = $null
foreach ($presetFile in $presetFiles) {
    if (-not (Test-Path $presetFile)) {
        continue
    }

    $presets = Get-Content $presetFile -Raw | ConvertFrom-Json
    $preset = $presets.configurePresets |
        Where-Object { $_.name -eq $PresetName } |
        Select-Object -First 1
    if ($preset) {
        break
    }
}

if (-not $preset) {
    $PresetName = $FallbackPresetName
    $sharedPresets = Get-Content (Join-Path $workspaceRoot "CMakePresets.json") -Raw |
        ConvertFrom-Json
    $preset = $sharedPresets.configurePresets |
        Where-Object { $_.name -eq $PresetName } |
        Select-Object -First 1
}

if (-not $preset -or -not $preset.binaryDir) {
    Write-Error "No binary directory found for configure preset '$PresetName'."
    exit 1
}

$binaryDir = [string]$preset.binaryDir
$binaryDir = $binaryDir.Replace('${sourceDir}', $workspaceRoot)
if ($binaryDir -match '\$\{[^}]+\}|\$(env|penv)\{[^}]+\}') {
    Write-Error "Unsupported unresolved CMake macro in binaryDir '$($preset.binaryDir)'."
    exit 1
}

if (-not [System.IO.Path]::IsPathRooted($binaryDir)) {
    $binaryDir = Join-Path $workspaceRoot $binaryDir
}

[System.IO.Path]::GetFullPath($binaryDir)
