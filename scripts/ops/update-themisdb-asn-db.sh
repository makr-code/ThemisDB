#!/usr/bin/env bash
set -euo pipefail

release="$(date -u +%Y-%m)"
target_dir="/var/www/vhosts/themisdb.org/private/geoip"
target="${target_dir}/dbip-asn-lite.mmdb"
url="https://download.db-ip.com/free/dbip-asn-lite-${release}.mmdb.gz"
archive="$(mktemp "${target_dir}/dbip-asn-lite.XXXXXX.mmdb.gz")"
database="${archive}.mmdb"
trap 'rm -f "$archive" "$database"' EXIT

install -d -o themisdb.org_fv1qofprz9 -g psacln -m 700 "$target_dir"
curl --fail --silent --show-error --retry 3 --connect-timeout 15 \
    "$url" --output "$archive"
gzip --test "$archive"
gzip --decompress --stdout "$archive" > "$database"

php -r '$reader = new MaxMind\Db\Reader($argv[1]); $record = $reader->get("8.8.8.8"); $reader->close(); if (!is_array($record)) { exit(1); }' "$database"
chown themisdb.org_fv1qofprz9:psacln "$database"
chmod 600 "$database"
mv -f "$database" "$target"

printf 'DB-IP ASN Lite %s installed at %s\n' "$release" "$target"
