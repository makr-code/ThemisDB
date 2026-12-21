param(
    [Parameter(Mandatory = $true)][string]$ServerBinary,
    [Parameter(Mandatory = $true)][string]$ServerConfig,
    [Parameter(Mandatory = $true)][string]$ExpectedServerSha256,
    [Parameter(Mandatory = $true)][string]$ExpectedServerConfigSha256,
    [Parameter(Mandatory = $true)][string]$ServerSourceRevision,
    [Parameter(Mandatory = $true)][int]$PostgresPort,
    [Parameter(Mandatory = $true)][string]$JdbcDriverJar,
    [Parameter(Mandatory = $true)][string]$JdbcDriverSha256,
    [Parameter(Mandatory = $true)][string]$JdbcDriverRevision,
    [Parameter(Mandatory = $true)][string]$BenchBaseJar,
    [Parameter(Mandatory = $true)][string]$BenchBaseSha256,
    [Parameter(Mandatory = $true)][string]$BenchBaseRevision,
    [Parameter(Mandatory = $true)][string]$OutputDirectory,
    [switch]$Overwrite
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

function Assert-Artifact {
    param(
        [string]$Name,
        [string]$Path,
        [string]$ExpectedSha
    )
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "$Name does not exist: $Path"
    }
    if ($ExpectedSha -notmatch '^[0-9a-fA-F]{64}$') {
        throw "$Name SHA-256 must contain 64 hexadecimal digits"
    }
    $actual = (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($actual -ne $ExpectedSha.ToLowerInvariant()) {
        throw "$Name SHA-256 mismatch"
    }
}

function Assert-LoopbackPortAvailable {
    param([int]$Port)
    $listener = [Net.Sockets.TcpListener]::new(
        [Net.IPAddress]::Loopback,
        $Port
    )
    try {
        $listener.Start()
    } catch {
        throw "PostgreSQL port $Port is already occupied on 127.0.0.1"
    } finally {
        if ($listener.Server -and $listener.Server.IsBound) {
            $listener.Stop()
        }
    }
}

if (-not (Test-Path -LiteralPath $ServerBinary -PathType Leaf)) {
    throw "Server binary does not exist: $ServerBinary"
}
if (-not (Test-Path -LiteralPath $ServerConfig -PathType Leaf)) {
    throw "Server config does not exist: $ServerConfig"
}
if ($PostgresPort -lt 1 -or $PostgresPort -gt 65535) {
    throw "PostgresPort must be in 1..65535"
}
Assert-Artifact 'PostgreSQL JDBC driver' $JdbcDriverJar $JdbcDriverSha256
Assert-Artifact 'BenchBase JAR' $BenchBaseJar $BenchBaseSha256
Assert-Artifact 'ThemisDB server binary' $ServerBinary $ExpectedServerSha256
Assert-Artifact 'ThemisDB server config' $ServerConfig $ExpectedServerConfigSha256
if ([string]::IsNullOrWhiteSpace($JdbcDriverRevision) -or
    [string]::IsNullOrWhiteSpace($BenchBaseRevision)) {
    throw "JDBC driver and BenchBase revisions must be nonempty"
}

$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$output = [IO.Path]::GetFullPath($OutputDirectory)
if ([IO.Path]::GetPathRoot($output).TrimEnd('\') -eq $output.TrimEnd('\')) {
    throw "Refusing to use a filesystem root as OutputDirectory"
}
if ([string]::Equals(
        $output.TrimEnd('\'),
        $root.TrimEnd('\'),
        [StringComparison]::OrdinalIgnoreCase)) {
    throw "Refusing to use the checkout root as OutputDirectory"
}
$outputPrefix = $output.TrimEnd('\') + '\'
$checkoutPath = $root.TrimEnd('\')
if ($checkoutPath.StartsWith(
        $outputPrefix,
        [StringComparison]::OrdinalIgnoreCase)) {
    throw "Refusing to use an ancestor of the checkout as OutputDirectory"
}
if (Test-Path -LiteralPath $output) {
    $outputItem = Get-Item -LiteralPath $output -Force
    if ($outputItem.Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw "OutputDirectory must not be a symbolic link or junction"
    }
    if (-not $Overwrite) {
        throw "OutputDirectory already exists; pass -Overwrite for an explicit clean"
    }
    $ownershipMarker = Join-Path $output '.themis-owned-output'
    if (-not (Test-Path -LiteralPath $ownershipMarker -PathType Leaf) -or
        (Get-Content -LiteralPath $ownershipMarker -Raw).Trim() -ne
            'postgres-jdbc-benchbase-gate') {
        throw "Existing OutputDirectory is not owned by this gate; refusing recursive deletion"
    }
    Remove-Item -LiteralPath $output -Recurse -Force
}
New-Item -ItemType Directory -Path $output | Out-Null
$serverData = Join-Path $output 'server-data'
New-Item -ItemType Directory -Path $serverData | Out-Null
if (@(Get-ChildItem -LiteralPath $serverData -Force).Count -ne 0) {
    throw "Isolated server-data directory is not fresh and empty"
}
Set-Content -LiteralPath (Join-Path $output '.themis-owned-output') `
    -Value 'postgres-jdbc-benchbase-gate' -Encoding utf8

$jdbcOutput = Join-Path $output 'jdbc'
$benchbaseOutput = Join-Path $output 'benchbase'
$serverStdout = Join-Path $output 'server.stdout.log'
$serverStderr = Join-Path $output 'server.stderr.log'
$identityManifest = Join-Path $output 'gate-identity.json'

if ($ServerSourceRevision -notmatch '^[0-9a-fA-F]{40}$') {
    throw "ServerSourceRevision must be a full 40-character Git revision"
}
$checkoutRevision = (& git -C $root rev-parse HEAD).Trim().ToLowerInvariant()
if ($LASTEXITCODE -ne 0 -or
    $checkoutRevision -ne $ServerSourceRevision.ToLowerInvariant()) {
    throw "ServerSourceRevision does not match the current checkout HEAD"
}
$serverSha = (Get-FileHash -LiteralPath $ServerBinary -Algorithm SHA256).Hash.ToLowerInvariant()
$configSha = (Get-FileHash -LiteralPath $ServerConfig -Algorithm SHA256).Hash.ToLowerInvariant()

Assert-LoopbackPortAvailable $PostgresPort
$expectedEndpoint = "jdbc:postgresql://127.0.0.1:$PostgresPort/benchbase_smoke"
$gateIdentity = [ordered]@{
    schema_version = 2
    status = 'verified-before-start'
    expected_server_identity = 'ThemisDB'
    server_source_revision = $checkoutRevision
    server_binary_sha256 = $serverSha
    server_config_sha256 = $configSha
    isolated_data_path = 'server-data'
    isolated_data_was_empty = $true
    loopback_host = '127.0.0.1'
    postgres_port = $PostgresPort
    port_preflight = 'available'
    jdbc_endpoint = $expectedEndpoint
}
$gateIdentity | ConvertTo-Json -Depth 4 | `
    Set-Content -LiteralPath $identityManifest -Encoding utf8

$serverProcess = $null
try {
    $env:THEMIS_HOST = '127.0.0.1'
    $env:THEMIS_DATA_DIR = $serverData
    $env:THEMIS_POSTGRES_WIRE_ENABLED = 'true'
    $env:THEMIS_POSTGRES_WIRE_HOST = '127.0.0.1'
    $env:THEMIS_POSTGRES_WIRE_PORT = [string]$PostgresPort
    $env:THEMIS_POSTGRES_WIRE_ALLOW_INSECURE_TRUST = 'true'
    $env:THEMIS_BENCHBASE_PASSWORD = ''

    $serverProcess = Start-Process `
        -FilePath $ServerBinary `
        -ArgumentList @(
            '--config', $ServerConfig,
            '--host', '127.0.0.1',
            '--data-dir', $serverData
        ) `
        -WorkingDirectory (Split-Path -Parent $ServerBinary) `
        -RedirectStandardOutput $serverStdout `
        -RedirectStandardError $serverStderr `
        -PassThru

    $deadline = [DateTime]::UtcNow.AddSeconds(60)
    $ready = $false
    while ([DateTime]::UtcNow -lt $deadline) {
        if ($serverProcess.HasExited) {
            throw "ThemisDB server exited before the PostgreSQL listener became ready"
        }
        $client = [Net.Sockets.TcpClient]::new()
        try {
            $client.Connect('127.0.0.1', $PostgresPort)
            $ready = $client.Connected
        } catch {
            Start-Sleep -Milliseconds 250
        } finally {
            $client.Dispose()
        }
        if ($ready) {
            break
        }
    }
    if (-not $ready) {
        throw "ThemisDB PostgreSQL listener did not become ready"
    }

    $jdbcUrl = "$expectedEndpoint`?sslmode=prefer&prepareThreshold=1&binaryTransfer=true&binaryTransferEnable=16,20,21,23,25,700,701,1043,1082,1114,1700&connectTimeout=30"
    & python $root\tests\jdbc\run_postgres_jdbc_smoke.py `
        --jdbc-url $jdbcUrl `
        --server-binary $ServerBinary `
        --server-config $ServerConfig `
        --expected-server-sha256 $ExpectedServerSha256 `
        --expected-server-config-sha256 $ExpectedServerConfigSha256 `
        --server-source-revision $ServerSourceRevision `
        --driver-jar $JdbcDriverJar `
        --expected-driver-sha256 $JdbcDriverSha256 `
        --driver-revision $JdbcDriverRevision `
        --username benchbase_smoke `
        --output-dir $jdbcOutput
    if ($LASTEXITCODE -ne 0) {
        throw "Pinned PostgreSQL JDBC smoke failed"
    }
    if ($serverProcess.HasExited) {
        throw "ThemisDB server exited after the JDBC identity/readiness query"
    }

    & python $root\benchmarks\benchbase\run_benchbase.py ycsb `
        --smoke `
        --jdbc-smoke-manifest (Join-Path $jdbcOutput 'jdbc-smoke-manifest.json') `
        --jar $BenchBaseJar `
        --expected-jar-sha256 $BenchBaseSha256 `
        --benchbase-revision $BenchBaseRevision `
        --jdbc-url $jdbcUrl `
        --expected-jdbc-driver-sha256 $JdbcDriverSha256 `
        --jdbc-driver-revision $JdbcDriverRevision `
        --username benchbase_smoke `
        --password-env THEMIS_BENCHBASE_PASSWORD `
        --scale-factor 1 `
        --terminals 1 `
        --measurement-seconds 2 `
        --batch-size 8 `
        --output-dir $benchbaseOutput `
        --overwrite
    if ($LASTEXITCODE -ne 0) {
        throw "Tiny upstream BenchBase YCSB smoke failed"
    }
    $gateIdentity.status = 'passed'
    $gateIdentity.jdbc_identity_verified = $true
    $gateIdentity.benchbase_exit_verified = $true
    $gateIdentity | ConvertTo-Json -Depth 4 | `
        Set-Content -LiteralPath $identityManifest -Encoding utf8
} finally {
    if ($null -ne $serverProcess -and -not $serverProcess.HasExited) {
        Stop-Process -Id $serverProcess.Id
        Wait-Process -Id $serverProcess.Id -Timeout 15
    }
}
