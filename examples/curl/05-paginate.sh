#!/usr/bin/env bash
# Page through large companies. Valid page sizes: 5, 10, 50, 100.
# `meta.total` and `meta.total_pages` tell you how far you can go.
set -euo pipefail
. "$(dirname "$0")/_lib.sh"

tomba_get \
  --data-urlencode 'domain=stripe.com' \
  --data-urlencode 'limit=50' \
  --data-urlencode 'page=2'
