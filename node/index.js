#!/usr/bin/env node
// Website Email Extractor — Node.js (built-in fetch, zero dependencies).
// Extracts every public email behind a website, domain, or company via the
// Tomba Domain Search API (https://tomba.io/domain-search) — full person +
// organization details.
//
//   node index.js stripe.com
//   node index.js --company "Stripe" --limit 50
//   node index.js stripe.com --type personal --department executive --csv
//   cat ../examples/domains.txt | node index.js
"use strict";

const fs = require("fs");
const path = require("path");

const API = "https://api.tomba.io/v1/domain-search";
const UA = "website-email-extractor/0.1.0 (+https://github.com/tomba-io)";
const VALID_LIMITS = [5, 10, 50, 100];
const CSV_FIELDS = [
  "query", "email", "first_name", "last_name", "full_name", "position",
  "department", "seniority", "type", "score", "verification_status",
  "linkedin", "twitter", "phone_number", "country",
];

function loadDotenv() {
  let dir = process.cwd();
  for (;;) {
    const p = path.join(dir, ".env");
    if (fs.existsSync(p)) {
      for (const raw of fs.readFileSync(p, "utf8").split("\n")) {
        const line = raw.trim();
        if (!line || line.startsWith("#") || !line.includes("=")) continue;
        const i = line.indexOf("=");
        const key = line.slice(0, i).trim();
        let val = line.slice(i + 1).trim();
        if (val.length >= 2 && val[0] === val[val.length - 1] && (val[0] === '"' || val[0] === "'")) {
          val = val.slice(1, -1);
        }
        if (process.env[key] === undefined) process.env[key] = val; // env wins
      }
      return;
    }
    const parent = path.dirname(dir);
    if (parent === dir) return;
    dir = parent;
  }
}

function normalizeDomain(raw) {
  let s = raw.trim();
  if (s.includes("://")) {
    try { s = new URL(s).hostname || s; } catch { /* keep s */ }
  }
  s = s.split("/")[0].trim().toLowerCase();
  if (s.startsWith("www.")) s = s.slice(4);
  return s;
}

function snapLimit(n) {
  for (const v of VALID_LIMITS) if (n <= v) return v;
  return VALID_LIMITS[VALID_LIMITS.length - 1];
}

function shapeEmail(e) {
  return {
    email: e.email ?? null,
    first_name: e.first_name ?? null,
    last_name: e.last_name ?? null,
    full_name: e.full_name ?? null,
    position: e.position ?? null,
    department: e.department ?? null,
    seniority: e.seniority ?? null,
    type: e.type ?? null,
    score: e.score ?? null,
    verification_status: (e.verification || {}).status ?? null,
    linkedin: e.linkedin ?? null,
    twitter: e.twitter ?? null,
    phone_number: e.phone_number ?? null,
    country: e.country ?? null,
    gender: e.gender ?? null,
    sources_count: (e.sources || []).length,
  };
}

async function extract(target, opts, key, secret) {
  const params = new URLSearchParams({ limit: String(snapLimit(opts.limit)), page: String(opts.page) });
  let queryLabel;
  if (opts.company) { params.set("company", target); queryLabel = target; }
  else { const d = normalizeDomain(target); params.set("domain", d); queryLabel = d; }
  if (opts.type && opts.type !== "all") params.set("type", opts.type);
  if (opts.department) params.set("department", opts.department);
  if (opts.country) params.set("country", opts.country);

  const resp = await fetch(API + "?" + params.toString(), {
    headers: { "X-Tomba-Key": key, "X-Tomba-Secret": secret, "User-Agent": UA, Accept: "application/json" },
  });
  const payload = await resp.json();
  const data = payload.data || {};
  const org = data.organization || {};
  const meta = payload.meta || {};
  const loc = org.location;
  return {
    query: queryLabel,
    organization: {
      name: org.organization ?? null,
      website_url: org.website_url ?? null,
      description: org.description ?? null,
      industries: org.industries ?? null,
      company_size: org.company_size ?? null,
      company_type: org.company_type ?? null,
      founded: org.founded ?? null,
      location: loc ?? null,
      country: (loc && typeof loc === "object") ? (loc.country ?? null) : null,
      phone_number: org.phone_number ?? null,
      email_pattern: org.pattern ?? null,
      social_links: org.social_links ?? null,
      revenue: org.revenue ?? null,
      accept_all: org.accept_all ?? null,
      webmail: org.webmail ?? null,
    },
    emails: (data.emails || []).map(shapeEmail),
    meta: {
      total: meta.total ?? null,
      page: meta.current ?? null,
      page_size: meta.pageSize ?? null,
      total_pages: meta.total_pages ?? null,
    },
  };
}

function csvCell(v) {
  if (v === null || v === undefined) return "";
  const s = String(v);
  return /[",\n]/.test(s) ? '"' + s.replace(/"/g, '""') + '"' : s;
}

function toCsv(results) {
  const lines = [CSV_FIELDS.join(",")];
  for (const r of results) {
    for (const e of r.emails) {
      const rowObj = { query: r.query, ...e };
      lines.push(CSV_FIELDS.map((f) => csvCell(rowObj[f])).join(","));
    }
  }
  return lines.join("\n") + "\n";
}

function parseArgs(argv) {
  const o = { targets: [], company: false, type: "all", department: null, country: null, limit: 10, page: 1, fmt: "json" };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a === "--company") o.company = true;
    else if (a === "--type") o.type = argv[++i];
    else if (a === "--department") o.department = argv[++i];
    else if (a === "--country") o.country = argv[++i];
    else if (a === "--limit") o.limit = parseInt(argv[++i], 10);
    else if (a === "--page") o.page = parseInt(argv[++i], 10);
    else if (a === "--json") o.fmt = "json";
    else if (a === "--csv") o.fmt = "csv";
    else if (a === "-h" || a === "--help") o.help = true;
    else o.targets.push(a);
  }
  return o;
}

const HELP = `usage: node index.js <domain|website> [...]   (or --company <name>, or pipe domains on stdin)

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

curl equivalent:
  curl -G 'https://api.tomba.io/v1/domain-search' --data-urlencode 'domain=stripe.com' \\
       -H "X-Tomba-Key: $TOMBA_KEY" -H "X-Tomba-Secret: $TOMBA_SECRET"`;

(async () => {
  loadDotenv();
  const opts = parseArgs(process.argv.slice(2));
  if (opts.help) { console.log(HELP); process.exit(0); }
  const key = (process.env.TOMBA_KEY || "").trim();
  const secret = (process.env.TOMBA_SECRET || "").trim();
  if (!key || !secret) {
    console.error("error: TOMBA_KEY and TOMBA_SECRET must be set (env or .env). Get a free key at https://app.tomba.io/auth/register");
    process.exit(1);
  }
  let targets = opts.targets;
  if (targets.length === 0 && !process.stdin.isTTY) {
    targets = fs.readFileSync(0, "utf8").split("\n").map((s) => s.trim()).filter(Boolean);
  }
  if (targets.length === 0) {
    console.error("usage: node index.js <domain|website> [...]  (or --company <name>, or pipe domains on stdin)");
    process.exit(1);
  }
  const results = [];
  let failed = false;
  for (const t of targets) {
    try { results.push(await extract(t, opts, key, secret)); }
    catch (e) { console.error(`# error ${t}: ${String(e)}`); failed = true; }
  }
  if (opts.fmt === "csv") process.stdout.write(toCsv(results));
  else console.log(JSON.stringify(results, null, 2));
  process.exit(results.length ? (failed ? 0 : 0) : 1);
})();
