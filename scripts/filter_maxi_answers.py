#!/usr/bin/env python3
"""Drop Maxi equations that never occur as daily answers.

Usage: python3 scripts/filter_maxi_answers.py data/equations_10.txt [--out PATH]

Run on the output of `./generate_maxi --no-pointless-brackets`. Each rule below matches 0 of the
1,372 official Maxi answers (2023-01-20 .. 2026-10-22, data/answers/maxi_answers_history.tsv) while the
expected count under uniform sampling is well above zero; see docs/MAXI_RULES.md.

Order is preserved. The file is rewritten in place unless --out is given.
"""
import re
import sys

RULES = {
    # Also removes the 299 `a op (-b²)` equations whose value our parser gets wrong.
    "bracketed negative (-": r"\(-",
    "bracketed bare number (n)": r"\(\d+\)",
    "nested brackets": r"\(\(|\)\)|\([^)]*\(",
    "two bracket pairs": r"\(.*\(",
    "left side without + - * /": r"^[^-+*/=]*=",
    "right side of 4+ digits": r"=\d{4,}$",
}


def main() -> None:
    args = sys.argv[1:]
    if not args or args[0].startswith("-"):
        sys.exit(__doc__)
    src = args[0]
    out = args[args.index("--out") + 1] if "--out" in args else src
    compiled = {name: re.compile(rx) for name, rx in RULES.items()}
    hits = dict.fromkeys(RULES, 0)
    kept = []
    with open(src, encoding="utf-8") as fh:
        eqs = [line.strip() for line in fh if line.strip()]
    for eq in eqs:
        matched = [name for name, rx in compiled.items() if rx.search(eq)]
        for name in matched:
            hits[name] += 1
        if not matched:
            kept.append(eq)
    with open(out, "w", encoding="utf-8") as fh:
        fh.write("\n".join(kept) + "\n")
    for name, n in hits.items():
        print(f"  {name:28} {n:8}")
    print(f"kept {len(kept)} of {len(eqs)} -> {out}")


if __name__ == "__main__":
    main()
