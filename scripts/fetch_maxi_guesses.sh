#!/usr/bin/env bash
# Download the Maxi guess list to data/maxi_guesses.txt (not tracked; ~25 MB).
#
# Source: pedrokkrause/Nerdle-Equations maxi_equations.txt, pinned. All 2,197,321 lines pass the
# web game's own validity check, and it contains every equation in data/equations_10.txt plus
# guesses that can never be answers (e.g. starting with "(" or holding "(-b²)"). See docs/MAXI_RULES.md.
set -euo pipefail
cd "$(dirname "$0")/.."
REV=d5e18d22dd41f93426b90a601735d87e5771f9de
SHA256=be6e883dd848344242d97e91f13535b3aa5a64b7d7f680e5eb84948647c26ccc
OUT=data/maxi_guesses.txt
tmp=$(mktemp)
trap 'rm -f "$tmp"' EXIT
curl -fsSL "https://raw.githubusercontent.com/pedrokkrause/Nerdle-Equations/$REV/maxi_equations.txt" -o "$tmp"
echo "$SHA256  $tmp" | sha256sum -c --quiet
tr -d '\r' < "$tmp" | grep -v '^$' > "$OUT"
echo "wrote $(wc -l < "$OUT") guesses to $OUT"
