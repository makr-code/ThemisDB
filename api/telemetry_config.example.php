<?php
declare(strict_types=1);

// Copy to the Plesk private directory as telemetry_config.php and replace
// every placeholder there. Never commit the populated config file.
return [
    'db_host' => 'replace-with-plesk-database-host',
    'db_name' => 'replace-with-plesk-database-name',
    'db_user' => 'replace-with-plesk-database-user',
    'db_password' => 'replace-with-plesk-database-password',
    'db_port' => 3306,
    'setup_token' => 'replace-with-a-separate-long-random-token',
    // Enable only when the domain is always reached through a trusted CDN/proxy
    // that supplies Cloudflare or CloudFront country/ASN headers.
    'trust_proxy_geo_headers' => false,
];
