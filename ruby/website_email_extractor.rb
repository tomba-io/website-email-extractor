#!/usr/bin/env ruby
# frozen_string_literal: true

# Website Email Extractor — Ruby (net/http + json, stdlib only, no gems).
# Extracts every public email behind a website, domain, or company via the
# Tomba Domain Search API (https://tomba.io/domain-search).
#
#   ruby website_email_extractor.rb stripe.com
#   ruby website_email_extractor.rb --company "Stripe" --limit 50
#   ruby website_email_extractor.rb stripe.com --type personal --department executive --csv
#   cat ../examples/domains.txt | ruby website_email_extractor.rb
require 'json'
require 'net/http'
require 'uri'
require 'csv'

API = 'https://api.tomba.io/v1/domain-search'
UA = 'website-email-extractor/0.1.0 (+https://github.com/tomba-io)'
VALID_LIMITS = [5, 10, 50, 100].freeze
CSV_FIELDS = %w[
  query email first_name last_name full_name position department seniority
  type score verification_status linkedin twitter phone_number country
].freeze

def load_dotenv
  dir = Dir.pwd
  loop do
    path = File.join(dir, '.env')
    if File.file?(path)
      File.foreach(path) do |raw|
        line = raw.strip
        next if line.empty? || line.start_with?('#') || !line.include?('=')

        key, val = line.split('=', 2)
        key = key.strip
        val = val.strip.gsub(/\A["']|["']\z/, '')
        ENV[key] = val unless ENV.key?(key)
      end
      return
    end
    parent = File.dirname(dir)
    return if parent == dir

    dir = parent
  end
end

def normalize_domain(raw)
  s = raw.strip
  s = (URI.parse(s).host || s) if s.include?('://')
  s = s.split('/').first.to_s.strip.downcase
  s = s[4..] if s.start_with?('www.')
  s
end

def snap_limit(n)
  VALID_LIMITS.find { |v| n <= v } || VALID_LIMITS.last
end

def shape_email(e)
  {
    'email' => e['email'],
    'first_name' => e['first_name'],
    'last_name' => e['last_name'],
    'full_name' => e['full_name'],
    'position' => e['position'],
    'department' => e['department'],
    'seniority' => e['seniority'],
    'type' => e['type'],
    'score' => e['score'],
    'verification_status' => (e['verification'] || {})['status'],
    'linkedin' => e['linkedin'],
    'twitter' => e['twitter'],
    'phone_number' => e['phone_number'],
    'country' => e['country'],
    'gender' => e['gender'],
    'sources_count' => (e['sources'] || []).length
  }
end

def extract(target, opts, key, secret)
  params = { 'limit' => snap_limit(opts[:limit]).to_s, 'page' => opts[:page].to_s }
  if opts[:company]
    params['company'] = target
    label = target
  else
    label = normalize_domain(target)
    params['domain'] = label
  end
  params['type'] = opts[:type] if opts[:type] && opts[:type] != 'all'
  params['department'] = opts[:department] if opts[:department]
  params['country'] = opts[:country] if opts[:country]

  uri = URI(API)
  uri.query = URI.encode_www_form(params)
  req = Net::HTTP::Get.new(uri)
  req['X-Tomba-Key'] = key
  req['X-Tomba-Secret'] = secret
  req['User-Agent'] = UA
  req['Accept'] = 'application/json'

  resp = Net::HTTP.start(uri.hostname, uri.port, use_ssl: true, read_timeout: 30) { |h| h.request(req) }
  raise "http #{resp.code}: #{resp.body.to_s[0, 200]}" if resp.code.to_i >= 400

  payload = JSON.parse(resp.body)
  data = payload['data'] || {}
  org = data['organization'] || {}
  meta = payload['meta'] || {}
  loc = org['location']

  {
    'query' => label,
    'organization' => {
      'name' => org['organization'],
      'website_url' => org['website_url'],
      'description' => org['description'],
      'industries' => org['industries'],
      'company_size' => org['company_size'],
      'company_type' => org['company_type'],
      'founded' => org['founded'],
      'location' => loc,
      'country' => loc.is_a?(Hash) ? loc['country'] : nil,
      'phone_number' => org['phone_number'],
      'email_pattern' => org['pattern'],
      'social_links' => org['social_links'],
      'revenue' => org['revenue'],
      'accept_all' => org['accept_all'],
      'webmail' => org['webmail']
    },
    'emails' => (data['emails'] || []).map { |e| shape_email(e) },
    'meta' => {
      'total' => meta['total'],
      'page' => meta['current'],
      'page_size' => meta['pageSize'],
      'total_pages' => meta['total_pages']
    }
  }
end

def to_csv(results)
  CSV.generate do |csv|
    csv << CSV_FIELDS
    results.each do |r|
      r['emails'].each do |e|
        row = { 'query' => r['query'] }.merge(e)
        csv << CSV_FIELDS.map { |f| row[f] }
      end
    end
  end
end

def parse_args(argv)
  o = { targets: [], company: false, type: 'all', department: nil,
        country: nil, limit: 10, page: 1, fmt: 'json', help: false }
  i = 0
  while i < argv.length
    case argv[i]
    when '--company' then o[:company] = true
    when '--type' then o[:type] = argv[i += 1]
    when '--department' then o[:department] = argv[i += 1]
    when '--country' then o[:country] = argv[i += 1]
    when '--limit' then o[:limit] = argv[i += 1].to_i
    when '--page' then o[:page] = argv[i += 1].to_i
    when '--json' then o[:fmt] = 'json'
    when '--csv' then o[:fmt] = 'csv'
    when '-h', '--help' then o[:help] = true
    else o[:targets] << argv[i]
    end
    i += 1
  end
  o
end

HELP = <<~TXT
  usage: ruby website_email_extractor.rb <domain|website> [...]   (or --company <name>, or pipe domains on stdin)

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
TXT

def main
  load_dotenv
  o = parse_args(ARGV)
  if o[:help]
    puts HELP
    return 0
  end
  key = (ENV['TOMBA_KEY'] || '').strip
  secret = (ENV['TOMBA_SECRET'] || '').strip
  if key.empty? || secret.empty?
    warn 'error: TOMBA_KEY and TOMBA_SECRET must be set (env or .env). Get a free key at https://app.tomba.io/auth/register'
    return 1
  end
  targets = o[:targets]
  targets = $stdin.read.split("\n").map(&:strip).reject(&:empty?) if targets.empty? && !$stdin.tty?
  if targets.empty?
    warn 'usage: ruby website_email_extractor.rb <domain|website> [...]  (or --company <name>, or pipe domains on stdin)'
    return 1
  end

  results = []
  targets.each do |t|
    results << extract(t, o, key, secret)
  rescue StandardError => e
    warn "# error #{t}: #{e.message}"
  end

  if o[:fmt] == 'csv'
    print to_csv(results)
  else
    puts JSON.pretty_generate(results)
  end
  results.empty? ? 1 : 0
end

exit(main) if $PROGRAM_NAME == __FILE__
