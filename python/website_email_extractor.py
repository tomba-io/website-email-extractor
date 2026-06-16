#!/usr/bin/env python3
"""Website Email Extractor — Python (stdlib only, no pip install needed).

Extracts every public email address behind a website, domain, or company using
the Tomba Domain Search API (https://tomba.io/domain-search). Returns the full
record for each person — name, position, department, seniority, LinkedIn,
Twitter, phone, country, and verification status — plus the organization's
metadata (industry, size, location, social links, email pattern, …).

    # by website / domain
    python website_email_extractor.py stripe.com
    python website_email_extractor.py https://www.github.com --limit 50

    # by company name
    python website_email_extractor.py --company "Stripe"

    # filters + CSV
    python website_email_extractor.py stripe.com --type personal --department executive --csv

    # batch from stdin
    cat ../examples/domains.txt | python website_email_extractor.py
"""
import argparse
import csv
import io
import json
import os
import sys
import urllib.parse
import urllib.request
from pathlib import Path

API = "https://api.tomba.io/v1/domain-search"
UA = "website-email-extractor/0.1.0 (+https://github.com/tomba-io)"
VALID_LIMITS = (5, 10, 50, 100)

# Columns emitted by --csv (one row per email).
CSV_FIELDS = [
    "query", "email", "first_name", "last_name", "full_name", "position",
    "department", "seniority", "type", "score", "verification_status",
    "linkedin", "twitter", "phone_number", "country",
]


def load_dotenv() -> None:
    """Walk up from CWD to the nearest .env; exported vars always win."""
    cwd = Path.cwd().resolve()
    for d in (cwd, *cwd.parents):
        p = d / ".env"
        if not p.is_file():
            continue
        for raw in p.read_text(encoding="utf-8").splitlines():
            line = raw.strip()
            if not line or line.startswith("#") or "=" not in line:
                continue
            key, _, val = line.partition("=")
            key, val = key.strip(), val.strip()
            if len(val) >= 2 and val[0] == val[-1] and val[0] in "\"'":
                val = val[1:-1]
            os.environ.setdefault(key, val)
        return


def normalize_domain(raw: str) -> str:
    """github.com, https://www.github.com/about -> github.com."""
    s = raw.strip()
    if "://" in s:
        s = urllib.parse.urlsplit(s).netloc or s
    s = s.split("/")[0].strip().lower()
    if s.startswith("www."):
        s = s[4:]
    return s


def snap_limit(n: int) -> int:
    for v in VALID_LIMITS:
        if n <= v:
            return v
    return VALID_LIMITS[-1]


def extract(target: str, args, key: str, secret: str) -> dict:
    params = {"limit": snap_limit(args.limit), "page": args.page}
    if args.company:
        params["company"] = target
        query_label = target
    else:
        params["domain"] = normalize_domain(target)
        query_label = params["domain"]
    if args.type and args.type != "all":
        params["type"] = args.type
    if args.department:
        params["department"] = args.department
    if args.country:
        params["country"] = args.country

    req = urllib.request.Request(
        API + "?" + urllib.parse.urlencode(params),
        headers={
            "X-Tomba-Key": key,
            "X-Tomba-Secret": secret,
            "User-Agent": UA,
            "Accept": "application/json",
        },
    )
    with urllib.request.urlopen(req, timeout=30) as resp:
        payload = json.load(resp)

    data = payload.get("data") or {}
    org = data.get("organization") or {}
    meta = payload.get("meta") or {}
    emails = [shape_email(e) for e in (data.get("emails") or [])]
    return {
        "query": query_label,
        "organization": {
            "name": org.get("organization"),
            "website_url": org.get("website_url"),
            "description": org.get("description"),
            "industries": org.get("industries"),
            "company_size": org.get("company_size"),
            "company_type": org.get("company_type"),
            "founded": org.get("founded"),
            "location": org.get("location"),
            "country": (org.get("location") or {}).get("country")
            if isinstance(org.get("location"), dict) else None,
            "phone_number": org.get("phone_number"),
            "email_pattern": org.get("pattern"),
            "social_links": org.get("social_links"),
            "revenue": org.get("revenue"),
            "accept_all": org.get("accept_all"),
            "webmail": org.get("webmail"),
        },
        "emails": emails,
        "meta": {
            "total": meta.get("total"),
            "page": meta.get("current"),
            "page_size": meta.get("pageSize"),
            "total_pages": meta.get("total_pages"),
        },
    }


def shape_email(e: dict) -> dict:
    return {
        "email": e.get("email"),
        "first_name": e.get("first_name"),
        "last_name": e.get("last_name"),
        "full_name": e.get("full_name"),
        "position": e.get("position"),
        "department": e.get("department"),
        "seniority": e.get("seniority"),
        "type": e.get("type"),
        "score": e.get("score"),
        "verification_status": (e.get("verification") or {}).get("status"),
        "linkedin": e.get("linkedin"),
        "twitter": e.get("twitter"),
        "phone_number": e.get("phone_number"),
        "country": e.get("country"),
        "gender": e.get("gender"),
        "sources_count": len(e.get("sources") or []),
    }


def to_csv(results: list) -> str:
    buf = io.StringIO()
    w = csv.DictWriter(buf, fieldnames=CSV_FIELDS, extrasaction="ignore")
    w.writeheader()
    for r in results:
        for e in r["emails"]:
            w.writerow({"query": r["query"], **e})
    return buf.getvalue()


def parse_args(argv):
    p = argparse.ArgumentParser(
        prog="website_email_extractor.py",
        description="Extract every public email behind a website, domain, or company "
        "(Tomba Domain Search API — https://tomba.io/domain-search).",
        epilog="curl equivalent:\n  curl -G 'https://api.tomba.io/v1/domain-search' "
        "--data-urlencode 'domain=stripe.com' -H \"X-Tomba-Key: $TOMBA_KEY\" "
        "-H \"X-Tomba-Secret: $TOMBA_SECRET\"\n\n"
        "env: TOMBA_KEY, TOMBA_SECRET (free key: https://app.tomba.io)",
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    p.add_argument("targets", nargs="*", help="websites/domains (or company names with --company)")
    p.add_argument("--company", action="store_true", help="treat targets as company names, not domains")
    p.add_argument("--type", choices=["personal", "generic", "all"], default="all",
                   help="email type filter (default: all)")
    p.add_argument("--department", help="filter by department (executive, sales, it, …)")
    p.add_argument("--country", help="filter by ISO country code (US, GB, …)")
    p.add_argument("--limit", type=int, default=10, help="results per page: 5/10/50/100 (default 10)")
    p.add_argument("--page", type=int, default=1, help="page number (default 1)")
    fmt = p.add_mutually_exclusive_group()
    fmt.add_argument("--json", action="store_const", const="json", dest="fmt", help="JSON output (default)")
    fmt.add_argument("--csv", action="store_const", const="csv", dest="fmt", help="CSV output")
    p.set_defaults(fmt="json")
    return p.parse_args(argv)


def main() -> int:
    load_dotenv()
    args = parse_args(sys.argv[1:])
    key = os.environ.get("TOMBA_KEY", "").strip()
    secret = os.environ.get("TOMBA_SECRET", "").strip()
    if not key or not secret:
        print("error: TOMBA_KEY and TOMBA_SECRET must be set (env or .env). "
              "Get a free key at https://app.tomba.io/auth/register", file=sys.stderr)
        return 1

    targets = list(args.targets)
    if not targets and not sys.stdin.isatty():
        targets = [l.strip() for l in sys.stdin if l.strip()]
    if not targets:
        print("usage: website_email_extractor.py <domain|website> [...]  "
              "(or --company <name>, or pipe domains on stdin)", file=sys.stderr)
        return 1

    results, failed = [], False
    for t in targets:
        try:
            results.append(extract(t, args, key, secret))
        except Exception as exc:  # noqa: BLE001 - report per-target, keep going
            print(f"# error {t}: {exc}", file=sys.stderr)
            failed = True

    if args.fmt == "csv":
        sys.stdout.write(to_csv(results))
    else:
        print(json.dumps(results, ensure_ascii=False, indent=2))
    return 0 if results and not failed else (0 if results else 1)


if __name__ == "__main__":
    raise SystemExit(main())
