#!/usr/bin/env bash
# fetch_search.sh OUT: the offline search file this version of the app starts with, checked.
set -euo pipefail
repo=${REPO:-$(cd "$(dirname "$0")/.." && pwd)}; v=$repo/data-versions.json
curl -fsSL --retry 3 "https://github.com/$(jq -r .search.repo "$v")/releases/download/$(jq -r .search.release "$v")/uk.dmsearch.gz" | gunzip > "$1"
echo "$(jq -r .search.raw_sha256 "$v")  $1" | sha256sum -c
