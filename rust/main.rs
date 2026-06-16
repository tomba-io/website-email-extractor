// Website Email Extractor — Rust (no crates; HTTPS via the system `curl`,
// JSON read with a tiny depth-aware token reader).
// Extracts every public email behind a website, domain, or company via the
// Tomba Domain Search API (https://tomba.io/domain-search).
//
//   rustc -O main.rs -o website-email-extractor
//   ./website-email-extractor stripe.com
//   ./website-email-extractor --company "Stripe" --limit 50
//   ./website-email-extractor stripe.com --type personal --csv
//   cat ../examples/domains.txt | ./website-email-extractor
use std::collections::HashMap;
use std::env;
use std::io::{self, Read, Write};
use std::path::PathBuf;
use std::process::Command;

const API: &str = "https://api.tomba.io/v1/domain-search";
const UA: &str = "website-email-extractor/0.1.0 (+https://github.com/tomba-io)";
const VALID_LIMITS: [i64; 4] = [5, 10, 50, 100];
const CSV_FIELDS: [&str; 15] = [
    "query", "email", "first_name", "last_name", "full_name", "position",
    "department", "seniority", "type", "score", "verification_status",
    "linkedin", "twitter", "phone_number", "country",
];

fn load_dotenv(envmap: &mut HashMap<String, String>) {
    let mut dir: PathBuf = match env::current_dir() { Ok(d) => d, Err(_) => return };
    loop {
        let p = dir.join(".env");
        if p.is_file() {
            if let Ok(content) = std::fs::read_to_string(&p) {
                for raw in content.lines() {
                    let line = raw.trim();
                    if line.is_empty() || line.starts_with('#') || !line.contains('=') { continue; }
                    let (k, v) = line.split_once('=').unwrap();
                    let k = k.trim();
                    let mut v = v.trim();
                    if v.len() >= 2 {
                        let b = v.as_bytes();
                        if (b[0] == b'"' || b[0] == b'\'') && b[0] == b[v.len() - 1] {
                            v = &v[1..v.len() - 1];
                        }
                    }
                    if env::var(k).is_err() {
                        envmap.entry(k.to_string()).or_insert_with(|| v.to_string());
                    }
                }
            }
            return;
        }
        if !dir.pop() { return; }
    }
}

fn getenv(envmap: &HashMap<String, String>, key: &str) -> String {
    env::var(key).ok().or_else(|| envmap.get(key).cloned()).unwrap_or_default().trim().to_string()
}

// ---- minimal JSON token reading -----------------------------------------

fn read_value(s: &[char], mut i: usize) -> String {
    let n = s.len();
    while i < n && s[i].is_whitespace() { i += 1; }
    if i >= n { return "null".to_string(); }
    let c = s[i];
    if c == '"' {
        let mut j = i + 1;
        while j < n {
            if s[j] == '\\' { j += 2; continue; }
            if s[j] == '"' { j += 1; break; }
            j += 1;
        }
        return s[i..j].iter().collect();
    }
    if c == '{' || c == '[' {
        let close = if c == '{' { '}' } else { ']' };
        let mut depth = 0i32; let mut j = i; let mut in_str = false;
        while j < n {
            let d = s[j];
            if in_str {
                if d == '\\' { j += 2; continue; }
                if d == '"' { in_str = false; }
            } else if d == '"' { in_str = true; }
            else if d == c { depth += 1; }
            else if d == close { depth -= 1; if depth == 0 { j += 1; break; } }
            j += 1;
        }
        return s[i..j].iter().collect();
    }
    let mut j = i;
    while j < n && !matches!(s[j], ',' | '}' | ']' | ' ' | '\t' | '\r' | '\n') { j += 1; }
    s[i..j].iter().collect::<String>().trim().to_string()
}

fn raw(obj: &str, key: &str) -> String {
    let s: Vec<char> = obj.chars().collect();
    if s.len() < 2 || s[0] != '{' { return "null".to_string(); }
    let n = s.len(); let mut i = 1; let mut depth = 0i32; let mut in_str = false;
    let mut cur = String::new();
    while i < n {
        let c = s[i];
        if in_str {
            if c == '\\' { cur.push(c); if i + 1 < n { i += 1; cur.push(s[i]); } i += 1; continue; }
            if c == '"' { in_str = false; cur.push(c); i += 1; continue; }
            cur.push(c);
        } else if c == '"' { in_str = true; cur.clear(); cur.push(c); }
        else if c == '{' || c == '[' { depth += 1; }
        else if c == '}' || c == ']' { depth -= 1; }
        else if c == ':' && depth == 0 {
            if unquote(&cur) == key { return read_value(&s, i + 1); }
        }
        i += 1;
    }
    "null".to_string()
}

fn unquote(tok: &str) -> String {
    let t = tok.trim();
    if t.len() >= 2 && t.starts_with('"') && t.ends_with('"') {
        return t[1..t.len() - 1].replace("\\\"", "\"").replace("\\\\", "\\").replace("\\/", "/");
    }
    t.to_string()
}

fn count_elements(arr: &str) -> i64 {
    let s: Vec<char> = arr.chars().collect();
    if s.len() < 2 || s[0] != '[' { return 0; }
    let n = s.len(); let mut depth = 0i32; let mut count = 0i64; let mut in_str = false; let mut any = false;
    let mut i = 1;
    while i < n {
        let c = s[i];
        if in_str { if c == '\\' { i += 2; continue; } else if c == '"' { in_str = false; } i += 1; continue; }
        match c {
            '"' => { in_str = true; any = true; }
            '{' | '[' => { depth += 1; any = true; }
            '}' | ']' => { depth -= 1; }
            ',' if depth == 0 => { count += 1; }
            c if !c.is_whitespace() => { any = true; }
            _ => {}
        }
        i += 1;
    }
    if any { count + 1 } else { 0 }
}

fn elements(arr: &str) -> Vec<String> {
    let s: Vec<char> = arr.chars().collect();
    let mut out = Vec::new();
    if s.len() < 2 || s[0] != '[' { return out; }
    let n = s.len(); let mut i = 1;
    while i < n {
        while i < n && (s[i].is_whitespace() || s[i] == ',') { i += 1; }
        if i >= n || s[i] == ']' { break; }
        let v = read_value(&s, i);
        i += v.chars().count();
        out.push(v);
    }
    out
}

// ---- HTTP via system curl -----------------------------------------------

fn url_encode(s: &str) -> String {
    let mut out = String::new();
    for b in s.bytes() {
        match b {
            b'A'..=b'Z' | b'a'..=b'z' | b'0'..=b'9' | b'_' | b'.' | b'~' | b'-' => out.push(b as char),
            _ => out.push_str(&format!("%{:02X}", b)),
        }
    }
    out
}

fn normalize_domain(raw: &str) -> String {
    let mut s = raw.trim().to_string();
    if let Some(p) = s.find("://") { s = s[p + 3..].to_string(); }
    if let Some(p) = s.find('/') { s = s[..p].to_string(); }
    s = s.trim().to_lowercase();
    if let Some(stripped) = s.strip_prefix("www.") { s = stripped.to_string(); }
    s
}

fn snap_limit(n: i64) -> i64 {
    for v in VALID_LIMITS { if n <= v { return v; } }
    VALID_LIMITS[VALID_LIMITS.len() - 1]
}

struct Opts {
    company: bool, etype: String, department: Option<String>, country: Option<String>,
    limit: i64, page: i64, fmt: String,
}

fn fetch(target: &str, label: &str, o: &Opts, key: &str, secret: &str) -> Result<String, String> {
    let mut qs = format!("limit={}&page={}", snap_limit(o.limit), o.page);
    if o.company { qs.push_str(&format!("&company={}", url_encode(target))); }
    else { qs.push_str(&format!("&domain={}", url_encode(label))); }
    if o.etype != "all" { qs.push_str(&format!("&type={}", url_encode(&o.etype))); }
    if let Some(d) = &o.department { qs.push_str(&format!("&department={}", url_encode(d))); }
    if let Some(c) = &o.country { qs.push_str(&format!("&country={}", url_encode(c))); }

    let url = format!("{}?{}", API, qs);
    let out = Command::new("curl")
        .args(["-sS", "--max-time", "30", "-H", &format!("X-Tomba-Key: {}", key),
               "-H", &format!("X-Tomba-Secret: {}", secret), "-H", &format!("User-Agent: {}", UA),
               "-H", "Accept: application/json", &url])
        .output().map_err(|e| format!("curl: {}", e))?;
    if !out.status.success() {
        return Err(format!("curl exited: {}", String::from_utf8_lossy(&out.stderr)));
    }
    Ok(String::from_utf8_lossy(&out.stdout).to_string())
}

fn safe(v: String) -> String { if v.is_empty() { "null".to_string() } else { v } }

fn org_json(org: &str) -> String {
    let loc = raw(org, "location");
    let country = if loc.starts_with('{') { raw(&loc, "country") } else { "null".to_string() };
    let f = |k: &str| safe(raw(org, k));
    format!(
        "{{\n      \"name\": {},\n      \"website_url\": {},\n      \"description\": {},\n      \"industries\": {},\n      \"company_size\": {},\n      \"company_type\": {},\n      \"founded\": {},\n      \"location\": {},\n      \"country\": {},\n      \"phone_number\": {},\n      \"email_pattern\": {},\n      \"social_links\": {},\n      \"revenue\": {},\n      \"accept_all\": {},\n      \"webmail\": {}\n    }}",
        f("organization"), f("website_url"), f("description"), f("industries"), f("company_size"),
        f("company_type"), f("founded"), safe(loc.clone()), safe(country), f("phone_number"),
        f("pattern"), f("social_links"), f("revenue"), f("accept_all"), f("webmail"))
}

fn email_json(e: &str) -> String {
    let vrf = raw(e, "verification");
    let status = if vrf.starts_with('{') { raw(&vrf, "status") } else { "null".to_string() };
    let f = |k: &str| safe(raw(e, k));
    format!(
        "{{\n        \"email\": {},\n        \"first_name\": {},\n        \"last_name\": {},\n        \"full_name\": {},\n        \"position\": {},\n        \"department\": {},\n        \"seniority\": {},\n        \"type\": {},\n        \"score\": {},\n        \"verification_status\": {},\n        \"linkedin\": {},\n        \"twitter\": {},\n        \"phone_number\": {},\n        \"country\": {},\n        \"gender\": {},\n        \"sources_count\": {}\n        }}",
        f("email"), f("first_name"), f("last_name"), f("full_name"), f("position"), f("department"),
        f("seniority"), f("type"), f("score"), safe(status), f("linkedin"), f("twitter"),
        f("phone_number"), f("country"), f("gender"), count_elements(&raw(e, "sources")))
}

fn csv_cell(rawv: &str) -> String {
    if rawv == "null" || rawv.is_empty() { return String::new(); }
    let s = if rawv.starts_with('"') { unquote(rawv) } else { rawv.to_string() };
    if s.contains('"') || s.contains(',') || s.contains('\n') {
        format!("\"{}\"", s.replace('"', "\"\""))
    } else { s }
}

const HELP: &str = "usage: website-email-extractor <domain|website> [...]   (or --company <name>, or pipe domains on stdin)\n\nExtract every public email behind a website, domain, or company.\nPowered by the Tomba Domain Search API — https://tomba.io/domain-search\n\nflags:\n  --company            treat targets as company names, not domains\n  --type T             personal | generic | all (default all)\n  --department D       executive, sales, it, finance, …\n  --country C          ISO country code (US, GB, …)\n  --limit N            5 | 10 | 50 | 100 (default 10)\n  --page N             page number (default 1)\n  --json | --csv       output format (default json)\n\nenv: TOMBA_KEY, TOMBA_SECRET   (free key: https://app.tomba.io/auth/register)";

fn main() {
    let mut envmap: HashMap<String, String> = HashMap::new();
    load_dotenv(&mut envmap);

    let mut o = Opts { company: false, etype: "all".into(), department: None, country: None,
        limit: 10, page: 1, fmt: "json".into() };
    let mut targets: Vec<String> = Vec::new();
    let args: Vec<String> = env::args().skip(1).collect();
    let mut i = 0;
    while i < args.len() {
        match args[i].as_str() {
            "--company" => o.company = true,
            "--type" => { i += 1; o.etype = args.get(i).cloned().unwrap_or_default(); }
            "--department" => { i += 1; o.department = args.get(i).cloned(); }
            "--country" => { i += 1; o.country = args.get(i).cloned(); }
            "--limit" => { i += 1; o.limit = args.get(i).and_then(|x| x.parse().ok()).unwrap_or(10); }
            "--page" => { i += 1; o.page = args.get(i).and_then(|x| x.parse().ok()).unwrap_or(1); }
            "--json" => o.fmt = "json".into(),
            "--csv" => o.fmt = "csv".into(),
            "-h" | "--help" => { println!("{}", HELP); return; }
            a => targets.push(a.to_string()),
        }
        i += 1;
    }

    let key = getenv(&envmap, "TOMBA_KEY");
    let secret = getenv(&envmap, "TOMBA_SECRET");
    if key.is_empty() || secret.is_empty() {
        eprintln!("error: TOMBA_KEY and TOMBA_SECRET must be set (env or .env). Get a free key at https://app.tomba.io/auth/register");
        std::process::exit(1);
    }

    if targets.is_empty() && atty_stdin_is_pipe() {
        let mut buf = String::new();
        if io::stdin().read_to_string(&mut buf).is_ok() {
            for line in buf.lines() {
                let t = line.trim();
                if !t.is_empty() { targets.push(t.to_string()); }
            }
        }
    }
    if targets.is_empty() {
        eprintln!("usage: website-email-extractor <domain|website> [...]  (or --company <name>, or pipe domains on stdin)");
        std::process::exit(1);
    }

    let mut json_results: Vec<String> = Vec::new();
    let mut parsed: Vec<(String, String)> = Vec::new(); // (label, emails-array-raw)
    for t in &targets {
        let label = if o.company { t.clone() } else { normalize_domain(t) };
        match fetch(t, &label, &o, &key, &secret) {
            Ok(body) => {
                let data = raw(&body, "data");
                let org = raw(&data, "organization");
                let emails = raw(&data, "emails");
                let meta = raw(&body, "meta");
                if o.fmt == "csv" {
                    parsed.push((label, emails));
                } else {
                    let mut rb = String::new();
                    rb.push_str("  {\n");
                    rb.push_str(&format!("    \"query\": \"{}\",\n", label.replace('"', "\\\"")));
                    rb.push_str(&format!("    \"organization\": {},\n", org_json(if org.starts_with('{') { &org } else { "{}" })));
                    rb.push_str("    \"emails\": [");
                    let els = elements(&emails);
                    for (k, e) in els.iter().enumerate() {
                        rb.push_str(if k == 0 { "\n" } else { ",\n" });
                        rb.push_str("      ");
                        rb.push_str(&email_json(e));
                    }
                    rb.push_str(if els.is_empty() { "]" } else { "\n    ]" });
                    rb.push_str(",\n");
                    rb.push_str(&format!(
                        "    \"meta\": {{ \"total\": {}, \"page\": {}, \"page_size\": {}, \"total_pages\": {} }}\n  }}",
                        safe(raw(&meta, "total")), safe(raw(&meta, "current")),
                        safe(raw(&meta, "pageSize")), safe(raw(&meta, "total_pages"))));
                    json_results.push(rb);
                }
            }
            Err(e) => eprintln!("# error {}: {}", t, e),
        }
    }

    let stdout = io::stdout();
    let mut out = stdout.lock();
    if o.fmt == "csv" {
        let _ = writeln!(out, "{}", CSV_FIELDS.join(","));
        for (label, emails) in &parsed {
            for e in elements(emails) {
                let vrf = raw(&e, "verification");
                let status = if vrf.starts_with('{') { raw(&vrf, "status") } else { "null".to_string() };
                let vals = [
                    format!("\"{}\"", label), raw(&e, "email"), raw(&e, "first_name"), raw(&e, "last_name"),
                    raw(&e, "full_name"), raw(&e, "position"), raw(&e, "department"), raw(&e, "seniority"),
                    raw(&e, "type"), raw(&e, "score"), status, raw(&e, "linkedin"), raw(&e, "twitter"),
                    raw(&e, "phone_number"), raw(&e, "country"),
                ];
                let cells: Vec<String> = vals.iter().map(|v| csv_cell(v)).collect();
                let _ = writeln!(out, "{}", cells.join(","));
            }
        }
    } else {
        let _ = writeln!(out, "[\n{}\n]", json_results.join(",\n"));
        if json_results.is_empty() { std::process::exit(1); }
    }
    if o.fmt == "csv" && parsed.is_empty() { std::process::exit(1); }
}

fn atty_stdin_is_pipe() -> bool {
    // Treat stdin as a pipe unless it is a terminal. rustc-only: use isatty via libc-free heuristic.
    // We attempt a non-blocking peek by checking if stdin is a tty through the `test -t` convention
    // is unavailable here; default to reading when not a terminal is approximated by env TERM checks.
    // Simplest robust approach without crates: try to detect a tty via /dev/stdin metadata.
    use std::os::unix::fs::FileTypeExt;
    match std::fs::metadata("/dev/stdin") {
        Ok(m) => {
            let ft = m.file_type();
            // A piped/redirected stdin is a FIFO or regular file; a terminal is a char device.
            ft.is_fifo() || ft.is_file() || ft.is_socket()
        }
        Err(_) => false,
    }
}
