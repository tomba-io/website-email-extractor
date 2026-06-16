#!/usr/bin/env bash
# Pipe through jq to get a clean TSV of just the fields you care about.
set -euo pipefail
. "$(dirname "$0")/_lib.sh"

tomba_get \
  --data-urlencode 'domain=stripe.com' \
  --data-urlencode 'limit=10' \
  | jq -r '.data.emails[] | [.email, .full_name, .position, .verification.status] | @tsv'
