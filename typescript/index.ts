#!/usr/bin/env -S bun run
// Website Email Extractor — TypeScript (built-in fetch, zero npm deps; run with Bun).
// Extracts every public email behind a website, domain, or company via the
// Tomba Domain Search API (https://tomba.io/domain-search).
//
//   bun index.ts stripe.com
//   bun index.ts --company "Stripe" --limit 50
//   bun index.ts stripe.com --type personal --department executive --csv
//   cat ../examples/domains.txt | bun index.ts
import { readFileSync, existsSync } from "node:fs";
import { dirname, join } from "node:path";

const API = "https://api.tomba.io/v1/domain-search";
const UA = "website-email-extractor/0.1.0 (+https://github.com/tomba-io)";
const VALID_LIMITS = [5, 10, 50, 100];
const CSV_FIELDS = [
  "query", "email", "first_name", "last_name", "full_name", "position",
  "department", "seniority", "type", "score", "verification_status",
  "linkedin", "twitter", "phone_number", "country",
] as const;

interface Options {
  targets: string[];
  company: boolean;
  type: string;
  department: string | null;
  country: string | null;
  limit: number;
  page: number;
  fmt: "json" | "csv";
  help?: boolean;
}

function loadDotenv(): void {
  let dir = process.cwd();
  for (;;) {
    const p = join(dir, ".env");
    if (existsSync(p)) {
      for (const raw of readFileSync(p, "utf8").split("\n")) {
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
    const parent = dirname(dir);
    if (parent === dir) return;
    dir = parent;
  }
}

function normalizeDomain(raw: string): string {
  let s = raw.trim();
  if (s.includes("://")) {
    try { s = new URL(s).hostname || s; } catch { /* keep s */ }
  }
  s = s.split("/")[0].trim().toLowerCase();
  if (s.startsWith("www.")) s = s.slice(4);
  return s;
}

function snapLimit(n: number): number {
  for (const v of VALID_LIMITS) if (n <= v) return v;
  return VALID_LIMITS[VALID_LIMITS.length - 1];
}

function shapeEmail(e: any): Record<string, unknown> {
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

async function extract(target: string, o: Options, key: string, secret: string): Promise<any> {
  const params = new URLSearchParams({ limit: String(snapLimit(o.limit)), page: String(o.page) });
  let queryLabel: string;
  if (o.company) { params.set("company", target); queryLabel = target; }
  else { const d = normalizeDomain(target); params.set("domain", d); queryLabel = d; }
  if (o.type && o.type !== "all") params.set("type", o.type);
  if (o.department) params.set("department", o.department);
  if (o.country) params.set("country", o.country);

  const resp = await fetch(API + "?" + params.toString(), {
    headers: { "X-Tomba-Key": key, "X-Tomba-Secret": secret, "User-Agent": UA, Accept: "application/json" },
  });
  const payload: any = await resp.json();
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

function csvCell(v: unknown): string {
  if (v === null || v === undefined) return "";
  const s = String(v);
  return /[",\n]/.test(s) ? '"' + s.replace(/"/g, '""') + '"' : s;
}

function toCsv(results: any[]): string {
  const lines = [CSV_FIELDS.join(",")];
  for (const r of results) {
    for (const e of r.emails) {
      const rowObj: Record<string, unknown> = { query: r.query, ...e };
      lines.push(CSV_FIELDS.map((f) => csvCell(rowObj[f])).join(","));
    }
  }
  return lines.join("\n") + "\n";
}

function parseArgs(argv: string[]): Options {
  const o: Options = { targets: [], company: false, type: "all", department: null, country: null, limit: 10, page: 1, fmt: "json" };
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

const HELP = `usage: bun index.ts <domain|website> [...]   (or --company <name>, or pipe domains on stdin)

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

env: TOMBA_KEY, TOMBA_SECRET   (free key: https://app.tomba.io/auth/register)`;

async function main(): Promise<number> {
  loadDotenv();
  const o = parseArgs(process.argv.slice(2));
  if (o.help) { console.log(HELP); return 0; }
  const key = (process.env.TOMBA_KEY || "").trim();
  const secret = (process.env.TOMBA_SECRET || "").trim();
  if (!key || !secret) {
    console.error("error: TOMBA_KEY and TOMBA_SECRET must be set (env or .env). Get a free key at https://app.tomba.io/auth/register");
    return 1;
  }
  let targets = o.targets;
  if (targets.length === 0 && !process.stdin.isTTY) {
    targets = readFileSync(0, "utf8").split("\n").map((s) => s.trim()).filter(Boolean);
  }
  if (targets.length === 0) {
    console.error("usage: bun index.ts <domain|website> [...]  (or --company <name>, or pipe domains on stdin)");
    return 1;
  }
  const results: any[] = [];
  let failed = false;
  for (const t of targets) {
    try { results.push(await extract(t, o, key, secret)); }
    catch (e) { console.error(`# error ${t}: ${String(e)}`); failed = true; }
  }
  if (o.fmt === "csv") process.stdout.write(toCsv(results));
  else console.log(JSON.stringify(results, null, 2));
  return results.length ? 0 : 1;
}

main().then((code) => process.exit(code));
