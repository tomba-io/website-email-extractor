// Website Email Extractor — C++17 (no libraries; HTTPS via the system `curl`,
// JSON read with a tiny depth-aware token reader).
// Extracts every public email behind a website, domain, or company via the
// Tomba Domain Search API (https://tomba.io/domain-search).
//
//   c++ -std=c++17 -O2 -o website-email-extractor website_email_extractor.cpp
//   ./website-email-extractor stripe.com
//   ./website-email-extractor --company "Stripe" --limit 50
//   ./website-email-extractor stripe.com --type personal --csv
//   cat ../examples/domains.txt | ./website-email-extractor
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

const std::string API = "https://api.tomba.io/v1/domain-search";
const std::string UA = "website-email-extractor/0.1.0 (+https://github.com/tomba-io)";
const std::array<int, 4> VALID_LIMITS = {5, 10, 50, 100};
const std::vector<std::string> CSV_FIELDS = {
    "query", "email", "first_name", "last_name", "full_name", "position",
    "department", "seniority", "type", "score", "verification_status",
    "linkedin", "twitter", "phone_number", "country"};

std::string trim(const std::string &s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) a++;
    while (b > a && std::isspace((unsigned char)s[b - 1])) b--;
    return s.substr(a, b - a);
}

void load_dotenv() {
    char cwd[4096];
    if (!getcwd(cwd, sizeof cwd)) return;
    std::string dir = cwd;
    for (;;) {
        std::ifstream f(dir + "/.env");
        if (f) {
            std::string line;
            while (std::getline(f, line)) {
                std::string s = trim(line);
                if (s.empty() || s[0] == '#' || s.find('=') == std::string::npos) continue;
                auto eq = s.find('=');
                std::string k = trim(s.substr(0, eq));
                std::string v = trim(s.substr(eq + 1));
                if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front())
                    v = v.substr(1, v.size() - 2);
                if (getenv(k.c_str()) == nullptr) setenv(k.c_str(), v.c_str(), 1);
            }
            return;
        }
        auto slash = dir.find_last_of('/');
        if (slash == std::string::npos || slash == 0) return;
        dir = dir.substr(0, slash);
    }
}

std::string env(const std::string &k) {
    const char *v = getenv(k.c_str());
    return v ? trim(v) : "";
}

// ---- minimal JSON token reading -----------------------------------------

size_t skip_ws(const std::string &s, size_t i) {
    while (i < s.size() && std::isspace((unsigned char)s[i])) i++;
    return i;
}

size_t value_end(const std::string &s, size_t i) {
    i = skip_ws(s, i);
    if (i >= s.size()) return i;
    char c = s[i];
    if (c == '"') {
        size_t j = i + 1;
        while (j < s.size()) {
            if (s[j] == '\\') { j += 2; continue; }
            if (s[j] == '"') { j++; break; }
            j++;
        }
        return j;
    }
    if (c == '{' || c == '[') {
        char close = (c == '{') ? '}' : ']';
        int depth = 0; bool instr = false; size_t j = i;
        while (j < s.size()) {
            char d = s[j];
            if (instr) {
                if (d == '\\') { j += 2; continue; }
                if (d == '"') instr = false;
            } else if (d == '"') instr = true;
            else if (d == c) depth++;
            else if (d == close) { depth--; if (depth == 0) { j++; break; } }
            j++;
        }
        return j;
    }
    size_t j = i;
    while (j < s.size() && std::string(",}] \t\r\n").find(s[j]) == std::string::npos) j++;
    return j;
}

std::string raw(const std::string &obj, const std::string &key) {
    if (obj.size() < 2 || obj[0] != '{') return "null";
    size_t i = 1; int depth = 0;
    while (i < obj.size()) {
        char c = obj[i];
        if (c == '"' && depth == 0) {
            size_t ks = i, ke = value_end(obj, i);
            size_t j = skip_ws(obj, ke);
            if (j < obj.size() && obj[j] == ':') {
                if (ke >= ks + 2 && obj.compare(ks + 1, ke - ks - 2, key) == 0) {
                    size_t vs = skip_ws(obj, j + 1), ve = value_end(obj, vs);
                    return obj.substr(vs, ve - vs);
                }
                i = j + 1;
                continue;
            }
            i = ke;
            continue;
        }
        if (c == '"') { i = value_end(obj, i); continue; }
        if (c == '{' || c == '[') depth++;
        else if (c == '}' || c == ']') depth--;
        i++;
    }
    return "null";
}

int count_elements(const std::string &arr) {
    if (arr.size() < 2 || arr[0] != '[') return 0;
    int depth = 0, count = 0; bool any = false, instr = false;
    for (size_t i = 1; i < arr.size(); i++) {
        char c = arr[i];
        if (instr) { if (c == '\\') i++; else if (c == '"') instr = false; continue; }
        if (c == '"') { instr = true; any = true; }
        else if (c == '{' || c == '[') { depth++; any = true; }
        else if (c == '}' || c == ']') depth--;
        else if (c == ',' && depth == 0) count++;
        else if (!std::isspace((unsigned char)c)) any = true;
    }
    return any ? count + 1 : 0;
}

std::vector<std::string> elements(const std::string &arr) {
    std::vector<std::string> out;
    if (arr.size() < 2 || arr[0] != '[') return out;
    size_t i = 1;
    while (i < arr.size()) {
        i = skip_ws(arr, i);
        if (i < arr.size() && arr[i] == ',') { i++; continue; }
        if (i >= arr.size() || arr[i] == ']') break;
        size_t ve = value_end(arr, i);
        out.push_back(arr.substr(i, ve - i));
        i = ve;
    }
    return out;
}

std::string unquote(const std::string &tok) {
    if (tok.size() >= 2 && tok.front() == '"' && tok.back() == '"') {
        std::string out;
        for (size_t i = 1; i + 1 < tok.size(); i++) {
            if (tok[i] == '\\' && i + 2 < tok.size()) {
                char n = tok[++i];
                out += (n == '/') ? '/' : (n == 'n' ? ' ' : n);
            } else out += tok[i];
        }
        return out;
    }
    return tok;
}

// ---- HTTP via system curl -----------------------------------------------

std::string sq(const std::string &s) {
    std::string out = "'";
    for (char c : s) { if (c == '\'') out += "'\\''"; else out += c; }
    return out + "'";
}

std::string url_encode(const std::string &s) {
    std::ostringstream o;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '_' || c == '.' || c == '~' || c == '-') o << c;
        else o << '%' << std::uppercase << std::hex << (int)c;
    }
    return o.str();
}

std::string normalize_domain(const std::string &raw_in) {
    std::string s = trim(raw_in);
    auto p = s.find("://");
    if (p != std::string::npos) s = s.substr(p + 3);
    auto slash = s.find('/');
    if (slash != std::string::npos) s = s.substr(0, slash);
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
    if (s.rfind("www.", 0) == 0) s = s.substr(4);
    return trim(s);
}

int snap_limit(int n) {
    for (int v : VALID_LIMITS) if (n <= v) return v;
    return VALID_LIMITS.back();
}

std::optional<std::string> http_get(const std::string &url, const std::string &key, const std::string &secret) {
    std::string cmd = "curl -sS --max-time 30 -H 'X-Tomba-Key: '" + sq(key) +
        " -H 'X-Tomba-Secret: '" + sq(secret) + " -H 'User-Agent: " + UA +
        "' -H 'Accept: application/json' " + sq(url);
    FILE *p = popen(cmd.c_str(), "r");
    if (!p) return std::nullopt;
    std::string out;
    char buf[8192];
    size_t r;
    while ((r = fread(buf, 1, sizeof buf, p)) > 0) out.append(buf, r);
    pclose(p);
    return out;
}

std::string nz(const std::string &v) { return v.empty() ? "null" : v; }

std::string org_json(const std::string &org) {
    std::string loc = raw(org, "location");
    std::string country = (!loc.empty() && loc[0] == '{') ? raw(loc, "country") : "null";
    auto f = [&](const std::string &k) { return nz(raw(org, k)); };
    std::ostringstream o;
    o << "{\n      \"name\": " << f("organization")
      << ",\n      \"website_url\": " << f("website_url")
      << ",\n      \"description\": " << f("description")
      << ",\n      \"industries\": " << f("industries")
      << ",\n      \"company_size\": " << f("company_size")
      << ",\n      \"company_type\": " << f("company_type")
      << ",\n      \"founded\": " << f("founded")
      << ",\n      \"location\": " << nz(loc)
      << ",\n      \"country\": " << nz(country)
      << ",\n      \"phone_number\": " << f("phone_number")
      << ",\n      \"email_pattern\": " << f("pattern")
      << ",\n      \"social_links\": " << f("social_links")
      << ",\n      \"revenue\": " << f("revenue")
      << ",\n      \"accept_all\": " << f("accept_all")
      << ",\n      \"webmail\": " << f("webmail") << "\n    }";
    return o.str();
}

std::string email_json(const std::string &e) {
    std::string vrf = raw(e, "verification");
    std::string status = (!vrf.empty() && vrf[0] == '{') ? raw(vrf, "status") : "null";
    auto f = [&](const std::string &k) { return nz(raw(e, k)); };
    std::ostringstream o;
    o << "{\n        \"email\": " << f("email")
      << ",\n        \"first_name\": " << f("first_name")
      << ",\n        \"last_name\": " << f("last_name")
      << ",\n        \"full_name\": " << f("full_name")
      << ",\n        \"position\": " << f("position")
      << ",\n        \"department\": " << f("department")
      << ",\n        \"seniority\": " << f("seniority")
      << ",\n        \"type\": " << f("type")
      << ",\n        \"score\": " << f("score")
      << ",\n        \"verification_status\": " << nz(status)
      << ",\n        \"linkedin\": " << f("linkedin")
      << ",\n        \"twitter\": " << f("twitter")
      << ",\n        \"phone_number\": " << f("phone_number")
      << ",\n        \"country\": " << f("country")
      << ",\n        \"gender\": " << f("gender")
      << ",\n        \"sources_count\": " << count_elements(raw(e, "sources")) << "\n        }";
    return o.str();
}

std::string csv_cell(const std::string &rawv) {
    if (rawv == "null" || rawv.empty()) return "";
    std::string s = (!rawv.empty() && rawv[0] == '"') ? unquote(rawv) : rawv;
    if (s.find_first_of("\",\n") != std::string::npos) {
        std::string e = "\"";
        for (char c : s) { if (c == '"') e += '"'; e += c; }
        return e + "\"";
    }
    return s;
}

const char *HELP =
    "usage: website-email-extractor <domain|website> [...]   (or --company <name>, or pipe domains on stdin)\n\n"
    "Extract every public email behind a website, domain, or company.\n"
    "Powered by the Tomba Domain Search API — https://tomba.io/domain-search\n\n"
    "flags:\n"
    "  --company            treat targets as company names, not domains\n"
    "  --type T             personal | generic | all (default all)\n"
    "  --department D       executive, sales, it, finance, …\n"
    "  --country C          ISO country code (US, GB, …)\n"
    "  --limit N            5 | 10 | 50 | 100 (default 10)\n"
    "  --page N             page number (default 1)\n"
    "  --json | --csv       output format (default json)\n\n"
    "env: TOMBA_KEY, TOMBA_SECRET   (free key: https://app.tomba.io/auth/register)";

}  // namespace

int main(int argc, char **argv) {
    load_dotenv();
    bool company = false, csv = false;
    int limit = 10, page = 1;
    std::string etype = "all", dept, country;
    std::vector<std::string> targets;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--company") company = true;
        else if (a == "--type" && i + 1 < argc) etype = argv[++i];
        else if (a == "--department" && i + 1 < argc) dept = argv[++i];
        else if (a == "--country" && i + 1 < argc) country = argv[++i];
        else if (a == "--limit" && i + 1 < argc) limit = std::atoi(argv[++i]);
        else if (a == "--page" && i + 1 < argc) page = std::atoi(argv[++i]);
        else if (a == "--json") csv = false;
        else if (a == "--csv") csv = true;
        else if (a == "-h" || a == "--help") { std::cout << HELP << "\n"; return 0; }
        else targets.push_back(a);
    }

    std::string key = env("TOMBA_KEY"), secret = env("TOMBA_SECRET");
    if (key.empty() || secret.empty()) {
        std::cerr << "error: TOMBA_KEY and TOMBA_SECRET must be set (env or .env). Get a free key at https://app.tomba.io/auth/register\n";
        return 1;
    }

    if (targets.empty() && !isatty(0)) {
        std::string line;
        while (std::getline(std::cin, line)) {
            std::string t = trim(line);
            if (!t.empty()) targets.push_back(t);
        }
    }
    if (targets.empty()) {
        std::cerr << "usage: website-email-extractor <domain|website> [...]  (or --company <name>, or pipe domains on stdin)\n";
        return 1;
    }

    std::ostringstream out;
    bool ok = false;
    if (csv) {
        for (size_t i = 0; i < CSV_FIELDS.size(); i++) out << CSV_FIELDS[i] << (i + 1 < CSV_FIELDS.size() ? "," : "\n");
    } else {
        out << "[\n";
    }
    bool first_result = true;

    for (const auto &t : targets) {
        std::string label = company ? t : normalize_domain(t);
        std::string qs = "limit=" + std::to_string(snap_limit(limit)) + "&page=" + std::to_string(page);
        qs += company ? ("&company=" + url_encode(t)) : ("&domain=" + url_encode(label));
        if (etype != "all") qs += "&type=" + url_encode(etype);
        if (!dept.empty()) qs += "&department=" + url_encode(dept);
        if (!country.empty()) qs += "&country=" + url_encode(country);

        auto body = http_get(API + "?" + qs, key, secret);
        if (!body) { std::cerr << "# error " << t << ": curl failed\n"; continue; }
        std::string data = raw(*body, "data");
        std::string org = raw(data, "organization");
        std::string emails = raw(data, "emails");
        std::string meta = raw(*body, "meta");
        ok = true;

        if (csv) {
            const std::vector<std::string> fields = {"email", "first_name", "last_name", "full_name",
                "position", "department", "seniority", "type", "score", "", "linkedin", "twitter",
                "phone_number", "country"};
            for (const auto &e : elements(emails)) {
                std::string vrf = raw(e, "verification");
                std::string status = (!vrf.empty() && vrf[0] == '{') ? raw(vrf, "status") : "null";
                out << csv_cell("\"" + label + "\"");
                for (size_t fi = 0; fi < fields.size(); fi++) {
                    out << ",";
                    out << csv_cell(fields[fi].empty() ? status : raw(e, fields[fi]));
                }
                out << "\n";
            }
        } else {
            if (!first_result) out << ",\n";
            first_result = false;
            out << "  {\n    \"query\": \"" << label << "\",\n    \"organization\": "
                << org_json(org.size() && org[0] == '{' ? org : "{}") << ",\n    \"emails\": [";
            auto els = elements(emails);
            for (size_t k = 0; k < els.size(); k++)
                out << (k == 0 ? "\n      " : ",\n      ") << email_json(els[k]);
            out << (els.empty() ? "]" : "\n    ]");
            out << ",\n    \"meta\": { \"total\": " << nz(raw(meta, "total"))
                << ", \"page\": " << nz(raw(meta, "current"))
                << ", \"page_size\": " << nz(raw(meta, "pageSize"))
                << ", \"total_pages\": " << nz(raw(meta, "total_pages")) << " }\n  }";
        }
    }

    if (!csv) out << "\n]\n";
    std::cout << out.str();
    return ok ? 0 : 1;
}
