#!/usr/bin/env bash
# Shared helpers for every example script.
# Source this from each example: . "$(dirname "$0")/_lib.sh"

# Walk up from PWD finding the nearest .env, then source its KEY=VALUE pairs.
# Existing env vars always win (.env never overrides what's already exported).
load_dotenv() {
  local d="$PWD"
  while [[ "$d" != "/" ]]; do
    if [[ -f "$d/.env" ]]; then
      set -a
      # shellcheck disable=SC1091
      . "$d/.env"
      set +a
      return 0
    fi
    d="$(dirname "$d")"
  done
  return 1
}

load_dotenv || true

: "${TOMBA_KEY:?TOMBA_KEY missing — set it in your env or a .env file. Get a free key at https://app.tomba.io/auth/register}"
: "${TOMBA_SECRET:?TOMBA_SECRET missing — set it in your env or a .env file. Get a free key at https://app.tomba.io/auth/register}"

API="https://api.tomba.io/v1/domain-search"

# tomba_get <curl --data-urlencode args...> — GET /domain-search with auth headers.
tomba_get() {
  curl -sG "$API" \
    -H "X-Tomba-Key: $TOMBA_KEY" \
    -H "X-Tomba-Secret: $TOMBA_SECRET" \
    -H "Accept: application/json" \
    --max-time 30 \
    "$@"
}
