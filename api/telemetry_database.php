<?php
declare(strict_types=1);

const TELEMETRY_TABLE = 'hardware_telemetry';
const TELEMETRY_CONFIG_PATH = __DIR__ . '/../private/telemetry_config.php';

function telemetryConfig(): array
{
    static $config = null;
    if (is_array($config)) {
        return $config;
    }
    if (!is_file(TELEMETRY_CONFIG_PATH) || !is_readable(TELEMETRY_CONFIG_PATH)) {
        throw new RuntimeException('Telemetry configuration file is missing or unreadable');
    }

    try {
        $loaded = require TELEMETRY_CONFIG_PATH;
    } catch (ParseError $e) {
        throw new RuntimeException('Telemetry configuration file is invalid', 0, $e);
    }
    if (!is_array($loaded)) {
        throw new RuntimeException('Telemetry configuration file must return an array');
    }

    $config = $loaded;
    return $config;
}

function telemetrySetupToken(): ?string
{
    $token = telemetryConfig()['setup_token'] ?? null;
    return is_string($token) && $token !== '' ? $token : null;
}

/**
 * Resolve only coarse network attribution from the request source address.
 *
 * The full address remains local to this function and is never returned or
 * persisted. Location enrichment is fail-closed when no local GeoIP source is
 * installed. Proxy headers are accepted only after explicit private config
 * opt-in for a deployment known to be behind that trusted proxy.
 *
 * @return array{country_code:?string,region_bucket:?string,network_provider:?string,source:string}
 */
function telemetryCoarseNetworkLocation(): array
{
    $unknown = [
        'country_code' => null,
        'region_bucket' => null,
        'network_provider' => null,
        'source' => 'unknown',
    ];

    $address = $_SERVER['REMOTE_ADDR'] ?? null;
    if (is_string($address) && filter_var($address, FILTER_VALIDATE_IP) !== false) {
        $country = null;
        $continent = null;
        $provider = null;

        if (function_exists('geoip_country_code_by_name')) {
            $country = @geoip_country_code_by_name($address);
        }
        if (function_exists('geoip_continent_code_by_name')) {
            $continent = @geoip_continent_code_by_name($address);
        }
        if (function_exists('geoip_org_by_name')) {
            $provider = @geoip_org_by_name($address);
        }

        if (is_string($country) || is_string($provider) || is_string($continent)) {
            $normalized = normalizeCoarseLocation($country, $continent, $provider);
            if ($normalized['country_code'] !== null
                || $normalized['region_bucket'] !== null
                || $normalized['network_provider'] !== null) {
                $normalized['source'] = 'local_geoip';
                return $normalized;
            }
        }

        $localCountry = telemetryLookupCountryLocally($address);
        $localProvider = telemetryLookupAsnLocally($address);
        if ($localCountry !== null || $localProvider !== null) {
            $normalized = normalizeCoarseLocation($localCountry, null, $localProvider);
            $normalized['source'] = 'local_geoip';
            return $normalized;
        }
    }

    $serverCountry = $_SERVER['GEOIP_COUNTRY_CODE'] ?? null;
    $serverContinent = $_SERVER['GEOIP_CONTINENT_CODE'] ?? null;
    $serverProvider = $_SERVER['GEOIP_ORGANIZATION']
        ?? $_SERVER['GEOIP_ASNUM']
        ?? null;
    if (is_string($serverCountry) || is_string($serverProvider) || is_string($serverContinent)) {
        $normalized = normalizeCoarseLocation(
            $serverCountry,
            $serverContinent,
            $serverProvider
        );
        if ($normalized['country_code'] !== null
            || $normalized['region_bucket'] !== null
            || $normalized['network_provider'] !== null) {
            $normalized['source'] = 'server_geoip';
            return $normalized;
        }
    }

    $config = telemetryConfig();
    if (($config['trust_proxy_geo_headers'] ?? false) !== true) {
        return $unknown;
    }

    $country = $_SERVER['HTTP_CF_IPCOUNTRY']
        ?? $_SERVER['HTTP_CLOUDFRONT_VIEWER_COUNTRY']
        ?? null;
    $asn = $_SERVER['HTTP_CF_ASN']
        ?? $_SERVER['HTTP_CLOUDFRONT_VIEWER_ASN']
        ?? null;
    $provider = null;
    if (is_string($asn) && preg_match('/^\d{1,10}$/', $asn)) {
        $provider = 'AS' . $asn;
    }

    if (is_string($country) || $provider !== null) {
        $normalized = normalizeCoarseLocation($country, null, $provider);
        if ($normalized['country_code'] !== null || $normalized['network_provider'] !== null) {
            $normalized['source'] = 'trusted_proxy';
            return $normalized;
        }
    }

    return $unknown;
}

/**
 * Query the local Debian GeoIP country databases without a shell.
 *
 * @return ?string ISO 3166-1 alpha-2 country code
 */
function telemetryLookupCountryLocally(string $address): ?string
{
    if (!function_exists('proc_open')) {
        return null;
    }

    $privateBinary = filter_var($address, FILTER_VALIDATE_IP, FILTER_FLAG_IPV6)
        ? __DIR__ . '/../private/bin/geoiplookup6'
        : __DIR__ . '/../private/bin/geoiplookup';
    $systemBinary = filter_var($address, FILTER_VALIDATE_IP, FILTER_FLAG_IPV6)
        ? '/usr/bin/geoiplookup6'
        : '/usr/bin/geoiplookup';
    $binary = is_executable($privateBinary) ? $privateBinary : $systemBinary;
    if (!is_file($binary) || !is_executable($binary)) {
        return null;
    }

    $pipes = [];
    $process = @proc_open(
        [$binary, $address],
        [
            0 => ['pipe', 'r'],
            1 => ['pipe', 'w'],
            2 => ['pipe', 'w'],
        ],
        $pipes
    );
    if (!is_resource($process)) {
        return null;
    }

    fclose($pipes[0]);
    $output = stream_get_contents($pipes[1]);
    fclose($pipes[1]);
    $stderr = stream_get_contents($pipes[2]);
    fclose($pipes[2]);
    unset($stderr);
    $exitCode = proc_close($process);
    if ($exitCode !== 0 || !is_string($output)) {
        return null;
    }

    return preg_match('/GeoIP Country(?: V6)? Edition:\s+([A-Z]{2}),/i', $output, $match)
        ? strtoupper($match[1])
        : null;
}

/**
 * Resolve a coarse ASN/provider label from the local DB-IP ASN Lite database.
 *
 * @return ?string
 */
function telemetryLookupAsnLocally(string $address): ?string
{
    $database = __DIR__ . '/../private/geoip/dbip-asn-lite.mmdb';
    if (!is_file($database)
        || !is_readable($database)
        || !class_exists('MaxMind\\Db\\Reader')) {
        return null;
    }

    try {
        $reader = new \MaxMind\Db\Reader($database);
        $record = $reader->get($address);
        $reader->close();
    } catch (Throwable) {
        return null;
    }
    if (!is_array($record)) {
        return null;
    }

    $asn = $record['autonomous_system_number'] ?? null;
    $organization = $record['autonomous_system_organization'] ?? null;
    if (!is_int($asn) && !(is_string($asn) && ctype_digit($asn))) {
        return null;
    }

    $value = 'AS' . (string)$asn;
    if (is_string($organization) && trim($organization) !== '') {
        $value .= ' ' . substr(trim($organization), 0, 96);
    }
    return normalizeNetworkProvider($value);
}

/**
 * @param mixed $country
 * @param mixed $continent
 * @param mixed $provider
 * @return array{country_code:?string,region_bucket:?string,network_provider:?string,source:string}
 */
function normalizeCoarseLocation(mixed $country, mixed $continent, mixed $provider): array
{
    $countryCode = is_string($country) ? strtoupper(trim($country)) : null;
    if ($countryCode !== null && !preg_match('/^[A-Z]{2}$/', $countryCode)) {
        $countryCode = null;
    }

    $continentCode = is_string($continent) ? strtoupper(trim($continent)) : null;
    $region = match ($continentCode) {
        'AF' => 'AF',
        'AS' => 'APAC',
        'EU' => 'EU',
        'NA' => 'NA',
        'OC' => 'OCE',
        'SA' => 'SA',
        default => null,
    };
    if ($region === null && $countryCode !== null) {
        $region = telemetryRegionForCountry($countryCode);
    }

    $providerName = normalizeNetworkProvider($provider);

    return [
        'country_code' => $countryCode,
        'region_bucket' => $region,
        'network_provider' => $providerName,
        'source' => 'unknown',
    ];
}

/**
 * Map an ISO country code to a deliberately broad aggregate region.
 *
 * This is used only when local GeoIP supplies a country but no continent.
 *
 * @return ?string
 */
function telemetryRegionForCountry(string $country): ?string
{
    $regions = [
        'AF' => 'DZ,AO,BJ,BW,BF,BI,CV,CM,CF,TD,KM,CG,CD,CI,DJ,EG,GQ,ER,SZ,ET,GA,GM,GH,GN,GW,KE,LS,LR,LY,MG,MW,ML,MR,MU,MA,MZ,NA,NE,NG,RW,ST,SN,SC,SL,SO,ZA,SS,SD,TZ,TG,TN,UG,ZM,ZW,EH',
        'EU' => 'AL,AD,AT,BY,BE,BA,BG,HR,CY,CZ,DK,EE,FI,FR,DE,GR,HU,IS,IE,IT,XK,LV,LI,LT,LU,MT,MD,MC,ME,NL,MK,NO,PL,PT,RO,RU,SM,RS,SK,SI,ES,SE,CH,TR,UA,GB,VA',
        'NA' => 'BM,CA,GL,MX,PM,US',
        'SA' => 'AR,BO,BR,CL,CO,EC,FK,GF,GY,PY,PE,SR,UY,VE',
        'OCE' => 'AU,FJ,KI,MH,FM,NR,NZ,PW,PG,WS,SB,TO,TV,VU,NC,NF,PF,GU,AS,CK,MP,WF',
        'APAC' => 'AF,AM,AZ,BH,BD,BT,BN,KH,CN,GE,HK,IN,ID,IR,IQ,IL,JP,JO,KZ,KP,KR,KW,KG,LA,LB,MY,MV,MN,MM,NP,OM,PK,PS,PH,QA,SA,SG,LK,SY,TW,TJ,TH,TL,TM,AE,UZ,VN,YE',
    ];

    foreach ($regions as $region => $countries) {
        if (in_array($country, explode(',', $countries), true)) {
            return $region;
        }
    }
    return null;
}

/**
 * Reduce ASN organization text to a provider category or bare ASN.
 *
 * @return ?string
 */
function normalizeNetworkProvider(mixed $provider): ?string
{
    if (!is_string($provider)) {
        return null;
    }

    $candidate = preg_replace('/\s+/', ' ', trim($provider));
    $candidate = is_string($candidate) ? $candidate : '';
    if ($candidate === '') {
        return null;
    }

    $asn = null;
    if (preg_match('/\bAS(\d{1,10})\b/i', $candidate, $match)) {
        $asn = 'AS' . $match[1];
    }

    $providerLabels = [
        '/\bamazon\b|\baws\b/i' => 'Amazon AWS',
        '/\bmicrosoft\b|\bazure\b/i' => 'Microsoft Azure',
        '/\bgoogle\b|\bgcp\b/i' => 'Google Cloud',
        '/\bcloudflare\b/i' => 'Cloudflare',
        '/\bhetzner\b/i' => 'Hetzner',
        '/\bovh\b/i' => 'OVHcloud',
        '/\bdigitalocean\b/i' => 'DigitalOcean',
        '/\bionos\b/i' => 'IONOS',
        '/\boracle\b/i' => 'Oracle Cloud',
        '/\blinode\b|\bakamai\b/i' => 'Akamai/Linode',
        '/\bvultr\b/i' => 'Vultr',
        '/\bscaleway\b/i' => 'Scaleway',
        '/\bfastly\b/i' => 'Fastly',
    ];

    foreach ($providerLabels as $pattern => $label) {
        if (preg_match($pattern, $candidate)) {
            return $asn !== null ? $label . ' (' . $asn . ')' : $label;
        }
    }

    return $asn;
}

function telemetryPdo(): PDO
{
    if (!class_exists(PDO::class)) {
        throw new RuntimeException('PDO extension is not available');
    }
    if (!in_array('mysql', PDO::getAvailableDrivers(), true)) {
        throw new RuntimeException('PDO MySQL driver is not available');
    }

    $config = telemetryConfig();
    $host = $config['db_host'] ?? null;
    $database = $config['db_name'] ?? null;
    $username = $config['db_user'] ?? null;
    $password = $config['db_password'] ?? null;
    if (!is_string($host) || $host === '' || !is_string($database) || $database === ''
        || !is_string($username) || $username === '' || !is_string($password) || $password === '') {
        throw new RuntimeException('Telemetry database configuration is incomplete');
    }

    $dsn = 'mysql:host=' . $host . ';dbname=' . $database . ';charset=utf8mb4';
    $port = $config['db_port'] ?? null;
    if ($port !== null) {
        if ((!is_int($port) && (!is_string($port) || !ctype_digit($port)))
            || (int)$port < 1 || (int)$port > 65535) {
            throw new RuntimeException('Telemetry database port must be between 1 and 65535');
        }
        $dsn .= ';port=' . (int)$port;
    }

    $pdo = new PDO($dsn, $username, $password, [
        PDO::ATTR_ERRMODE => PDO::ERRMODE_EXCEPTION,
        PDO::ATTR_DEFAULT_FETCH_MODE => PDO::FETCH_ASSOC,
        PDO::ATTR_EMULATE_PREPARES => false,
    ]);
    $databaseName = $pdo->query('SELECT DATABASE()')->fetchColumn();
    if (!is_string($databaseName) || $databaseName === '') {
        throw new RuntimeException('Telemetry database DSN must select a database');
    }

    return $pdo;
}

function ensureTelemetrySchema(PDO $pdo): array
{
    $pdo->exec(
        <<<'SQL'
        CREATE TABLE IF NOT EXISTS hardware_telemetry (
            id             BIGINT UNSIGNED NOT NULL AUTO_INCREMENT PRIMARY KEY,
            received_at    BIGINT UNSIGNED NOT NULL,
            instance_id    VARCHAR(128) NOT NULL,
            themis_version VARCHAR(64) NOT NULL,
            timestamp_utc  BIGINT UNSIGNED NOT NULL,
            cpu_model      VARCHAR(512) NULL,
            cpu_cores      INT UNSIGNED NULL,
            total_ram_mb   BIGINT UNSIGNED NULL,
            os_family      VARCHAR(512) NULL,
            cpu_arch       VARCHAR(512) NULL,
            timezone_bucket VARCHAR(16) NULL,
            country_code   CHAR(2) NULL,
            region_bucket  VARCHAR(8) NULL,
            network_provider VARCHAR(128) NULL,
            location_source VARCHAR(16) NULL,
            build_channel  VARCHAR(16) NOT NULL DEFAULT 'community',
            build_id       VARCHAR(64) NOT NULL DEFAULT 'unknown',
            build_verified TINYINT(1) NOT NULL DEFAULT 0,
            perf_avg_query_latency_us      BIGINT UNSIGNED NULL,
            perf_p99_query_latency_us      BIGINT UNSIGNED NULL,
            perf_queries_per_second_bucket BIGINT UNSIGNED NULL,
            perf_cache_hit_rate_pct        BIGINT UNSIGNED NULL,
            perf_process_rss_mb_bucket     BIGINT UNSIGNED NULL,
            perf_uptime_seconds            BIGINT UNSIGNED NULL,
            perf_active_connections_bucket BIGINT UNSIGNED NULL,
            perf_db_size_mb_bucket         BIGINT UNSIGNED NULL
        ) ENGINE=InnoDB DEFAULT CHARACTER SET=utf8mb4 COLLATE=utf8mb4_unicode_ci
        SQL
    );

    $columns = [
        'timezone_bucket'               => 'VARCHAR(16) NULL',
        'country_code'                  => 'CHAR(2) NULL',
        'region_bucket'                 => 'VARCHAR(8) NULL',
        'network_provider'              => 'VARCHAR(128) NULL',
        'location_source'               => 'VARCHAR(16) NULL',
        'build_channel'                  => "VARCHAR(16) NOT NULL DEFAULT 'community'",
        'build_id'                       => "VARCHAR(64) NOT NULL DEFAULT 'unknown'",
        'build_verified'                 => 'TINYINT(1) NOT NULL DEFAULT 0',
        'perf_avg_query_latency_us'      => 'BIGINT UNSIGNED NULL',
        'perf_p99_query_latency_us'      => 'BIGINT UNSIGNED NULL',
        'perf_queries_per_second_bucket' => 'BIGINT UNSIGNED NULL',
        'perf_cache_hit_rate_pct'        => 'BIGINT UNSIGNED NULL',
        'perf_process_rss_mb_bucket'     => 'BIGINT UNSIGNED NULL',
        'perf_uptime_seconds'            => 'BIGINT UNSIGNED NULL',
        'perf_active_connections_bucket' => 'BIGINT UNSIGNED NULL',
        'perf_db_size_mb_bucket'         => 'BIGINT UNSIGNED NULL',
    ];

    $existingColumns = $pdo->query('SHOW COLUMNS FROM hardware_telemetry')->fetchAll(PDO::FETCH_COLUMN);
    $migratedColumns = [];
    foreach ($columns as $name => $definition) {
        if (!in_array($name, $existingColumns, true)) {
            $pdo->exec("ALTER TABLE hardware_telemetry ADD COLUMN {$name} {$definition}");
            $migratedColumns[] = $name;
        }
    }

    $indexes = [
        'idx_ht_received_at' => 'received_at',
        'idx_ht_themis_version' => 'themis_version',
        'idx_ht_os_arch' => 'os_family(64), cpu_arch(64)',
        'idx_ht_build_channel' => 'build_channel, build_verified',
        'idx_ht_country_region' => 'country_code, region_bucket',
        'idx_ht_network_provider' => 'network_provider(64)',
    ];
    $indexExists = $pdo->prepare(
        'SELECT COUNT(*) FROM information_schema.statistics
         WHERE table_schema = DATABASE() AND table_name = :table_name AND index_name = :index_name'
    );
    $createdIndexes = [];
    foreach ($indexes as $name => $columnsSql) {
        $indexExists->execute([':table_name' => TELEMETRY_TABLE, ':index_name' => $name]);
        if ((int)$indexExists->fetchColumn() === 0) {
            $pdo->exec("CREATE INDEX {$name} ON " . TELEMETRY_TABLE . " ({$columnsSql})");
            $createdIndexes[] = $name;
        }
    }

    $missingRegion = $pdo->query(
        'SELECT DISTINCT country_code FROM hardware_telemetry
         WHERE country_code IS NOT NULL AND region_bucket IS NULL'
    )->fetchAll(PDO::FETCH_COLUMN);
    if ($missingRegion !== []) {
        $updateRegion = $pdo->prepare(
            'UPDATE hardware_telemetry
             SET region_bucket = :region
             WHERE country_code = :country AND region_bucket IS NULL'
        );
        foreach ($missingRegion as $countryCode) {
            if (!is_string($countryCode)) {
                continue;
            }
            $region = telemetryRegionForCountry($countryCode);
            if ($region === null) {
                continue;
            }
            $updateRegion->execute([
                ':region' => $region,
                ':country' => $countryCode,
            ]);
        }
    }

    return ['migrated_columns' => $migratedColumns, 'created_indexes' => $createdIndexes];
}

function telemetryTableExists(PDO $pdo): bool
{
    $stmt = $pdo->prepare(
        'SELECT COUNT(*) FROM information_schema.tables
         WHERE table_schema = DATABASE() AND table_name = :table_name'
    );
    $stmt->execute([':table_name' => TELEMETRY_TABLE]);
    return (int)$stmt->fetchColumn() > 0;
}
