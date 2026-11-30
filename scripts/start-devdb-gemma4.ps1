param(
    [string]$ModelTag = "gemma4:latest"
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$composeFile = Join-Path $repoRoot "docker\docker-compose.devdb-gemma4.yml"
$image = if ($env:THEMIS_DEVDB_GEMMA4_IMAGE) {
    $env:THEMIS_DEVDB_GEMMA4_IMAGE
} else {
    "themisdb-devdb:traceability-verified-20261124"
}
$modelVolume = if ($env:THEMIS_DEVDB_GEMMA4_MODEL_VOLUME) {
    $env:THEMIS_DEVDB_GEMMA4_MODEL_VOLUME
} else {
    "themisdb-devdb-gemma4-models"
}
$env:THEMIS_DEVDB_GEMMA4_IMAGE = $image
$env:THEMIS_DEVDB_GEMMA4_MODEL_VOLUME = $modelVolume

$modelfile = & ollama show --modelfile $ModelTag
if ($LASTEXITCODE -ne 0) {
    throw "Could not read local Ollama model '$ModelTag'. Ensure it is already installed; this script does not download models."
}

$fromLine = $modelfile | Where-Object { $_ -match '^\s*FROM\s+' } | Select-Object -First 1
if (-not $fromLine) {
    throw "Ollama did not report a local model file for '$ModelTag'."
}

$modelPath = $fromLine -replace '^\s*FROM\s+', '' -replace '^"|"$', ''
$resolvedModelPath = Resolve-Path -LiteralPath $modelPath -ErrorAction Stop
$stream = [System.IO.File]::OpenRead($resolvedModelPath.Path)
try {
    $headerBytes = New-Object byte[] 4
    $bytesRead = $stream.Read($headerBytes, 0, $headerBytes.Length)
    $header = [System.Text.Encoding]::ASCII.GetString($headerBytes, 0, $bytesRead)
}
finally {
    $stream.Dispose()
}

if ($header -ne "GGUF") {
    throw "The local model file is not GGUF (header '$header'); refusing to mount it as a llama.cpp model."
}

if ([System.IO.Path]::GetFileName($resolvedModelPath.Path) -match '^sha256-([0-9a-fA-F]{64})$') {
    $expectedHash = $Matches[1].ToLowerInvariant()
} else {
    $expectedHash = (Get-FileHash -LiteralPath $resolvedModelPath.Path -Algorithm SHA256).Hash.ToLowerInvariant()
}

& docker image inspect $image > $null
if ($LASTEXITCODE -ne 0) {
    throw "Required image '$image' is not available locally. Build an LLM-enabled ThemisDB runtime first."
}

& docker volume inspect $modelVolume > $null 2>&1
if ($LASTEXITCODE -ne 0) {
    & docker volume create $modelVolume > $null
    if ($LASTEXITCODE -ne 0) {
        throw "Could not create the isolated Gemma 4 model volume '$modelVolume'."
    }
}

$helperName = "themisdb-devdb-gemma4-provision-$([Guid]::NewGuid().ToString('N').Substring(0, 8))"
$helperCreated = $false
try {
    & docker run -d --name $helperName --user 0:0 --network none `
        --mount "type=volume,source=$modelVolume,target=/models" `
        --entrypoint /bin/sh $image -c "sleep 3600" > $null
    if ($LASTEXITCODE -ne 0) {
        throw "Could not start the temporary model-volume provisioner."
    }
    $helperCreated = $true

    $existingHashOutput = & docker exec $helperName sh -c 'if [ -f /models/gemma4.gguf ]; then sha256sum /models/gemma4.gguf | cut -d " " -f 1; fi'
    if ($LASTEXITCODE -ne 0) {
        throw "Could not inspect the Gemma 4 model volume."
    }
    $existingHash = ""
    if ($existingHashOutput) {
        $existingHash = [string]($existingHashOutput | Select-Object -First 1)
        $existingHash = $existingHash.Trim().ToLowerInvariant()
    }

    if ($existingHash) {
        if ($existingHash -ne $expectedHash) {
            throw "The Gemma 4 model volume already contains a different model; refusing to overwrite it."
        }
    } else {
        & docker cp $resolvedModelPath.Path "${helperName}:/models/gemma4.gguf" > $null
        if ($LASTEXITCODE -ne 0) {
            throw "Could not copy the local GGUF into the isolated Docker model volume."
        }

        $copiedHashOutput = & docker exec $helperName sha256sum /models/gemma4.gguf
        if ($LASTEXITCODE -ne 0) {
            throw "Could not verify the copied Gemma 4 model."
        }
        $copiedHash = (($copiedHashOutput | Select-Object -First 1) -split '\s+')[0].ToLowerInvariant()
        if ($copiedHash -ne $expectedHash) {
            & docker exec $helperName rm -f /models/gemma4.gguf > $null
            throw "The copied Gemma 4 model checksum does not match the Ollama blob name."
        }
    }
}
finally {
    if ($helperCreated) {
        & docker rm -f $helperName > $null
    }
}

& docker compose -f $composeFile up -d
if ($LASTEXITCODE -ne 0) {
    throw "Docker Compose failed to start the isolated Gemma 4 DevDB."
}
