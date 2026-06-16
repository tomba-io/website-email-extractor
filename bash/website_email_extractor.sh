#!/usr/bin/env bash
# Website Email Extractor — Bash (curl + jq, the classic two-tool pipeline).
# Extracts every public email behind a website, domain, or company via the
# Tomba Domain Search API (https://tomba.io/domain-search).
#
#   ./website_email_extractor.sh stripe.com
#   ./website_email_extractor.sh --company "Stripe" --limit 50
#   ./website_email_extractor.sh stripe.com --type personal --department executive --csv
#   cat ../examples/domains.txt | ./website_email_extractor.sh
set -euo pipefail

API="https://api.tomba.io/v1/domain-search"
UA="website-email-extractor/0.1.0 (+https://github.com/tomba-io)"

# .env autoload: walk up from PWD, source the nearest .env; exported vars win.
load_dotenv() {
  local d="$PWD"
  while [[ "$d" != "/" ]]; do
    if [[ -f "$d/.env" ]]; then
      set -a; . "$d/.env"; set +a; return 0
    fi
    d="$(dirname "$d")"
  done
  [[ -f "/.env" ]] && { set -a; . "/.env"; set +a; }
  return 0
}

usage() {
  cat >&2 <<'TXT'
usage: website_email_extractor.sh <domain|website> [...]   (or --company <name>, or pipe domains on stdin)

Extract every public email behind a website, domain, or company.
Powered by the Tomba Domain Search API — https://tomba.io/domain-search

flags:
  --company            treat targets as company names, not domains
  --type T             personal | generic | all (default all)
  --department D       executive, sales, it, finance, …
  --country C          ISO country code (US, GB, …)
  --limit N            5 | 10 | 50 | 100 (default 10)
  --page N             page number (default 1)
  --json | --csv       output format (default json)

env: TOMBA_KEY, TOMBA_SECRET   (free key: https://app.tomba.io/auth/register)
TXT
}

snap_limit() {
  local n="$1"
  for v in 5 10 50 100; do [[ "$n" -le "$v" ]] && { echo "$v"; return; }; done
  echo 100
}

normalize_domain() {
  local s="$1"
  s="${s#*://}"          # strip scheme
  s="${s%%/*}"           # strip path
  s="${s,,}"             # lowercase
  s="${s#www.}"          # strip www.
  printf '%s' "$s"
}

# jq: reshape one API payload into our result object. $q = query label.
JQ_SHAPE='
  (.data // {}) as $d | ($d.organization // {}) as $o | (.meta // {}) as $m |
  {
    query: $q,
    organization: {
      name: $o.organization, website_url: $o.website_url, description: $o.description,
      industries: $o.industries, company_size: $o.company_size, company_type: $o.company_type,
      founded: $o.founded, location: $o.location,
      country: ($o.location.country // null), phone_number: $o.phone_number,
      email_pattern: $o.pattern, social_links: $o.social_links, revenue: $o.revenue,
      accept_all: $o.accept_all, webmail: $o.webmail
    },
    emails: [ ($d.emails // [])[] | {
      email, first_name, last_name, full_name, position, department, seniority, type, score,
      verification_status: (.verification.status // null),
      linkedin, twitter, phone_number, country, gender,
      sources_count: ((.sources // []) | length)
    } ],
    meta: { total: $m.total, page: $m.current, page_size: $m.pageSize, total_pages: $m.total_pages }
  }'

main() {
  load_dotenv
  local company=0 etype="all" dept="" country="" limit=10 page=1 fmt="json"
  local -a targets=()
  while [[ $# -gt 0 ]]; do
    case "$1" in
      --company) company=1 ;;
      --type) etype="$2"; shift ;;
      --department) dept="$2"; shift ;;
      --country) country="$2"; shift ;;
      --limit) limit="$2"; shift ;;
      --page) page="$2"; shift ;;
      --json) fmt="json" ;;
      --csv) fmt="csv" ;;
      -h|--help) usage; exit 0 ;;
      *) targets+=("$1") ;;
    esac
    shift
  done

  if [[ -z "${TOMBA_KEY:-}" || -z "${TOMBA_SECRET:-}" ]]; then
    echo "error: TOMBA_KEY and TOMBA_SECRET must be set (env or .env). Get a free key at https://app.tomba.io/auth/register" >&2
    exit 1
  fi

  if [[ ${#targets[@]} -eq 0 && ! -t 0 ]]; then
    while IFS= read -r line; do
      line="${line#"${line%%[![:space:]]*}"}"; line="${line%"${line##*[![:space:]]}"}"
      [[ -n "$line" ]] && targets+=("$line")
    done
  fi
  if [[ ${#targets[@]} -eq 0 ]]; then usage; exit 1; fi

  local lim; lim="$(snap_limit "$limit")"
  local tmp; tmp="$(mktemp)"; trap 'rm -f "$tmp"' EXIT
  echo "[" > "$tmp"
  local first=1
  for t in "${targets[@]}"; do
    local -a args=(--data-urlencode "limit=$lim" --data-urlencode "page=$page")
    local label
    if [[ "$company" -eq 1 ]]; then args+=(--data-urlencode "company=$t"); label="$t"
    else label="$(normalize_domain "$t")"; args+=(--data-urlencode "domain=$label"); fi
    [[ "$etype" != "all" ]] && args+=(--data-urlencode "type=$etype")
    [[ -n "$dept" ]] && args+=(--data-urlencode "department=$dept")
    [[ -n "$country" ]] && args+=(--data-urlencode "country=$country")

    local body
    if ! body="$(curl -sG "$API" "${args[@]}" \
        -H "X-Tomba-Key: $TOMBA_KEY" -H "X-Tomba-Secret: $TOMBA_SECRET" \
        -H "User-Agent: $UA" -H "Accept: application/json" --max-time 30)"; then
      echo "# error $t: curl failed" >&2; continue
    fi
    local shaped
    if ! shaped="$(printf '%s' "$body" | jq --arg q "$label" "$JQ_SHAPE" 2>/dev/null)"; then
      echo "# error $t: bad response: ${body:0:200}" >&2; continue
    fi
    [[ "$first" -eq 0 ]] && echo "," >> "$tmp"
    printf '%s' "$shaped" >> "$tmp"; first=0
  done
  echo "" >> "$tmp"; echo "]" >> "$tmp"

  if [[ "$fmt" == "csv" ]]; then
    jq -r '
      ["query","email","first_name","last_name","full_name","position","department",
       "seniority","type","score","verification_status","linkedin","twitter",
       "phone_number","country"],
      (.[] as $r | $r.emails[] | [
        $r.query, .email, .first_name, .last_name, .full_name, .position, .department,
        .seniority, .type, .score, .verification_status, .linkedin, .twitter,
        .phone_number, .country
      ]) | @csv' "$tmp"
  else
    jq '.' "$tmp"
  fi
}

main "$@"
