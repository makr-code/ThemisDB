---
Author: "ThemisDB Team"
Created: "2026-04-17"
Last Updated: "2026-12-18"
Status: active
AI_Used: true
AI_Models: "MAI Code 2"
AI_Contributor: "GitHub Copilot"
Human_Review: false
Human_Author: "ThemisDB Team"
---

# ThemisDB Telemetry API

This directory contains the PHP receiver and administration endpoints for
anonymous ThemisDB hardware telemetry.

## Files

| File | Purpose |
|---|---|
| `telemetry.php` | Public `POST` receiver for validated telemetry snapshots |
| `telemetry_database.php` | Private configuration loading, PDO connection, and schema migration |
| `setup.php` | Idempotent schema initialization and migration |
| `admin_api.php` | Authenticated status, list, CRUD, export, and statistics API |
| `admin.php` | Browser-based administrative UI |
| `telemetry_config.example.php` | Secret-free template for the Plesk configuration |
| `../scripts/ops/update-themisdb-asn-db.sh` | Monthly DB-IP ASN Lite MMDB updater |

The production configuration is not stored in this repository. Copy the
template to `private/telemetry_config.php`, outside the web document root. The
file must return a PHP array containing `db_host`, `db_name`, `db_user`,
`db_password`, and `setup_token`; `db_port` is optional. Set
`trust_proxy_geo_headers` only when the domain is always reached through a
trusted CDN that supplies Cloudflare or CloudFront country/ASN headers.

## Receiver contract

Send telemetry to:

```text
POST https://api.themisdb.org/telemetry.php
Content-Type: application/json
```

Required fields:

| Field | Type | Validation |
|---|---|---|
| `instance_id` | string | UUID v4 |
| `themis_version` | string | Semantic version |
| `timestamp_utc` | integer | Unix epoch between `1000000000` and `9999999999` |

Optional hardware fields are `cpu_model`, `cpu_cores`, `total_ram_mb`,
`os_family`, and `cpu_arch`. Build fields are `build_channel`, `build_id`, and
`build_verified`. Optional performance metrics are nested under `performance`.
The server accepts a maximum body size of 16 KiB. It does not persist the
requesting source address.

Successful persistence returns HTTP `202`. Invalid JSON, fields, content type,
method, or oversized payloads return HTTP `400`, `405`, `413`, `415`, or `422`.
Database or configuration failures return HTTP `503`; a `202` response is sent
only after the insert succeeds.

## Data model

The `hardware_telemetry` table uses InnoDB and `utf8mb4`:

| Column | Database type | Meaning |
|---|---|---|
| `id` | `BIGINT UNSIGNED` | Auto-increment primary key |
| `received_at` | `BIGINT UNSIGNED` | Server receipt time, Unix epoch |
| `instance_id` | `VARCHAR(128)` | Run-scoped UUID |
| `themis_version` | `VARCHAR(64)` | ThemisDB version |
| `timestamp_utc` | `BIGINT UNSIGNED` | Client timestamp |
| `cpu_model` | `VARCHAR(512)` nullable | CPU description |
| `cpu_cores` | `INT UNSIGNED` nullable | Logical core count |
| `total_ram_mb` | `BIGINT UNSIGNED` nullable | RAM bucket in MiB |
| `os_family` | `VARCHAR(512)` nullable | Operating-system family |
| `cpu_arch` | `VARCHAR(512)` nullable | CPU architecture |
| `timezone_bucket` | `VARCHAR(16)` nullable | Coarse UTC offset such as `UTC+01`; no zone or city name |
| `country_code` | `CHAR(2)` nullable | ISO country code derived locally by GeoIP |
| `region_bucket` | `VARCHAR(8)` nullable | Broad region such as `EU`, `NA`, or `APAC` |
| `network_provider` | `VARCHAR(128)` nullable | Coarse ASN/provider label |
| `location_source` | `VARCHAR(16)` nullable | `local_geoip`, `server_geoip`, `trusted_proxy`, `timezone`, or `unknown` |
| `build_channel` | `VARCHAR(16)` | `official` or `community` |
| `build_id` | `VARCHAR(64)` | Short build identifier or `unknown` |
| `build_verified` | `TINYINT(1)` | Build-signature verification flag |
| `perf_*` | numeric columns, nullable | Optional bucketed performance metrics |

Indexes cover `received_at`, ThemisDB version, OS/architecture prefixes, and
build channel/verification, country/region, and provider. `setup.php` creates
the table and idempotently adds missing supported columns and indexes.

## Initialization

After uploading the four PHP endpoints to the document root, initialize the
schema with the configured setup token:

```powershell
curl.exe --fail-with-body `
  --header "X-Admin-Token: <setup-token>" `
  https://api.themisdb.org/setup.php
```

Alternatively, `admin_api.php?action=setup` accepts a `POST` with the same
header. Never put the token in a URL or commit it to the repository.

## Authenticated retrieval

`admin_api.php` requires the `X-Admin-Token` header. Supported read operations:

| Request | Purpose |
|---|---|
| `GET ?action=status` | Database name, connectivity, table state, count, and latest receipt time |
| `GET ?action=list&limit=25&offset=0` | Page records in newest-first order |
| `GET ?action=get&id=1` | Read one record by database ID |
| `GET ?action=stats` | OS, version, build-channel, performance, country/region, and network-provider aggregates |
| `GET ?action=export_json&limit=10000` | Download filtered JSON |
| `GET ?action=export_csv&limit=10000` | Download filtered CSV |

List and export support `themis_version`, `os_family`, `cpu_arch`, and
`build_channel` filters. For example:

```powershell
curl.exe --fail-with-body `
  --header "X-Admin-Token: <setup-token>" `
  "https://api.themisdb.org/admin_api.php?action=list&themis_version=2.4.5&limit=25"
```

Administrative mutations also exist:

- `POST ?action=setup` initializes the schema.
- `POST ?action=create` inserts a JSON record.
- `PATCH ?action=update&id=<id>` updates explicitly allowed fields.
- `DELETE ?action=delete&id=<id>` deletes one record.

Database or configuration errors return HTTP `503`. Missing or invalid
administrative authentication returns HTTP `403`.

## Coarse location and provider attribution

The receiver never returns or stores the source IP address. It first tries a
locally installed GeoIP/ASN PHP extension or server-owned `GEOIP_*` variables
and derives only country, broad region, and a provider allowlist label plus ASN.
On Debian, the bundled `geoiplookup` country databases are used as a local
fallback through `proc_open` with an argument-array command; no shell command is
constructed and no network request is made. In Plesk deployments with
`open_basedir`, the fixed GeoIP lookup binaries are copied into the private
`bin` directory and executed only from that non-public location.
Provider attribution uses a local `dbip-asn-lite.mmdb` in `private/geoip`.
The database is published monthly by DB-IP under CC BY 4.0; pages that use the
results must link to <https://db-ip.com>. The updater validates the gzip stream
and opens the database through the local MaxMind reader before an atomic replace.
When the local country lookup does not provide a continent, a static ISO
country-code table derives one of `AF`, `EU`, `NA`, `SA`, `OCE`, or `APAC`.
Unknown organization text is reduced to the ASN only. As an explicit
alternative, deployments behind a verified CDN may set
`trust_proxy_geo_headers=true` in the private config. No client-supplied IP or
provider field is trusted by the public endpoint.

The client sends only a UTC-offset bucket, for example `UTC` or `UTC+05:30`.
The receiver marks `location_source=timezone` when neither local GeoIP nor
trusted proxy metadata is available. Timezone-derived data is a fallback, not a
claim of physical location: UTC, VPN, NAT, mobile routing, and cloud images
can all be ambiguous.

## Verification

An end-to-end check must query the database after a receiver `202`; HTTP success
alone is insufficient. Use a unique UUID, send a valid snapshot, then query
`action=list` and match the exact `instance_id`. Remove synthetic test rows when
the check is complete.

## Security and operations

- Keep `private/telemetry_config.php` outside `httpdocs` and readable only by
  the subscription owner.
- Use a dedicated Plesk database user with access only to the telemetry database.
- Rotate `setup_token` if it appears in chat, logs, URLs, tickets, or source
  control.
- Use HTTPS for setup, administration, and telemetry requests.
- Treat exports and statistics as operational data; the public endpoint does
  not expose administrative reads.
- Review Plesk/PHP error logs after HTTP `503`; the response intentionally does
  not expose database details.

The source-of-truth contracts are
[`telemetry.php`](telemetry.php),
[`telemetry_database.php`](telemetry_database.php), and
[`admin_api.php`](admin_api.php). Client lifecycle and configuration are
documented in [`../src/updates/OPERATIONS.md`](../src/updates/OPERATIONS.md).
