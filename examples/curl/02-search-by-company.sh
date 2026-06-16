#!/usr/bin/env bash
# Don't know the domain? Search by company NAME instead with `company=`.
set -euo pipefail
. "$(dirname "$0")/_lib.sh"

tomba_get \
  --data-urlencode 'company=Tomba' \
  --data-urlencode 'limit=10'
