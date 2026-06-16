// Website Email Extractor — Java 11+ (java.net.http; a tiny depth-aware JSON
// value reader, so there are no third-party dependencies).
// Extracts every public email behind a website, domain, or company via the
// Tomba Domain Search API (https://tomba.io/domain-search).
//
//   javac WebsiteEmailExtractor.java
//   java WebsiteEmailExtractor stripe.com
//   java WebsiteEmailExtractor --company "Stripe" --limit 50
//   java WebsiteEmailExtractor stripe.com --type personal --csv
//   cat ../examples/domains.txt | java WebsiteEmailExtractor
import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.net.URI;
import java.net.URLEncoder;
import java.net.http.HttpClient;
import java.net.http.HttpRequest;
import java.net.http.HttpResponse;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.time.Duration;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

public class WebsiteEmailExtractor {
    static final String API = "https://api.tomba.io/v1/domain-search";
    static final String UA = "website-email-extractor/0.1.0 (+https://github.com/tomba-io)";
    static final int[] VALID_LIMITS = {5, 10, 50, 100};
    static final String[] CSV_FIELDS = {
        "query", "email", "first_name", "last_name", "full_name", "position",
        "department", "seniority", "type", "score", "verification_status",
        "linkedin", "twitter", "phone_number", "country"
    };

    static final Map<String, String> ENV = new LinkedHashMap<>();

    static void loadDotenv() {
        Path dir = Paths.get("").toAbsolutePath();
        while (dir != null) {
            Path p = dir.resolve(".env");
            if (Files.isRegularFile(p)) {
                try {
                    for (String raw : Files.readAllLines(p, StandardCharsets.UTF_8)) {
                        String line = raw.trim();
                        if (line.isEmpty() || line.startsWith("#") || !line.contains("=")) continue;
                        int i = line.indexOf('=');
                        String k = line.substring(0, i).trim();
                        String v = line.substring(i + 1).trim();
                        if (v.length() >= 2 && v.charAt(0) == v.charAt(v.length() - 1)
                                && (v.charAt(0) == '"' || v.charAt(0) == '\'')) {
                            v = v.substring(1, v.length() - 1);
                        }
                        ENV.putIfAbsent(k, v); // env wins
                    }
                } catch (Exception ignored) {}
                return;
            }
            dir = dir.getParent();
        }
    }

    static String env(String key) {
        String v = System.getenv(key);
        if (v == null) v = ENV.get(key);
        return v == null ? "" : v.trim();
    }

    // ---- minimal JSON value reading (depth-aware, no deps) -------------------

    /** Read the raw JSON token starting at index i (string/object/array/number/bool/null). */
    static String readValue(String s, int i) {
        int n = s.length();
        while (i < n && Character.isWhitespace(s.charAt(i))) i++;
        if (i >= n) return "null";
        char c = s.charAt(i);
        if (c == '"') {
            int j = i + 1;
            while (j < n) {
                char d = s.charAt(j);
                if (d == '\\') { j += 2; continue; }
                if (d == '"') { j++; break; }
                j++;
            }
            return s.substring(i, j);
        }
        if (c == '{' || c == '[') {
            char open = c, close = (c == '{') ? '}' : ']';
            int depth = 0, j = i; boolean inStr = false;
            while (j < n) {
                char d = s.charAt(j);
                if (inStr) {
                    if (d == '\\') { j += 2; continue; }
                    if (d == '"') inStr = false;
                } else {
                    if (d == '"') inStr = true;
                    else if (d == open) depth++;
                    else if (d == close) { depth--; if (depth == 0) { j++; break; } }
                }
                j++;
            }
            return s.substring(i, j);
        }
        int j = i;
        while (j < n && ",}] \t\r\n".indexOf(s.charAt(j)) < 0) j++;
        return s.substring(i, j).trim();
    }

    /** Raw value for a top-level key inside an object string (depth 1 only). */
    static String raw(String obj, String key) {
        if (obj == null || obj.length() < 2 || obj.charAt(0) != '{') return "null";
        int n = obj.length(), i = 1, depth = 0; boolean inStr = false;
        StringBuilder cur = new StringBuilder();
        for (; i < n; i++) {
            char c = obj.charAt(i);
            if (inStr) {
                if (c == '\\') { cur.append(c).append(i + 1 < n ? obj.charAt(++i) : ' '); continue; }
                if (c == '"') { inStr = false; cur.append(c); continue; }
                cur.append(c);
            } else if (c == '"') { inStr = true; cur.setLength(0); cur.append(c); }
            else if (c == '{' || c == '[') depth++;
            else if (c == '}' || c == ']') depth--;
            else if (c == ':' && depth == 0) {
                String k = unquote(cur.toString());
                if (k.equals(key)) return readValue(obj, i + 1);
            }
        }
        return "null";
    }

    static String unquote(String tok) {
        if (tok.length() >= 2 && tok.charAt(0) == '"' && tok.charAt(tok.length() - 1) == '"') {
            return tok.substring(1, tok.length() - 1).replace("\\\"", "\"").replace("\\\\", "\\")
                    .replace("\\/", "/");
        }
        return tok;
    }

    static int countElements(String arr) {
        if (arr == null || arr.length() < 2 || arr.charAt(0) != '[') return 0;
        int n = arr.length(), depth = 0, count = 0; boolean inStr = false, any = false;
        for (int i = 1; i < n; i++) {
            char c = arr.charAt(i);
            if (inStr) { if (c == '\\') { i++; } else if (c == '"') inStr = false; continue; }
            if (c == '"') { inStr = true; any = true; }
            else if (c == '{' || c == '[') { depth++; any = true; }
            else if (c == '}' || c == ']') depth--;
            else if (c == ',' && depth == 0) count++;
            else if (!Character.isWhitespace(c)) any = true;
        }
        return any ? count + 1 : 0;
    }

    /** Split a JSON array string into its top-level element token strings. */
    static List<String> elements(String arr) {
        List<String> out = new ArrayList<>();
        if (arr == null || arr.length() < 2 || arr.charAt(0) != '[') return out;
        int n = arr.length(), i = 1;
        while (i < n) {
            while (i < n && (Character.isWhitespace(arr.charAt(i)) || arr.charAt(i) == ',')) i++;
            if (i >= n || arr.charAt(i) == ']') break;
            String v = readValue(arr, i);
            out.add(v);
            i += v.length();
        }
        return out;
    }

    // ---- HTTP ---------------------------------------------------------------

    static String normalizeDomain(String raw) {
        String s = raw.trim();
        int p = s.indexOf("://");
        if (p >= 0) s = s.substring(p + 3);
        int slash = s.indexOf('/');
        if (slash >= 0) s = s.substring(0, slash);
        s = s.trim().toLowerCase();
        if (s.startsWith("www.")) s = s.substring(4);
        return s;
    }

    static int snapLimit(int x) {
        for (int v : VALID_LIMITS) if (x <= v) return v;
        return VALID_LIMITS[VALID_LIMITS.length - 1];
    }

    static String enc(String s) { return URLEncoder.encode(s, StandardCharsets.UTF_8); }

    static String fetch(String target, Opts o, String key, String secret) throws Exception {
        StringBuilder qs = new StringBuilder();
        qs.append("limit=").append(snapLimit(o.limit)).append("&page=").append(o.page);
        if (o.company) qs.append("&company=").append(enc(target));
        else qs.append("&domain=").append(enc(o.label));
        if (o.type != null && !o.type.equals("all")) qs.append("&type=").append(enc(o.type));
        if (o.department != null) qs.append("&department=").append(enc(o.department));
        if (o.country != null) qs.append("&country=").append(enc(o.country));

        HttpClient client = HttpClient.newBuilder().connectTimeout(Duration.ofSeconds(30)).build();
        HttpRequest req = HttpRequest.newBuilder(URI.create(API + "?" + qs))
                .header("X-Tomba-Key", key).header("X-Tomba-Secret", secret)
                .header("User-Agent", UA).header("Accept", "application/json")
                .timeout(Duration.ofSeconds(30)).GET().build();
        HttpResponse<String> resp = client.send(req, HttpResponse.BodyHandlers.ofString());
        if (resp.statusCode() >= 400) {
            String b = resp.body();
            throw new RuntimeException("http " + resp.statusCode() + ": " + b.substring(0, Math.min(200, b.length())));
        }
        return resp.body();
    }

    // ---- output -------------------------------------------------------------

    static String orgJson(String org) {
        String loc = raw(org, "location");
        StringBuilder b = new StringBuilder();
        b.append("{\n");
        appendField(b, "name", raw(org, "organization"), false);
        appendField(b, "website_url", raw(org, "website_url"), false);
        appendField(b, "description", raw(org, "description"), false);
        appendField(b, "industries", raw(org, "industries"), false);
        appendField(b, "company_size", raw(org, "company_size"), false);
        appendField(b, "company_type", raw(org, "company_type"), false);
        appendField(b, "founded", raw(org, "founded"), false);
        appendField(b, "location", loc, false);
        appendField(b, "country", loc.startsWith("{") ? raw(loc, "country") : "null", false);
        appendField(b, "phone_number", raw(org, "phone_number"), false);
        appendField(b, "email_pattern", raw(org, "pattern"), false);
        appendField(b, "social_links", raw(org, "social_links"), false);
        appendField(b, "revenue", raw(org, "revenue"), false);
        appendField(b, "accept_all", raw(org, "accept_all"), false);
        appendField(b, "webmail", raw(org, "webmail"), true);
        b.append("    }");
        return b.toString();
    }

    static String emailJson(String e) {
        String vrf = raw(e, "verification");
        String status = vrf.startsWith("{") ? raw(vrf, "status") : "null";
        StringBuilder b = new StringBuilder();
        b.append("{\n");
        appendField(b, "email", raw(e, "email"), false);
        appendField(b, "first_name", raw(e, "first_name"), false);
        appendField(b, "last_name", raw(e, "last_name"), false);
        appendField(b, "full_name", raw(e, "full_name"), false);
        appendField(b, "position", raw(e, "position"), false);
        appendField(b, "department", raw(e, "department"), false);
        appendField(b, "seniority", raw(e, "seniority"), false);
        appendField(b, "type", raw(e, "type"), false);
        appendField(b, "score", raw(e, "score"), false);
        appendField(b, "verification_status", status, false);
        appendField(b, "linkedin", raw(e, "linkedin"), false);
        appendField(b, "twitter", raw(e, "twitter"), false);
        appendField(b, "phone_number", raw(e, "phone_number"), false);
        appendField(b, "country", raw(e, "country"), false);
        appendField(b, "gender", raw(e, "gender"), false);
        appendField(b, "sources_count", String.valueOf(countElements(raw(e, "sources"))), true);
        b.append("        }");
        return b.toString();
    }

    static void appendField(StringBuilder b, String key, String rawVal, boolean last) {
        b.append("      \"").append(key).append("\": ").append(rawVal == null || rawVal.isEmpty() ? "null" : rawVal);
        b.append(last ? "\n" : ",\n");
    }

    static String csvCell(String rawVal) {
        if (rawVal == null || rawVal.equals("null") || rawVal.isEmpty()) return "";
        String s = rawVal.startsWith("\"") ? unquote(rawVal) : rawVal;
        if (s.indexOf('"') >= 0 || s.indexOf(',') >= 0 || s.indexOf('\n') >= 0) {
            return "\"" + s.replace("\"", "\"\"") + "\"";
        }
        return s;
    }

    public static void main(String[] args) throws Exception {
        loadDotenv();
        Opts o = new Opts();
        List<String> targets = new ArrayList<>();
        for (int i = 0; i < args.length; i++) {
            switch (args[i]) {
                case "--company": o.company = true; break;
                case "--type": o.type = args[++i]; break;
                case "--department": o.department = args[++i]; break;
                case "--country": o.country = args[++i]; break;
                case "--limit": o.limit = Integer.parseInt(args[++i]); break;
                case "--page": o.page = Integer.parseInt(args[++i]); break;
                case "--json": o.fmt = "json"; break;
                case "--csv": o.fmt = "csv"; break;
                case "-h": case "--help": System.out.println(HELP); return;
                default: targets.add(args[i]);
            }
        }
        String key = env("TOMBA_KEY"), secret = env("TOMBA_SECRET");
        if (key.isEmpty() || secret.isEmpty()) {
            System.err.println("error: TOMBA_KEY and TOMBA_SECRET must be set (env or .env). Get a free key at https://app.tomba.io/auth/register");
            System.exit(1);
        }
        if (targets.isEmpty() && System.console() == null) {
            try (BufferedReader r = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8))) {
                String line;
                while ((line = r.readLine()) != null) { line = line.trim(); if (!line.isEmpty()) targets.add(line); }
            }
        }
        if (targets.isEmpty()) {
            System.err.println("usage: java WebsiteEmailExtractor <domain|website> [...]  (or --company <name>, or pipe domains on stdin)");
            System.exit(1);
        }

        List<String> resultsJson = new ArrayList<>();
        List<String[]> resultsParsed = new ArrayList<>(); // [query, emailsArrayRaw]
        for (String t : targets) {
            o.label = o.company ? t : normalizeDomain(t);
            try {
                String body = fetch(t, o, key, secret);
                String data = raw(body, "data");
                String org = raw(data, "organization");
                String emails = raw(data, "emails");
                String meta = raw(body, "meta");
                if (o.fmt.equals("csv")) {
                    resultsParsed.add(new String[]{o.label, emails});
                } else {
                    StringBuilder rb = new StringBuilder();
                    rb.append("  {\n");
                    rb.append("    \"query\": \"").append(o.label.replace("\"", "\\\"")).append("\",\n");
                    rb.append("    \"organization\": ").append(orgJson(org.startsWith("{") ? org : "{}")).append(",\n");
                    rb.append("    \"emails\": [");
                    List<String> els = elements(emails);
                    for (int k = 0; k < els.size(); k++) {
                        rb.append(k == 0 ? "\n" : ",\n").append("      ").append(emailJson(els.get(k)));
                    }
                    rb.append(els.isEmpty() ? "]" : "\n    ]").append(",\n");
                    rb.append("    \"meta\": {")
                      .append(" \"total\": ").append(safe(raw(meta, "total")))
                      .append(", \"page\": ").append(safe(raw(meta, "current")))
                      .append(", \"page_size\": ").append(safe(raw(meta, "pageSize")))
                      .append(", \"total_pages\": ").append(safe(raw(meta, "total_pages")))
                      .append(" }\n  }");
                    resultsJson.add(rb.toString());
                }
            } catch (Exception ex) {
                System.err.println("# error " + t + ": " + ex.getMessage());
            }
        }

        if (o.fmt.equals("csv")) {
            StringBuilder out = new StringBuilder(String.join(",", CSV_FIELDS)).append("\n");
            for (String[] r : resultsParsed) {
                for (String e : elements(r[1])) {
                    String vrf = raw(e, "verification");
                    String status = vrf.startsWith("{") ? raw(vrf, "status") : "null";
                    String[] vals = {
                        "\"" + r[0] + "\"", raw(e, "email"), raw(e, "first_name"), raw(e, "last_name"),
                        raw(e, "full_name"), raw(e, "position"), raw(e, "department"), raw(e, "seniority"),
                        raw(e, "type"), raw(e, "score"), status, raw(e, "linkedin"), raw(e, "twitter"),
                        raw(e, "phone_number"), raw(e, "country")
                    };
                    List<String> cells = new ArrayList<>();
                    for (String v : vals) cells.add(csvCell(v));
                    out.append(String.join(",", cells)).append("\n");
                }
            }
            System.out.print(out);
        } else {
            System.out.println("[\n" + String.join(",\n", resultsJson) + "\n]");
        }
        if (resultsJson.isEmpty() && resultsParsed.isEmpty()) System.exit(1);
    }

    static String safe(String v) { return (v == null || v.isEmpty()) ? "null" : v; }

    static class Opts {
        boolean company = false;
        String type = "all", department = null, country = null, label = "", fmt = "json";
        int limit = 10, page = 1;
    }

    static final String HELP =
        "usage: java WebsiteEmailExtractor <domain|website> [...]   (or --company <name>, or pipe domains on stdin)\n\n" +
        "Extract every public email behind a website, domain, or company.\n" +
        "Powered by the Tomba Domain Search API — https://tomba.io/domain-search\n\n" +
        "flags:\n" +
        "  --company            treat targets as company names, not domains\n" +
        "  --type T             personal | generic | all (default all)\n" +
        "  --department D       executive, sales, it, finance, …\n" +
        "  --country C          ISO country code (US, GB, …)\n" +
        "  --limit N            5 | 10 | 50 | 100 (default 10)\n" +
        "  --page N             page number (default 1)\n" +
        "  --json | --csv       output format (default json)\n\n" +
        "env: TOMBA_KEY, TOMBA_SECRET   (free key: https://app.tomba.io/auth/register)";
}
