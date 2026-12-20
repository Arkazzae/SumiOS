#!/bin/sh
# Make a unique TLS identity for one Cardputer. Nothing listens on the host.
# sh tools/portal/portal-tls.sh [microSD root or staging folder] [optional IPv4]
set -eu
umask 077
root=${1:-./SD}
addr=${2:-}
if [ "$#" -gt 2 ] || [ "$root" = / ] || [ -z "$root" ]; then
    echo "Usage: sh portal-tls.sh [card directory] [IPv4]" >&2
    exit 2
fi
if [ -n "$addr" ]; then
    case "$addr" in *[!0-9.]*)
        echo "Expected an IPv4 address" >&2
        exit 2;;
    esac
    printf '%s\n' "$addr" | awk -F. 'NF != 4 { exit 1 }
        { for(i=1;i<=4;i++) if ($i !~ /^[0-9]+$/ || $i>255 || (length($i)>1 && $i~/^0/)) exit 1 }' ||
        { echo "Invalid IPv4 address" >&2; exit 2; }
fi
case "$root" in -*) root="./$root";; esac
dest="$root/accounts"
if [ -L "$dest" ] || [ -e "$dest/portal.key" ] || [ -e "$dest/portal.crt" ] ||
   [ -L "$dest/portal.key" ] || [ -L "$dest/portal.crt" ]; then
    echo "Choose a fresh folder. An existing Portal identity is never replaced." >&2
    exit 1
fi
tmp=$(mktemp -d "${TMPDIR:-/tmp}/sumi-tls.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
trap 'exit 1' INT TERM HUP
cat > "$tmp/req.cnf" <<'CONFIG'
[req]
distinguished_name=subject
prompt=no
x509_extensions=leaf
[subject]
CN=sumi.local
[leaf]
basicConstraints=critical,CA:FALSE
keyUsage=critical,digitalSignature
extendedKeyUsage=serverAuth
subjectAltName=@names
[names]
DNS.1=sumi.local
DNS.2=sumi-2.local
DNS.3=sumi-3.local
CONFIG
if [ -n "$addr" ]; then printf 'IP.1=%s\n' "$addr" >> "$tmp/req.cnf"; fi
openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:prime256v1 -out "$tmp/portal.key"
openssl req -new -x509 -sha256 -days 365 -key "$tmp/portal.key" -config "$tmp/req.cnf" -out "$tmp/portal.crt"
openssl x509 -in "$tmp/portal.crt" -noout -fingerprint -sha256
mkdir -p "$dest"
# Publish the private key first. The device selects HTTPS by certificate presence.
(set -C; cat "$tmp/portal.key" > "$dest/portal.key"; cat "$tmp/portal.crt" > "$dest/portal.crt")
printf 'Keep %s private. Pair at https://sumi.local after checking the fingerprint.\n' "$dest"
