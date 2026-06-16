# curl examples — Tomba Domain Search

Every script here calls the [Tomba Domain Search API](https://tomba.io/domain-search)
(`GET https://api.tomba.io/v1/domain-search`) directly with `curl`. They are the
language-agnostic ground truth that the 12 implementations in this repo reproduce.

Each `NN-*.sh` has a matching `NN-*.output.json` (or `.txt`) — a **real captured
response** so you can see the shape before you run anything.

## Setup

```bash
cp ../../.env.example ../../.env   # then add your real key + secret
```

`_lib.sh` walks up from the current directory to find the nearest `.env`, so you
never have to `source` it manually. Get a free key (50 searches/month, no card)
at <https://app.tomba.io/auth/register>.

## Scripts

| Script | Endpoint / params | What it shows |
|---|---|---|
| `01-domain-search-basic.sh` | `domain=` | Core call — all emails + org metadata behind a domain |
| `02-search-by-company.sh` | `company=` | Search by company **name** when you don't have the domain |
| `03-filter-type-personal.sh` | `type=personal` | Only real people (skip `info@`, `sales@`, …) |
| `04-filter-department.sh` | `department=executive` | Narrow to a department (executive, sales, it, finance, hr, …) |
| `05-paginate.sh` | `limit=50&page=2` | Page through large companies (sizes: 5/10/50/100) |
| `06-extract-emails-jq.sh` | `domain=` + `jq` | Pipe to `jq` for a clean TSV of email/name/position/status |

## Running

```bash
bash 01-domain-search-basic.sh | jq .
```

## Re-capturing an output

```bash
bash 01-domain-search-basic.sh | jq . > 01-domain-search-basic.output.json
```

> Note: `meta.total` reflects the live size of Tomba's index, so captured
> `total` counts may differ slightly from what you see today.
