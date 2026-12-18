<?php
declare(strict_types=1);

/**
 * Initialise the telemetry table and indexes in the configured MySQL/MariaDB
 * database. CLI calls do not require an admin token; HTTP calls do.
 */
require_once __DIR__ . '/telemetry_database.php';

$isCli = PHP_SAPI === 'cli';
if (!$isCli) {
    header('Content-Type: text/plain; charset=utf-8');
    try {
        $expectedToken = telemetrySetupToken();
    } catch (RuntimeException $e) {
        error_log('[ThemisDB Telemetry Setup] Configuration is unavailable');
        $expectedToken = null;
    }
    if ($expectedToken === null) {
        http_response_code(503);
        echo "ERROR: Setup endpoint is not configured\n";
        exit;
    }

    $providedToken = $_SERVER['HTTP_X_ADMIN_TOKEN'] ?? ($_GET['token'] ?? '');
    if (!is_string($providedToken) || !hash_equals($expectedToken, $providedToken)) {
        http_response_code(403);
        echo "ERROR: Forbidden\n";
        exit;
    }
}

function out(string $message): void
{
    if (PHP_SAPI === 'cli') {
        echo $message . PHP_EOL;
        return;
    }
    echo $message . "\n";
}

function fail(string $message): never
{
    if (PHP_SAPI === 'cli') {
        fwrite(STDERR, 'ERROR: ' . $message . PHP_EOL);
        exit(1);
    }

    http_response_code(500);
    echo 'ERROR: ' . $message . "\n";
    exit;
}

out('Connecting to configured MySQL/MariaDB database...');

try {
    $pdo = telemetryPdo();
    $result = ensureTelemetrySchema($pdo);
    $databaseName = $pdo->query('SELECT DATABASE()')->fetchColumn();
    $tableExists = telemetryTableExists($pdo);
} catch (PDOException | RuntimeException $e) {
    error_log('[ThemisDB Telemetry Setup] Schema initialization failed: ' . $e->getMessage());
    fail('Could not initialize the telemetry database. Verify the Plesk database settings and PHP error log.');
}

if (!$tableExists) {
    fail('Table hardware_telemetry was not created successfully.');
}

out('Schema ready in database: ' . (string)$databaseName);
out('Migrated columns: ' . implode(', ', $result['migrated_columns']));
out('Created indexes: ' . implode(', ', $result['created_indexes']));
out('Setup complete.');
