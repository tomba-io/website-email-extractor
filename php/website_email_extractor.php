#!/usr/bin/env php
<?php
// Website Email Extractor — PHP (ext-curl + ext-json, no Composer deps).
// Extracts every public email behind a website, domain, or company via the
// Tomba Domain Search API (https://tomba.io/domain-search).
//
//   php website_email_extractor.php stripe.com
//   php website_email_extractor.php --company "Stripe" --limit 50
//   php website_email_extractor.php stripe.com --type personal --department executive --csv
//   cat ../examples/domains.txt | php website_email_extractor.php

const API = 'https://api.tomba.io/v1/domain-search';
const UA = 'website-email-extractor/0.1.0 (+https://github.com/tomba-io)';
const VALID_LIMITS = [5, 10, 50, 100];
const CSV_FIELDS = [
    'query', 'email', 'first_name', 'last_name', 'full_name', 'position',
    'department', 'seniority', 'type', 'score', 'verification_status',
    'linkedin', 'twitter', 'phone_number', 'country',
];

function load_dotenv(): void
{
    $dir = getcwd();
    while (true) {
        $p = $dir . DIRECTORY_SEPARATOR . '.env';
        if (is_file($p)) {
            foreach (file($p, FILE_IGNORE_NEW_LINES | FILE_SKIP_EMPTY_LINES) as $raw) {
                $line = trim($raw);
                if ($line === '' || $line[0] === '#' || !str_contains($line, '=')) {
                    continue;
                }
                [$k, $v] = explode('=', $line, 2);
                $k = trim($k);
                $v = trim(trim($v), "\"'");
                if (getenv($k) === false) {
                    putenv("$k=$v");
                }
            }
            return;
        }
        $parent = dirname($dir);
        if ($parent === $dir) {
            return;
        }
        $dir = $parent;
    }
}

function normalize_domain(string $raw): string
{
    $s = trim($raw);
    if (str_contains($s, '://')) {
        $host = parse_url($s, PHP_URL_HOST);
        if ($host) {
            $s = $host;
        }
    }
    $s = strtolower(trim(explode('/', $s)[0]));
    if (str_starts_with($s, 'www.')) {
        $s = substr($s, 4);
    }
    return $s;
}

function snap_limit(int $n): int
{
    foreach (VALID_LIMITS as $v) {
        if ($n <= $v) {
            return $v;
        }
    }
    return VALID_LIMITS[count(VALID_LIMITS) - 1];
}

function shape_email(array $e): array
{
    return [
        'email' => $e['email'] ?? null,
        'first_name' => $e['first_name'] ?? null,
        'last_name' => $e['last_name'] ?? null,
        'full_name' => $e['full_name'] ?? null,
        'position' => $e['position'] ?? null,
        'department' => $e['department'] ?? null,
        'seniority' => $e['seniority'] ?? null,
        'type' => $e['type'] ?? null,
        'score' => $e['score'] ?? null,
        'verification_status' => $e['verification']['status'] ?? null,
        'linkedin' => $e['linkedin'] ?? null,
        'twitter' => $e['twitter'] ?? null,
        'phone_number' => $e['phone_number'] ?? null,
        'country' => $e['country'] ?? null,
        'gender' => $e['gender'] ?? null,
        'sources_count' => count($e['sources'] ?? []),
    ];
}

function extract_target(string $target, array $o, string $key, string $secret): array
{
    $params = ['limit' => snap_limit($o['limit']), 'page' => $o['page']];
    if ($o['company']) {
        $params['company'] = $target;
        $label = $target;
    } else {
        $d = normalize_domain($target);
        $params['domain'] = $d;
        $label = $d;
    }
    if ($o['type'] && $o['type'] !== 'all') {
        $params['type'] = $o['type'];
    }
    if ($o['department']) {
        $params['department'] = $o['department'];
    }
    if ($o['country']) {
        $params['country'] = $o['country'];
    }

    $ch = curl_init(API . '?' . http_build_query($params));
    curl_setopt_array($ch, [
        CURLOPT_RETURNTRANSFER => true,
        CURLOPT_TIMEOUT => 30,
        CURLOPT_HTTPHEADER => [
            'X-Tomba-Key: ' . $key,
            'X-Tomba-Secret: ' . $secret,
            'User-Agent: ' . UA,
            'Accept: application/json',
        ],
    ]);
    $body = curl_exec($ch);
    if ($body === false) {
        $err = curl_error($ch);
        curl_close($ch);
        throw new RuntimeException($err);
    }
    $status = curl_getinfo($ch, CURLINFO_HTTP_CODE);
    curl_close($ch);
    if ($status >= 400) {
        throw new RuntimeException("http $status: " . substr($body, 0, 200));
    }
    $payload = json_decode($body, true);
    $data = $payload['data'] ?? [];
    $org = $data['organization'] ?? [];
    $meta = $payload['meta'] ?? [];
    $loc = $org['location'] ?? null;

    $emails = array_map('shape_email', $data['emails'] ?? []);
    return [
        'query' => $label,
        'organization' => [
            'name' => $org['organization'] ?? null,
            'website_url' => $org['website_url'] ?? null,
            'description' => $org['description'] ?? null,
            'industries' => $org['industries'] ?? null,
            'company_size' => $org['company_size'] ?? null,
            'company_type' => $org['company_type'] ?? null,
            'founded' => $org['founded'] ?? null,
            'location' => $loc,
            'country' => is_array($loc) ? ($loc['country'] ?? null) : null,
            'phone_number' => $org['phone_number'] ?? null,
            'email_pattern' => $org['pattern'] ?? null,
            'social_links' => $org['social_links'] ?? null,
            'revenue' => $org['revenue'] ?? null,
            'accept_all' => $org['accept_all'] ?? null,
            'webmail' => $org['webmail'] ?? null,
        ],
        'emails' => $emails,
        'meta' => [
            'total' => $meta['total'] ?? null,
            'page' => $meta['current'] ?? null,
            'page_size' => $meta['pageSize'] ?? null,
            'total_pages' => $meta['total_pages'] ?? null,
        ],
    ];
}

function csv_cell($v): string
{
    if ($v === null) {
        return '';
    }
    if (is_bool($v)) {
        return $v ? 'true' : 'false';
    }
    $s = (string) $v;
    if (preg_match('/[",\n]/', $s)) {
        return '"' . str_replace('"', '""', $s) . '"';
    }
    return $s;
}

function to_csv(array $results): string
{
    $lines = [implode(',', CSV_FIELDS)];
    foreach ($results as $r) {
        foreach ($r['emails'] as $e) {
            $row = array_merge(['query' => $r['query']], $e);
            $lines[] = implode(',', array_map(fn ($f) => csv_cell($row[$f] ?? null), CSV_FIELDS));
        }
    }
    return implode("\n", $lines) . "\n";
}

function parse_args(array $argv): array
{
    $o = ['targets' => [], 'company' => false, 'type' => 'all', 'department' => null,
        'country' => null, 'limit' => 10, 'page' => 1, 'fmt' => 'json', 'help' => false];
    for ($i = 0; $i < count($argv); $i++) {
        $a = $argv[$i];
        switch ($a) {
            case '--company': $o['company'] = true; break;
            case '--type': $o['type'] = $argv[++$i] ?? 'all'; break;
            case '--department': $o['department'] = $argv[++$i] ?? null; break;
            case '--country': $o['country'] = $argv[++$i] ?? null; break;
            case '--limit': $o['limit'] = (int) ($argv[++$i] ?? 10); break;
            case '--page': $o['page'] = (int) ($argv[++$i] ?? 1); break;
            case '--json': $o['fmt'] = 'json'; break;
            case '--csv': $o['fmt'] = 'csv'; break;
            case '-h': case '--help': $o['help'] = true; break;
            default: $o['targets'][] = $a;
        }
    }
    return $o;
}

const HELP = <<<TXT
usage: php website_email_extractor.php <domain|website> [...]   (or --company <name>, or pipe domains on stdin)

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
TXT;

function main(array $argv): int
{
    load_dotenv();
    $o = parse_args(array_slice($argv, 1));
    if ($o['help']) {
        fwrite(STDOUT, HELP . "\n");
        return 0;
    }
    $key = trim(getenv('TOMBA_KEY') ?: '');
    $secret = trim(getenv('TOMBA_SECRET') ?: '');
    if ($key === '' || $secret === '') {
        fwrite(STDERR, "error: TOMBA_KEY and TOMBA_SECRET must be set (env or .env). Get a free key at https://app.tomba.io/auth/register\n");
        return 1;
    }
    $targets = $o['targets'];
    if (count($targets) === 0 && stream_isatty(STDIN) === false) {
        while (($line = fgets(STDIN)) !== false) {
            $line = trim($line);
            if ($line !== '') {
                $targets[] = $line;
            }
        }
    }
    if (count($targets) === 0) {
        fwrite(STDERR, "usage: php website_email_extractor.php <domain|website> [...]  (or --company <name>, or pipe domains on stdin)\n");
        return 1;
    }

    $results = [];
    $failed = false;
    foreach ($targets as $t) {
        try {
            $results[] = extract_target($t, $o, $key, $secret);
        } catch (Throwable $exc) {
            fwrite(STDERR, "# error $t: " . $exc->getMessage() . "\n");
            $failed = true;
        }
    }

    if ($o['fmt'] === 'csv') {
        fwrite(STDOUT, to_csv($results));
    } else {
        fwrite(STDOUT, json_encode($results, JSON_PRETTY_PRINT | JSON_UNESCAPED_SLASHES | JSON_UNESCAPED_UNICODE) . "\n");
    }
    return count($results) ? 0 : 1;
}

exit(main($argv));
