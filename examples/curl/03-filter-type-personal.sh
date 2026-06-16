#!/usr/bin/env bash
# `type=personal` returns only people's addresses (no info@, sales@ …).
# Use `type=generic` for the role/department inboxes instead.
set -euo pipefail
. "$(dirname "$0")/_lib.sh"

tomba_get \
  --data-urlencode 'domain=stripe.com' \
  --data-urlencode 'type=personal' \
  --data-urlencode 'limit=10'
