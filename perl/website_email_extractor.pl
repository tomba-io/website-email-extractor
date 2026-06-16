#!/usr/bin/env perl
# Website Email Extractor — Perl (core HTTP::Tiny + JSON::PP, no CPAN needed).
# Extracts every public email behind a website, domain, or company via the
# Tomba Domain Search API (https://tomba.io/domain-search).
#
#   perl website_email_extractor.pl stripe.com
#   perl website_email_extractor.pl --company "Stripe" --limit 50
#   perl website_email_extractor.pl stripe.com --type personal --department executive --csv
#   cat ../examples/domains.txt | perl website_email_extractor.pl
use strict;
use warnings;
use utf8;
use HTTP::Tiny;
use JSON::PP;
use File::Spec;
use File::Basename qw(dirname);
use Cwd qw(getcwd);

binmode(STDOUT, ':encoding(UTF-8)');
binmode(STDERR, ':encoding(UTF-8)');

my $API = 'https://api.tomba.io/v1/domain-search';
my $UA  = 'website-email-extractor/0.1.0 (+https://github.com/tomba-io)';
my @VALID_LIMITS = (5, 10, 50, 100);
my @CSV_FIELDS = qw(
    query email first_name last_name full_name position department seniority
    type score verification_status linkedin twitter phone_number country
);

sub load_dotenv {
    my $dir = getcwd();
    while (1) {
        my $path = File::Spec->catfile($dir, '.env');
        if (-f $path) {
            open my $fh, '<', $path or return;
            while (my $raw = <$fh>) {
                $raw =~ s/^\s+|\s+$//g;
                next if $raw eq '' || $raw =~ /^#/ || index($raw, '=') < 0;
                my ($k, $v) = split /=/, $raw, 2;
                $k =~ s/^\s+|\s+$//g;
                $v =~ s/^\s+|\s+$//g;
                $v =~ s/^(["'])(.*)\1$/$2/;
                $ENV{$k} //= $v;    # env wins
            }
            close $fh;
            return;
        }
        my $up = dirname($dir);
        last if $up eq $dir;
        $dir = $up;
    }
}

sub url_encode {
    my ($s) = @_;
    $s =~ s/([^A-Za-z0-9_.~-])/sprintf('%%%02X', ord($1))/ge;
    return $s;
}

sub normalize_domain {
    my ($raw) = @_;
    my $s = $raw;
    $s =~ s/^\s+|\s+$//g;
    $s =~ s{^[a-z]+://}{}i;     # strip scheme
    $s =~ s{/.*$}{};            # strip path
    $s = lc $s;
    $s =~ s/^www\.//;
    return $s;
}

sub snap_limit {
    my ($n) = @_;
    for my $v (@VALID_LIMITS) { return $v if $n <= $v; }
    return $VALID_LIMITS[-1];
}

sub shape_email {
    my ($e) = @_;
    return {
        email       => $e->{email},
        first_name  => $e->{first_name},
        last_name   => $e->{last_name},
        full_name   => $e->{full_name},
        position    => $e->{position},
        department  => $e->{department},
        seniority   => $e->{seniority},
        type        => $e->{type},
        score       => $e->{score},
        verification_status => (ref $e->{verification} eq 'HASH' ? $e->{verification}{status} : undef),
        linkedin    => $e->{linkedin},
        twitter     => $e->{twitter},
        phone_number=> $e->{phone_number},
        country     => $e->{country},
        gender      => $e->{gender},
        sources_count => (ref $e->{sources} eq 'ARRAY' ? scalar @{$e->{sources}} : 0),
    };
}

sub extract {
    my ($target, $o, $key, $secret) = @_;
    my %params = (limit => snap_limit($o->{limit}), page => $o->{page});
    my $label;
    if ($o->{company}) { $params{company} = $target; $label = $target; }
    else { $label = normalize_domain($target); $params{domain} = $label; }
    $params{type} = $o->{type} if $o->{type} && $o->{type} ne 'all';
    $params{department} = $o->{department} if $o->{department};
    $params{country} = $o->{country} if $o->{country};

    my $qs = join '&', map { "$_=" . url_encode($params{$_}) } sort keys %params;
    my $http = HTTP::Tiny->new(timeout => 30);
    my $resp = $http->get("$API?$qs", {
        headers => {
            'X-Tomba-Key'    => $key,
            'X-Tomba-Secret' => $secret,
            'User-Agent'     => $UA,
            'Accept'         => 'application/json',
        },
    });
    die "http $resp->{status}: " . substr($resp->{content} // '', 0, 200) . "\n"
        unless $resp->{success};

    my $payload = decode_json($resp->{content});
    my $data = $payload->{data} || {};
    my $org  = $data->{organization} || {};
    my $meta = $payload->{meta} || {};
    my $loc  = $org->{location};

    return {
        query => $label,
        organization => {
            name         => $org->{organization},
            website_url  => $org->{website_url},
            description  => $org->{description},
            industries   => $org->{industries},
            company_size => $org->{company_size},
            company_type => $org->{company_type},
            founded      => $org->{founded},
            location     => $loc,
            country      => (ref $loc eq 'HASH' ? $loc->{country} : undef),
            phone_number => $org->{phone_number},
            email_pattern=> $org->{pattern},
            social_links => $org->{social_links},
            revenue      => $org->{revenue},
            accept_all   => $org->{accept_all},
            webmail      => $org->{webmail},
        },
        emails => [ map { shape_email($_) } @{ $data->{emails} || [] } ],
        meta => {
            total       => $meta->{total},
            page        => $meta->{current},
            page_size   => $meta->{pageSize},
            total_pages => $meta->{total_pages},
        },
    };
}

sub csv_cell {
    my ($v) = @_;
    return '' unless defined $v;
    if (JSON::PP::is_bool($v)) { return $v ? 'true' : 'false'; }
    my $s = "$v";
    if ($s =~ /[",\n]/) { $s =~ s/"/""/g; return "\"$s\""; }
    return $s;
}

sub to_csv {
    my ($results) = @_;
    my @lines = (join ',', @CSV_FIELDS);
    for my $r (@$results) {
        for my $e (@{ $r->{emails} }) {
            my %row = (%$e, query => $r->{query});
            push @lines, join ',', map { csv_cell($row{$_}) } @CSV_FIELDS;
        }
    }
    return (join "\n", @lines) . "\n";
}

my $HELP = <<'TXT';
usage: perl website_email_extractor.pl <domain|website> [...]   (or --company <name>, or pipe domains on stdin)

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

sub parse_args {
    my @argv = @_;
    my %o = (targets => [], company => 0, type => 'all', department => undef,
        country => undef, limit => 10, page => 1, fmt => 'json', help => 0);
    while (@argv) {
        my $a = shift @argv;
        if    ($a eq '--company')    { $o{company} = 1; }
        elsif ($a eq '--type')       { $o{type} = shift @argv; }
        elsif ($a eq '--department') { $o{department} = shift @argv; }
        elsif ($a eq '--country')    { $o{country} = shift @argv; }
        elsif ($a eq '--limit')      { $o{limit} = int(shift @argv); }
        elsif ($a eq '--page')       { $o{page} = int(shift @argv); }
        elsif ($a eq '--json')       { $o{fmt} = 'json'; }
        elsif ($a eq '--csv')        { $o{fmt} = 'csv'; }
        elsif ($a eq '-h' || $a eq '--help') { $o{help} = 1; }
        else  { push @{ $o{targets} }, $a; }
    }
    return \%o;
}

sub main {
    load_dotenv();
    my $o = parse_args(@ARGV);
    if ($o->{help}) { print $HELP; return 0; }
    my $key    = $ENV{TOMBA_KEY}    // ''; $key =~ s/^\s+|\s+$//g;
    my $secret = $ENV{TOMBA_SECRET} // ''; $secret =~ s/^\s+|\s+$//g;
    if ($key eq '' || $secret eq '') {
        print STDERR "error: TOMBA_KEY and TOMBA_SECRET must be set (env or .env). Get a free key at https://app.tomba.io/auth/register\n";
        return 1;
    }
    my @targets = @{ $o->{targets} };
    if (!@targets && !-t STDIN) {
        while (my $line = <STDIN>) {
            $line =~ s/^\s+|\s+$//g;
            push @targets, $line if $line ne '';
        }
    }
    if (!@targets) {
        print STDERR "usage: perl website_email_extractor.pl <domain|website> [...]  (or --company <name>, or pipe domains on stdin)\n";
        return 1;
    }

    my @results;
    for my $t (@targets) {
        my $r = eval { extract($t, $o, $key, $secret) };
        if ($@) { my $msg = $@; $msg =~ s/\s+$//; print STDERR "# error $t: $msg\n"; next; }
        push @results, $r;
    }

    if ($o->{fmt} eq 'csv') {
        print to_csv(\@results);
    } else {
        print JSON::PP->new->utf8(0)->pretty->canonical->encode(\@results);
    }
    return @results ? 0 : 1;
}

exit(main());
