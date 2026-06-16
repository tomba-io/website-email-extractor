/* Website Email Extractor — C99 (no libraries; HTTPS via the system `curl`,
 * JSON read with a tiny depth-aware token reader).
 * Extracts every public email behind a website, domain, or company via the
 * Tomba Domain Search API (https://tomba.io/domain-search).
 *
 *   cc -O2 -o website-email-extractor website_email_extractor.c
 *   ./website-email-extractor stripe.com
 *   ./website-email-extractor --company "Stripe" --limit 50
 *   ./website-email-extractor stripe.com --type personal --csv
 *   cat ../examples/domains.txt | ./website-email-extractor
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define UA "website-email-extractor/0.1.0 (+https://github.com/tomba-io)"
#define API "https://api.tomba.io/v1/domain-search"

static const char *CSV_FIELDS =
    "query,email,first_name,last_name,full_name,position,department,seniority,"
    "type,score,verification_status,linkedin,twitter,phone_number,country";

/* ---- env / .env --------------------------------------------------------- */

static void set_if_absent(const char *k, const char *v) {
    if (getenv(k) == NULL) setenv(k, v, 1);
}

static void load_dotenv(void) {
    char dir[4096];
    if (!getcwd(dir, sizeof dir)) return;
    for (;;) {
        char path[4200];
        snprintf(path, sizeof path, "%s/.env", dir);
        FILE *f = fopen(path, "r");
        if (f) {
            char line[4096];
            while (fgets(line, sizeof line, f)) {
                char *s = line;
                while (*s && isspace((unsigned char)*s)) s++;
                size_t len = strlen(s);
                while (len && isspace((unsigned char)s[len - 1])) s[--len] = 0;
                if (*s == 0 || *s == '#' || !strchr(s, '=')) continue;
                char *eq = strchr(s, '=');
                *eq = 0;
                char *k = s, *v = eq + 1;
                while (*k && isspace((unsigned char)*k)) k++;
                while (*v && isspace((unsigned char)*v)) v++;
                size_t vl = strlen(v);
                if (vl >= 2 && (v[0] == '"' || v[0] == '\'') && v[vl - 1] == v[0]) {
                    v[vl - 1] = 0; v++;
                }
                set_if_absent(k, v);
            }
            fclose(f);
            return;
        }
        char *slash = strrchr(dir, '/');
        if (!slash || slash == dir) return;
        *slash = 0;
    }
}

/* ---- minimal JSON token reading ----------------------------------------- */

static size_t skip_ws(const char *s, size_t i) {
    while (s[i] && isspace((unsigned char)s[i])) i++;
    return i;
}

/* End (exclusive) index of the JSON value beginning at i. */
static size_t value_end(const char *s, size_t i) {
    i = skip_ws(s, i);
    char c = s[i];
    if (c == '"') {
        size_t j = i + 1;
        while (s[j]) {
            if (s[j] == '\\') { j += 2; continue; }
            if (s[j] == '"') { j++; break; }
            j++;
        }
        return j;
    }
    if (c == '{' || c == '[') {
        char close = (c == '{') ? '}' : ']';
        int depth = 0, instr = 0;
        size_t j = i;
        while (s[j]) {
            char d = s[j];
            if (instr) {
                if (d == '\\') { j += 2; continue; }
                if (d == '"') instr = 0;
            } else if (d == '"') instr = 1;
            else if (d == c) depth++;
            else if (d == close) { depth--; if (depth == 0) { j++; break; } }
            j++;
        }
        return j;
    }
    size_t j = i;
    while (s[j] && !strchr(",}] \t\r\n", s[j])) j++;
    return j;
}

static char *dup_range(const char *s, size_t a, size_t b) {
    size_t n = b - a;
    char *out = malloc(n + 1);
    memcpy(out, s + a, n);
    out[n] = 0;
    return out;
}

/* Raw JSON value (malloc'd) for a top-level key inside object `obj`; "null" if missing. */
static char *raw(const char *obj, const char *key) {
    if (!obj || obj[0] != '{') return strdup("null");
    size_t n = strlen(obj), i = 1, klen = strlen(key);
    int depth = 0;
    while (i < n) {
        char c = obj[i];
        if (c == '"' && depth == 0) {
            size_t ks = i, ke = value_end(obj, i);
            size_t j = skip_ws(obj, ke);
            if (obj[j] == ':') {
                if ((ke - ks - 2) == klen && memcmp(obj + ks + 1, key, klen) == 0) {
                    size_t vs = skip_ws(obj, j + 1), ve = value_end(obj, vs);
                    return dup_range(obj, vs, ve);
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
    return strdup("null");
}

static int count_elements(const char *arr) {
    if (!arr || arr[0] != '[') return 0;
    size_t n = strlen(arr), i = 1;
    int depth = 0, count = 0, any = 0, instr = 0;
    for (; i < n; i++) {
        char c = arr[i];
        if (instr) { if (c == '\\') { i++; } else if (c == '"') instr = 0; continue; }
        if (c == '"') { instr = 1; any = 1; }
        else if (c == '{' || c == '[') { depth++; any = 1; }
        else if (c == '}' || c == ']') depth--;
        else if (c == ',' && depth == 0) count++;
        else if (!isspace((unsigned char)c)) any = 1;
    }
    return any ? count + 1 : 0;
}

/* ---- output helpers ----------------------------------------------------- */

static const char *nz(const char *v) { return (v && *v) ? v : "null"; }

static void print_csv_cell(const char *rawv, int last) {
    if (!rawv || strcmp(rawv, "null") == 0 || *rawv == 0) { fputs(last ? "" : ",", stdout); if (last) fputc('\n', stdout); return; }
    /* unquote if it is a JSON string */
    char *buf = NULL;
    const char *s;
    if (rawv[0] == '"') {
        size_t L = strlen(rawv);
        buf = malloc(L);
        size_t o = 0;
        for (size_t i = 1; i + 1 < L; i++) {
            if (rawv[i] == '\\' && i + 1 < L) { i++; if (rawv[i] == '/') buf[o++] = '/'; else if (rawv[i] == 'n') buf[o++] = ' '; else buf[o++] = rawv[i]; }
            else buf[o++] = rawv[i];
        }
        buf[o] = 0;
        s = buf;
    } else s = rawv;
    int needq = strpbrk(s, "\",\n") != NULL;
    if (needq) {
        fputc('"', stdout);
        for (const char *p = s; *p; p++) { if (*p == '"') fputc('"', stdout); fputc(*p, stdout); }
        fputc('"', stdout);
    } else fputs(s, stdout);
    free(buf);
    fputs(last ? "\n" : ",", stdout);
}

static void emit_org(const char *org) {
    char *loc = raw(org, "location");
    char *country = (loc[0] == '{') ? raw(loc, "country") : strdup("null");
    char *name = raw(org, "organization"), *web = raw(org, "website_url"), *desc = raw(org, "description");
    char *ind = raw(org, "industries"), *size = raw(org, "company_size"), *ctype = raw(org, "company_type");
    char *found = raw(org, "founded"), *phone = raw(org, "phone_number"), *pat = raw(org, "pattern");
    char *soc = raw(org, "social_links"), *rev = raw(org, "revenue"), *acc = raw(org, "accept_all"), *web2 = raw(org, "webmail");
    printf("{\n      \"name\": %s,\n      \"website_url\": %s,\n      \"description\": %s,\n"
           "      \"industries\": %s,\n      \"company_size\": %s,\n      \"company_type\": %s,\n"
           "      \"founded\": %s,\n      \"location\": %s,\n      \"country\": %s,\n"
           "      \"phone_number\": %s,\n      \"email_pattern\": %s,\n      \"social_links\": %s,\n"
           "      \"revenue\": %s,\n      \"accept_all\": %s,\n      \"webmail\": %s\n    }",
           nz(name), nz(web), nz(desc), nz(ind), nz(size), nz(ctype), nz(found), nz(loc), nz(country),
           nz(phone), nz(pat), nz(soc), nz(rev), nz(acc), nz(web2));
    free(loc); free(country); free(name); free(web); free(desc); free(ind); free(size);
    free(ctype); free(found); free(phone); free(pat); free(soc); free(rev); free(acc); free(web2);
}

static void emit_email(const char *e) {
    char *vrf = raw(e, "verification");
    char *status = (vrf[0] == '{') ? raw(vrf, "status") : strdup("null");
    char *src = raw(e, "sources");
    char *em = raw(e, "email"), *fn = raw(e, "first_name"), *ln = raw(e, "last_name");
    char *full = raw(e, "full_name"), *pos = raw(e, "position"), *dep = raw(e, "department");
    char *sen = raw(e, "seniority"), *ty = raw(e, "type"), *sc = raw(e, "score");
    char *li = raw(e, "linkedin"), *tw = raw(e, "twitter"), *ph = raw(e, "phone_number");
    char *co = raw(e, "country"), *ge = raw(e, "gender");
    printf("{\n        \"email\": %s,\n        \"first_name\": %s,\n        \"last_name\": %s,\n"
           "        \"full_name\": %s,\n        \"position\": %s,\n        \"department\": %s,\n"
           "        \"seniority\": %s,\n        \"type\": %s,\n        \"score\": %s,\n"
           "        \"verification_status\": %s,\n        \"linkedin\": %s,\n        \"twitter\": %s,\n"
           "        \"phone_number\": %s,\n        \"country\": %s,\n        \"gender\": %s,\n"
           "        \"sources_count\": %d\n        }",
           nz(em), nz(fn), nz(ln), nz(full), nz(pos), nz(dep), nz(sen), nz(ty), nz(sc), nz(status),
           nz(li), nz(tw), nz(ph), nz(co), nz(ge), count_elements(src));
    free(vrf); free(status); free(src); free(em); free(fn); free(ln); free(full); free(pos);
    free(dep); free(sen); free(ty); free(sc); free(li); free(tw); free(ph); free(co); free(ge);
}

/* ---- HTTP via system curl ----------------------------------------------- */

static void sq(char *dst, size_t cap, const char *src) { /* shell single-quote */
    size_t o = 0;
    if (o < cap) dst[o++] = '\'';
    for (const char *p = src; *p && o + 4 < cap; p++) {
        if (*p == '\'') { dst[o++] = '\''; dst[o++] = '\\'; dst[o++] = '\''; dst[o++] = '\''; }
        else dst[o++] = *p;
    }
    if (o < cap) dst[o++] = '\'';
    dst[o < cap ? o : cap - 1] = 0;
}

static void url_encode(char *dst, size_t cap, const char *src) {
    size_t o = 0;
    for (const char *p = src; *p && o + 3 < cap; p++) {
        unsigned char c = (unsigned char)*p;
        if (isalnum(c) || c == '_' || c == '.' || c == '~' || c == '-') dst[o++] = c;
        else { snprintf(dst + o, cap - o, "%%%02X", c); o += 3; }
    }
    dst[o] = 0;
}

static char *http_get(const char *url, const char *key, const char *secret) {
    char qk[1024], qs[1024], qurl[8192], cmd[12000];
    sq(qk, sizeof qk, key); sq(qs, sizeof qs, secret); sq(qurl, sizeof qurl, url);
    snprintf(cmd, sizeof cmd,
        "curl -sS --max-time 30 -H 'X-Tomba-Key: '%s -H 'X-Tomba-Secret: '%s "
        "-H 'User-Agent: %s' -H 'Accept: application/json' %s", qk, qs, UA, qurl);
    FILE *p = popen(cmd, "r");
    if (!p) return NULL;
    size_t cap = 65536, len = 0;
    char *buf = malloc(cap);
    size_t r;
    while ((r = fread(buf + len, 1, cap - len, p)) > 0) {
        len += r;
        if (len + 4096 > cap) { cap *= 2; buf = realloc(buf, cap); }
    }
    pclose(p);
    buf[len] = 0;
    return buf;
}

static void normalize_domain(char *out, size_t cap, const char *raw_in) {
    char tmp[2048];
    snprintf(tmp, sizeof tmp, "%s", raw_in);
    char *s = tmp;
    while (*s && isspace((unsigned char)*s)) s++;
    char *scheme = strstr(s, "://");
    if (scheme) s = scheme + 3;
    char *slash = strchr(s, '/');
    if (slash) *slash = 0;
    for (char *p = s; *p; p++) *p = (char)tolower((unsigned char)*p);
    if (strncmp(s, "www.", 4) == 0) s += 4;
    /* rtrim */
    size_t L = strlen(s);
    while (L && isspace((unsigned char)s[L - 1])) s[--L] = 0;
    snprintf(out, cap, "%s", s);
}

static int snap_limit(int n) {
    int v[] = {5, 10, 50, 100};
    for (int i = 0; i < 4; i++) if (n <= v[i]) return v[i];
    return 100;
}

static const char *HELP =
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

int main(int argc, char **argv) {
    load_dotenv();
    int company = 0, limit = 10, page = 1, csv = 0;
    const char *etype = "all", *dept = NULL, *country = NULL;
    char *targets[1024];
    int nt = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--company")) company = 1;
        else if (!strcmp(a, "--type") && i + 1 < argc) etype = argv[++i];
        else if (!strcmp(a, "--department") && i + 1 < argc) dept = argv[++i];
        else if (!strcmp(a, "--country") && i + 1 < argc) country = argv[++i];
        else if (!strcmp(a, "--limit") && i + 1 < argc) limit = atoi(argv[++i]);
        else if (!strcmp(a, "--page") && i + 1 < argc) page = atoi(argv[++i]);
        else if (!strcmp(a, "--json")) csv = 0;
        else if (!strcmp(a, "--csv")) csv = 1;
        else if (!strcmp(a, "-h") || !strcmp(a, "--help")) { puts(HELP); return 0; }
        else if (nt < 1024) targets[nt++] = (char *)a;
    }

    const char *key = getenv("TOMBA_KEY"), *secret = getenv("TOMBA_SECRET");
    if (!key || !*key || !secret || !*secret) {
        fprintf(stderr, "error: TOMBA_KEY and TOMBA_SECRET must be set (env or .env). Get a free key at https://app.tomba.io/auth/register\n");
        return 1;
    }

    char stdin_targets[256][2048];
    if (nt == 0 && !isatty(0)) {
        char line[2048];
        while (fgets(line, sizeof line, stdin) && nt < 256) {
            char *s = line;
            while (*s && isspace((unsigned char)*s)) s++;
            size_t L = strlen(s);
            while (L && isspace((unsigned char)s[L - 1])) s[--L] = 0;
            if (*s) { snprintf(stdin_targets[nt], 2048, "%s", s); targets[nt] = stdin_targets[nt]; nt++; }
        }
    }
    if (nt == 0) {
        fprintf(stderr, "usage: website-email-extractor <domain|website> [...]  (or --company <name>, or pipe domains on stdin)\n");
        return 1;
    }

    if (csv) printf("%s\n", CSV_FIELDS);
    else printf("[\n");

    int emitted = 0, ok = 0;
    for (int t = 0; t < nt; t++) {
        char label[2048];
        if (company) snprintf(label, sizeof label, "%s", targets[t]);
        else normalize_domain(label, sizeof label, targets[t]);

        char enc[3072], url[8192], extra[1024] = "";
        url_encode(enc, sizeof enc, company ? targets[t] : label);
        char encType[400] = "", encDept[800] = "", encCountry[400] = "";
        if (strcmp(etype, "all") != 0) { char e[128]; url_encode(e, sizeof e, etype); snprintf(encType, sizeof encType, "&type=%s", e); }
        if (dept) { char e[256]; url_encode(e, sizeof e, dept); snprintf(encDept, sizeof encDept, "&department=%s", e); }
        if (country) { char e[64]; url_encode(e, sizeof e, country); snprintf(encCountry, sizeof encCountry, "&country=%s", e); }
        snprintf(extra, sizeof extra, "%s%s%s", encType, encDept, encCountry);
        snprintf(url, sizeof url, "%s?%s=%s&limit=%d&page=%d%s",
                 API, company ? "company" : "domain", enc, snap_limit(limit), page, extra);

        char *body = http_get(url, key, secret);
        if (!body) { fprintf(stderr, "# error %s: curl failed\n", targets[t]); continue; }

        char *data = raw(body, "data");
        char *org = raw(data, "organization");
        char *emails = raw(data, "emails");
        char *meta = raw(body, "meta");
        ok = 1;

        if (csv) {
            const char *fields[] = {"email", "first_name", "last_name", "full_name", "position",
                "department", "seniority", "type", "score", NULL, "linkedin", "twitter",
                "phone_number", "country"};
            if (emails[0] == '[') {
                size_t n = strlen(emails), i = 1;
                while (i < n) {
                    i = skip_ws(emails, i);
                    if (emails[i] == ',') { i++; continue; }
                    if (emails[i] == ']' || emails[i] == 0) break;
                    size_t ve = value_end(emails, i);
                    char *e = dup_range(emails, i, ve);
                    i = ve;
                    /* query */
                    printf("\"%s\",", label);
                    char *vrf = raw(e, "verification");
                    char *status = (vrf[0] == '{') ? raw(vrf, "status") : strdup("null");
                    for (int fi = 0; fi < 14; fi++) {
                        char *val = fields[fi] ? raw(e, fields[fi]) : strdup(status);
                        print_csv_cell(val, fi == 13);
                        free(val);
                    }
                    free(vrf); free(status); free(e);
                }
            }
        } else {
            if (emitted) printf(",\n");
            emitted = 1;
            printf("  {\n    \"query\": \"%s\",\n    \"organization\": ", label);
            emit_org(org[0] == '{' ? org : "{}");
            printf(",\n    \"emails\": [");
            int first = 1;
            if (emails[0] == '[') {
                size_t n = strlen(emails), i = 1;
                while (i < n) {
                    i = skip_ws(emails, i);
                    if (emails[i] == ',') { i++; continue; }
                    if (emails[i] == ']' || emails[i] == 0) break;
                    size_t ve = value_end(emails, i);
                    char *e = dup_range(emails, i, ve);
                    i = ve;
                    printf(first ? "\n      " : ",\n      ");
                    first = 0;
                    emit_email(e);
                    free(e);
                }
            }
            printf(first ? "]" : "\n    ]");
            char *tot = raw(meta, "total"), *cur = raw(meta, "current");
            char *psz = raw(meta, "pageSize"), *tp = raw(meta, "total_pages");
            printf(",\n    \"meta\": { \"total\": %s, \"page\": %s, \"page_size\": %s, \"total_pages\": %s }\n  }",
                   nz(tot), nz(cur), nz(psz), nz(tp));
            free(tot); free(cur); free(psz); free(tp);
        }
        free(data); free(org); free(emails); free(meta); free(body);
    }

    if (!csv) printf("\n]\n");
    if (!ok) return 1;
    (void)emitted;
    return 0;
}
