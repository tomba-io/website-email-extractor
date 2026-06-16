# Website Email Extractor

> Extract **every public email address** behind any website, domain, or company — from your terminal, in **12 programming languages**. Powered by the [Tomba Domain Search API](https://tomba.io/domain-search).

<p align="center">
  <img src="docs/social-preview.png" alt="Website Email Extractor — one domain, every email, in 12 languages" width="760" />
</p>

Give it a website and get back the people behind it: **name, job title, department, seniority, LinkedIn, Twitter, country, and a verification status** for each address — plus the organization's **industry, size, location, social links, and email pattern**. One domain in, a full contact list out.

```bash
python python/website_email_extractor.py stripe.com
```

```jsonc
[
  {
    "query": "stripe.com",
    "organization": {
      "name": "Stripe",
      "company_size": "5K-10K",
      "email_pattern": "{first}",
      "country": "US",
      "industries": "Financial Services"
    },
    "emails": [
      {
        "email": "jane@stripe.com",
        "full_name": "Jane Natoli",
        "position": "Financial Crimes Analyst",
        "department": "finance",
        "seniority": "senior",
        "type": "personal",
        "score": 100,
        "verification_status": "valid",
        "linkedin": "https://www.linkedin.com/in/jane-natoli-52a8a0a"
      }
    ],
    "meta": { "total": 5004, "page": 1, "page_size": 10, "total_pages": 501 }
  }
]
```

---

## Why this exists

Most "email extractors" scrape a single page and hand you a pile of unverified strings. This one queries Tomba's **domain search** index instead, so you get the *whole* company — every department, every seniority level — already de-duplicated, scored, and verified, with the metadata you need to prioritize who to contact.

And it ships in **12 languages**, each a single self-contained file you can read in five minutes and drop into your own codebase. They are byte-for-byte equivalent: same flags, same JSON, same CSV.

## Features

- **Three ways to search** — by **website** (`stripe.com`, `https://www.stripe.com/about` — the URL is normalized for you), by bare **domain**, or by **company name** (`--company "Stripe"`).
- **Full contact detail** — name, position, department, seniority, type (personal/generic), confidence score, verification status, LinkedIn, Twitter, phone presence, country, gender.
- **Organization metadata** — industry, company size & type, founding year, location, social links, revenue band, and the detected **email pattern** (e.g. `{first}.{last}`).
- **Filters** — `--type personal|generic`, `--department executive|sales|it|finance|…`, `--country US`.
- **Pagination** — `--limit 5|10|50|100` and `--page N`; `meta.total` tells you how deep the company goes.
- **Pipe-friendly** — positional args *or* stdin; clean **JSON** (default) or **CSV** to stdout, all logs to stderr.
- **Zero (or near-zero) dependencies** — every implementation uses its platform's HTTP client, no SDK.
- **`.env` autoload** — drop your key in `.env` anywhere up the tree; no `source` needed.

## The 12 implementations

Every file is a complete CLI **and** a readable reference for calling the Tomba REST API in that language.

| Language | Source | Needs | Run |
|---|---|---|---|
| Python | [`python/`](python/website_email_extractor.py) | Python 3.8+ (stdlib only) | `python python/website_email_extractor.py stripe.com` |
| Node.js | [`node/`](node/index.js) | Node 18+ (built-in `fetch`) | `node node/index.js stripe.com` |
| TypeScript | [`typescript/`](typescript/index.ts) | Bun (or any TS runtime w/ `fetch`) | `bun typescript/index.ts stripe.com` |
| Go | [`go/`](go/main.go) | Go 1.21+ (stdlib only) | `cd go && go run . stripe.com` |
| PHP | [`php/`](php/website_email_extractor.php) | PHP 8.0+ (`ext-curl`) | `php php/website_email_extractor.php stripe.com` |
| Ruby | [`ruby/`](ruby/website_email_extractor.rb) | Ruby 2.7+ (stdlib only) | `ruby ruby/website_email_extractor.rb stripe.com` |
| Java | [`java/`](java/WebsiteEmailExtractor.java) | JDK 11+ | `cd java && javac WebsiteEmailExtractor.java && java WebsiteEmailExtractor stripe.com` |
| Rust | [`rust/`](rust/main.rs) | rustc + system `curl` | `cd rust && rustc -O main.rs -o wee && ./wee stripe.com` |
| Perl | [`perl/`](perl/website_email_extractor.pl) | Perl 5.14+ (core modules) | `perl perl/website_email_extractor.pl stripe.com` |
| C | [`c/`](c/website_email_extractor.c) | C99 compiler + `curl` | `cd c && cc -O2 -o wee website_email_extractor.c && ./wee stripe.com` |
| C++ | [`cpp/`](cpp/website_email_extractor.cpp) | C++17 compiler + `curl` | `cd cpp && c++ -std=c++17 -O2 -o wee website_email_extractor.cpp && ./wee stripe.com` |
| Bash | [`bash/`](bash/website_email_extractor.sh) | bash + `curl` + `jq` | `bash bash/website_email_extractor.sh stripe.com` |

> **Looking for one specific language?** Each has its own focused, SEO-friendly repo:
> [Python](https://github.com/tomba-io/website-email-extractor-python) ·
> [Node.js](https://github.com/tomba-io/website-email-extractor-nodejs) ·
> [TypeScript](https://github.com/tomba-io/website-email-extractor-typescript) ·
> [Go](https://github.com/tomba-io/website-email-extractor-golang) ·
> [PHP](https://github.com/tomba-io/website-email-extractor-php) ·
> [Ruby](https://github.com/tomba-io/website-email-extractor-ruby) ·
> [Java](https://github.com/tomba-io/website-email-extractor-java) ·
> [Rust](https://github.com/tomba-io/website-email-extractor-rust) ·
> [Perl](https://github.com/tomba-io/website-email-extractor-perl) ·
> [C](https://github.com/tomba-io/website-email-extractor-c) ·
> [C++](https://github.com/tomba-io/website-email-extractor-cpp) ·
> [Bash](https://github.com/tomba-io/website-email-extractor-bash)

## Quickstart

```bash
git clone https://github.com/tomba-io/website-email-extractor
cd website-email-extractor
cp .env.example .env          # then paste your real key + secret
python python/website_email_extractor.py stripe.com | jq .
```

Get a **free key** (50 searches/month, no card) at <https://app.tomba.io/auth/register>.

## Usage

```text
website_email_extractor <domain|website> [...]   (or --company <name>, or pipe domains on stdin)

  --company            treat targets as company names, not domains
  --type T             personal | generic | all   (default all)
  --department D       executive, sales, it, finance, hr, marketing, support, legal …
  --country C          ISO country code (US, GB, …)
  --limit N            5 | 10 | 50 | 100           (default 10)
  --page N             page number                 (default 1)
  --json | --csv       output format               (default json)
```

```bash
# by website (URL is normalized to the bare domain)
python python/website_email_extractor.py https://www.github.com --limit 50

# by company name when you don't have the domain
node node/index.js --company "Stripe"

# only decision-makers, as CSV
go run ./go stripe.com --type personal --department executive --csv

# batch from a file
cat examples/domains.txt | ruby ruby/website_email_extractor.rb
```

## The one API call

Everything here is a friendly wrapper around a single request:

```bash
curl -G 'https://api.tomba.io/v1/domain-search' \
     --data-urlencode 'domain=stripe.com' \
     --data-urlencode 'limit=10' \
     -H "X-Tomba-Key: $TOMBA_KEY" \
     -H "X-Tomba-Secret: $TOMBA_SECRET"
```

The [`examples/curl/`](examples/curl/) directory is the language-agnostic ground truth: one runnable script per feature, each with a **real captured response** next to it.

## Environment

| Variable | Required | Purpose |
|---|---|---|
| `TOMBA_KEY` | yes | Your Tomba API key (`ta_…`) |
| `TOMBA_SECRET` | yes | Your Tomba API secret (`ts_…`) |

Set them in your shell **or** in a `.env` file anywhere from the repo down — every implementation walks up the directory tree to find the nearest `.env` and loads it (already-exported variables always win). You never need to `source` it.

## Output

- **JSON** (default): a top-level array, one object per target — `{ query, organization, emails[], meta }`. Pipe to `jq`. See [`sample_output.json`](sample_output.json) for a full real response.
- **CSV** (`--csv`): one row per email with the most useful columns (`query, email, first_name, last_name, full_name, position, department, seniority, type, score, verification_status, linkedin, twitter, phone_number, country`).

## How it works

1. Load `TOMBA_KEY` / `TOMBA_SECRET` (env or nearest `.env`).
2. Normalize each target to a bare domain (or pass it through as a company name with `--company`).
3. `GET /v1/domain-search` with your filters and the auth headers.
4. Reshape the response into a stable `{ query, organization, emails[], meta }` shape and print JSON or CSV.

No scraping, no headless browser, no SDK — just one authenticated HTTPS GET.

## Related

- [Tomba Domain Search](https://tomba.io/domain-search) — the API behind this tool
- [Tomba Email Finder](https://tomba.io/email-finder) · [Email Verifier](https://tomba.io/email-verifier)
- [API documentation](https://docs.tomba.io)

## License

MIT — see [LICENSE](LICENSE).
