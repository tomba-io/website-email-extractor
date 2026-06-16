#!/usr/bin/env bash
# Narrow to a department: executive, sales, it, finance, hr, marketing,
# support, communication, legal. Great for reaching decision-makers.
set -euo pipefail
. "$(dirname "$0")/_lib.sh"

tomba_get \
  --data-urlencode 'domain=stripe.com' \
  --data-urlencode 'department=executive' \
  --data-urlencode 'limit=10'
