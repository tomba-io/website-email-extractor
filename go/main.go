// Website Email Extractor — Go (standard library only, no SDK).
//
// Extracts every public email behind a website, domain, or company via the
// Tomba Domain Search API (https://tomba.io/domain-search). main.go is a
// complete, working reference for calling the Tomba REST API from Go.
//
//	go run . stripe.com
//	go run . --company "Stripe" --limit 50
//	go run . stripe.com --type personal --department executive --csv
//	cat ../examples/domains.txt | go run .
package main

import (
	"context"
	"encoding/csv"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"os"
	"strconv"
	"strings"
	"time"
)

const (
	version = "0.1.0"
	api     = "https://api.tomba.io/v1/domain-search"
	ua      = "website-email-extractor/0.1.0 (+https://github.com/tomba-io)"
)

var validLimits = []int{5, 10, 50, 100}

var csvFields = []string{
	"query", "email", "first_name", "last_name", "full_name", "position",
	"department", "seniority", "type", "score", "verification_status",
	"linkedin", "twitter", "phone_number", "country",
}

type options struct {
	company    bool
	emailType  string
	department string
	country    string
	limit      int
	page       int
	format     string // json | csv
}

func loadDotenv() {
	dir, _ := os.Getwd()
	for {
		p := dir + string(os.PathSeparator) + ".env"
		if data, err := os.ReadFile(p); err == nil {
			for _, raw := range strings.Split(string(data), "\n") {
				line := strings.TrimSpace(raw)
				if line == "" || strings.HasPrefix(line, "#") || !strings.Contains(line, "=") {
					continue
				}
				k, v, _ := strings.Cut(line, "=")
				k, v = strings.TrimSpace(k), strings.TrimSpace(v)
				v = strings.Trim(v, `"'`)
				if _, ok := os.LookupEnv(k); !ok {
					os.Setenv(k, v)
				}
			}
			return
		}
		parent := parentDir(dir)
		if parent == dir {
			return
		}
		dir = parent
	}
}

func parentDir(dir string) string {
	i := strings.LastIndexByte(dir, os.PathSeparator)
	if i <= 0 {
		return dir
	}
	return dir[:i]
}

func normalizeDomain(raw string) string {
	s := strings.TrimSpace(raw)
	if strings.Contains(s, "://") {
		if u, err := url.Parse(s); err == nil && u.Host != "" {
			s = u.Host
		}
	}
	if i := strings.IndexByte(s, '/'); i >= 0 {
		s = s[:i]
	}
	s = strings.ToLower(strings.TrimSpace(s))
	return strings.TrimPrefix(s, "www.")
}

func snapLimit(n int) int {
	for _, v := range validLimits {
		if n <= v {
			return v
		}
	}
	return validLimits[len(validLimits)-1]
}

type apiResp struct {
	Data struct {
		Organization map[string]any `json:"organization"`
		Emails       []map[string]any `json:"emails"`
	} `json:"data"`
	Meta map[string]any `json:"meta"`
}

type result struct {
	Query        string           `json:"query"`
	Organization map[string]any   `json:"organization"`
	Emails       []map[string]any `json:"emails"`
	Meta         map[string]any   `json:"meta"`
}

func extract(ctx context.Context, hc *http.Client, target string, o options, key, secret string) (result, error) {
	v := url.Values{"limit": {strconv.Itoa(snapLimit(o.limit))}, "page": {strconv.Itoa(o.page)}}
	var label string
	if o.company {
		v.Set("company", target)
		label = target
	} else {
		d := normalizeDomain(target)
		v.Set("domain", d)
		label = d
	}
	if o.emailType != "" && o.emailType != "all" {
		v.Set("type", o.emailType)
	}
	if o.department != "" {
		v.Set("department", o.department)
	}
	if o.country != "" {
		v.Set("country", o.country)
	}

	req, err := http.NewRequestWithContext(ctx, http.MethodGet, api+"?"+v.Encode(), nil)
	if err != nil {
		return result{}, err
	}
	req.Header.Set("X-Tomba-Key", key)
	req.Header.Set("X-Tomba-Secret", secret)
	req.Header.Set("Accept", "application/json")
	req.Header.Set("User-Agent", ua)

	resp, err := hc.Do(req)
	if err != nil {
		return result{}, err
	}
	defer resp.Body.Close()
	body, _ := io.ReadAll(resp.Body)
	if resp.StatusCode >= 400 {
		return result{}, fmt.Errorf("http %d: %s", resp.StatusCode, truncate(string(body), 200))
	}
	var ar apiResp
	if err := json.Unmarshal(body, &ar); err != nil {
		return result{}, fmt.Errorf("parse response: %w", err)
	}
	return result{
		Query:        label,
		Organization: shapeOrg(ar.Data.Organization),
		Emails:       shapeEmails(ar.Data.Emails),
		Meta:         shapeMeta(ar.Meta),
	}, nil
}

func shapeOrg(org map[string]any) map[string]any {
	if org == nil {
		org = map[string]any{}
	}
	var country any
	if loc, ok := org["location"].(map[string]any); ok {
		country = loc["country"]
	}
	return map[string]any{
		"name":          org["organization"],
		"website_url":   org["website_url"],
		"description":   org["description"],
		"industries":    org["industries"],
		"company_size":  org["company_size"],
		"company_type":  org["company_type"],
		"founded":       org["founded"],
		"location":      org["location"],
		"country":       country,
		"phone_number":  org["phone_number"],
		"email_pattern": org["pattern"],
		"social_links":  org["social_links"],
		"revenue":       org["revenue"],
		"accept_all":    org["accept_all"],
		"webmail":       org["webmail"],
	}
}

func shapeEmails(in []map[string]any) []map[string]any {
	out := make([]map[string]any, 0, len(in))
	for _, e := range in {
		var status any
		if vrf, ok := e["verification"].(map[string]any); ok {
			status = vrf["status"]
		}
		sources := 0
		if s, ok := e["sources"].([]any); ok {
			sources = len(s)
		}
		out = append(out, map[string]any{
			"email":               e["email"],
			"first_name":          e["first_name"],
			"last_name":           e["last_name"],
			"full_name":           e["full_name"],
			"position":            e["position"],
			"department":          e["department"],
			"seniority":           e["seniority"],
			"type":                e["type"],
			"score":               e["score"],
			"verification_status": status,
			"linkedin":            e["linkedin"],
			"twitter":             e["twitter"],
			"phone_number":        e["phone_number"],
			"country":             e["country"],
			"gender":              e["gender"],
			"sources_count":       sources,
		})
	}
	return out
}

func shapeMeta(m map[string]any) map[string]any {
	if m == nil {
		m = map[string]any{}
	}
	return map[string]any{
		"total":       m["total"],
		"page":        m["current"],
		"page_size":   m["pageSize"],
		"total_pages": m["total_pages"],
	}
}

func cell(v any) string {
	if v == nil {
		return ""
	}
	switch t := v.(type) {
	case string:
		return t
	case float64:
		if t == float64(int64(t)) {
			return strconv.FormatInt(int64(t), 10)
		}
		return strconv.FormatFloat(t, 'f', -1, 64)
	case bool:
		return strconv.FormatBool(t)
	default:
		return fmt.Sprintf("%v", t)
	}
}

func writeCSV(w io.Writer, results []result) error {
	cw := csv.NewWriter(w)
	if err := cw.Write(csvFields); err != nil {
		return err
	}
	for _, r := range results {
		for _, e := range r.Emails {
			row := make([]string, len(csvFields))
			for i, f := range csvFields {
				if f == "query" {
					row[i] = r.Query
				} else {
					row[i] = cell(e[f])
				}
			}
			if err := cw.Write(row); err != nil {
				return err
			}
		}
	}
	cw.Flush()
	return cw.Error()
}

func truncate(s string, n int) string {
	if len(s) <= n {
		return s
	}
	return s[:n] + "…"
}

const help = `usage: website-email-extractor <domain|website> [...]   (or --company <name>, or pipe domains on stdin)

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

env: TOMBA_KEY, TOMBA_SECRET   (free key: https://app.tomba.io/auth/register)`

func parseArgs(argv []string) (options, []string, bool) {
	o := options{emailType: "all", limit: 10, page: 1, format: "json"}
	var targets []string
	for i := 0; i < len(argv); i++ {
		a := argv[i]
		next := func() string {
			if i+1 < len(argv) {
				i++
				return argv[i]
			}
			return ""
		}
		switch a {
		case "--company":
			o.company = true
		case "--type":
			o.emailType = next()
		case "--department":
			o.department = next()
		case "--country":
			o.country = next()
		case "--limit":
			o.limit, _ = strconv.Atoi(next())
		case "--page":
			o.page, _ = strconv.Atoi(next())
		case "--json":
			o.format = "json"
		case "--csv":
			o.format = "csv"
		case "-h", "--help":
			return o, targets, true
		default:
			targets = append(targets, a)
		}
	}
	return o, targets, false
}

func run() int {
	loadDotenv()
	o, targets, wantHelp := parseArgs(os.Args[1:])
	if wantHelp {
		fmt.Println(help)
		return 0
	}
	key := strings.TrimSpace(os.Getenv("TOMBA_KEY"))
	secret := strings.TrimSpace(os.Getenv("TOMBA_SECRET"))
	if key == "" || secret == "" {
		fmt.Fprintln(os.Stderr, "error: TOMBA_KEY and TOMBA_SECRET must be set (env or .env). Get a free key at https://app.tomba.io/auth/register")
		return 1
	}
	if len(targets) == 0 {
		if fi, _ := os.Stdin.Stat(); (fi.Mode() & os.ModeCharDevice) == 0 {
			data, _ := io.ReadAll(os.Stdin)
			for _, line := range strings.Split(string(data), "\n") {
				if t := strings.TrimSpace(line); t != "" {
					targets = append(targets, t)
				}
			}
		}
	}
	if len(targets) == 0 {
		fmt.Fprintln(os.Stderr, "usage: website-email-extractor <domain|website> [...]  (or --company <name>, or pipe domains on stdin)")
		return 1
	}

	ctx := context.Background()
	hc := &http.Client{Timeout: 30 * time.Second}
	results := make([]result, 0, len(targets))
	failed := false
	for _, t := range targets {
		r, err := extract(ctx, hc, t, o, key, secret)
		if err != nil {
			fmt.Fprintf(os.Stderr, "# error %s: %v\n", t, err)
			failed = true
			continue
		}
		results = append(results, r)
	}

	if o.format == "csv" {
		if err := writeCSV(os.Stdout, results); err != nil {
			fmt.Fprintln(os.Stderr, "# csv error:", err)
			return 1
		}
	} else {
		enc := json.NewEncoder(os.Stdout)
		enc.SetIndent("", "  ")
		enc.SetEscapeHTML(false)
		if err := enc.Encode(results); err != nil {
			fmt.Fprintln(os.Stderr, "# json error:", err)
			return 1
		}
	}
	if len(results) == 0 {
		return 1
	}
	_ = failed
	return 0
}

func main() { os.Exit(run()) }
