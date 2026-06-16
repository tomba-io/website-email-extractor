#!/usr/bin/env bash
# Extract emails behind a domain — the core call. Returns the organization
# block plus an `emails` array (name, position, department, verification …).
set -euo pipefail
. "$(dirname "$0")/_lib.sh"

tomba_get \
  --data-urlencode 'domain=stripe.com' \
  --data-urlencode 'limit=10'
