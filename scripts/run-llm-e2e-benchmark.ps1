param(
    [Parameter(Mandatory = $true)]
    [string]$Endpoint,

    [Parameter(Mandatory = $true)]
    [string]$ModelManifest,

    [Parameter(Mandatory = $true)]
    [string]$HardwareManifest,

    [Parameter(Mandatory = $true)]
    [string]$ModelFile,

    [Parameter(Mandatory = $true)]
    [string]$ServerBinary,

    [Parameter(Mandatory = $true)]
    [string]$Output,

    [string]$PromptFile = "",
    [string]$Prompt = "Explain database indexing in one concise sentence.",
    [string]$Token = "",
    [int]$MaxTokens = 64,
    [int]$Requests = 20,
    [int]$Warmup = 3,
    [int]$Concurrency = 1,
    [double]$Timeout = 300,
    [string]$RepoRoot = "."
)

$ErrorActionPreference = "Stop"

foreach ($path in @($ModelManifest, $HardwareManifest, $ModelFile, $ServerBinary)) {
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) {
        throw "Required file not found: $path"
    }
}
if ($PromptFile -and -not (Test-Path -LiteralPath $PromptFile -PathType Leaf)) {
    throw "Prompt file not found: $PromptFile"
}
if (Test-Path -LiteralPath $Output) {
    throw "Refusing to overwrite existing output: $Output"
}

$runner = Join-Path $RepoRoot "benchmarks\llm_http_e2e.py"
if (-not (Test-Path -LiteralPath $runner -PathType Leaf)) {
    throw "LLM E2E runner not found: $runner"
}

$arguments = @(
    $runner,
    "--endpoint", $Endpoint,
    "--model-manifest", $ModelManifest,
    "--hardware-manifest", $HardwareManifest,
    "--model-file", $ModelFile,
    "--server-binary", $ServerBinary,
    "--repo-root", $RepoRoot,
    "--output", $Output,
    "--max-tokens", $MaxTokens,
    "--requests", $Requests,
    "--warmup", $Warmup,
    "--concurrency", $Concurrency,
    "--timeout", $Timeout,
    "--require-release-evidence"
)
if ($PromptFile) {
    $arguments += @("--prompt-file", $PromptFile)
} else {
    $arguments += @("--prompt", $Prompt)
}
if ($Token) {
    $env:THEMIS_LLM_BENCH_TOKEN = $Token
}

try {
    & python @arguments
    if ($LASTEXITCODE -ne 0) {
        throw "LLM E2E benchmark failed with exit code $LASTEXITCODE"
    }
} finally {
    Remove-Item Env:THEMIS_LLM_BENCH_TOKEN -ErrorAction SilentlyContinue
}
