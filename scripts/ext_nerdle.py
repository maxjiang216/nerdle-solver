#!/usr/bin/env python3
"""Reference implementation of the extended Nerdle variant (docs/EXT_RULES.md).

Two independent counters, to cross-check each other:
  dp     grammar DP over value multisets: (class, length) -> {value: count}
  brute  every tile string of the LHS length, parsed and evaluated

  python3 scripts/ext_nerdle.py dp 5 6 7 8 [--strict]
  python3 scripts/ext_nerdle.py brute 5 6 [--strict] [--list]

Tiles: 0-9 . + - * / ^ ! ( ) | =
"""

import argparse
import itertools
import math
import sys
import time
from collections import defaultdict
from fractions import Fraction

GUARD_BITS = 4096  # wider values become BIG, see EXT_RULES.md
FACT_MAX = 400     # 400! is ~2886 bits

# A value is a Fraction, None (invalid), UNK (unresolved) or a BIG: ("B", sign, is_int), a
# nonzero value too wide to compute: huge (999!, 9^999) or tiny (1/999!, 2^-9999). sign is
# +1 / -1 / 0 (unknown); is_int True means known to be an integer (so it is huge). A BIG can
# never be a short RHS, and with at most 8 LHS tiles it only comes back to a short value
# through x*0, 0/x, x^0, 1^n, 0^n, (-1)^n, which are exact below. Anything else that a BIG
# cannot settle is UNK; counts of BIG and UNK LHS are reported.
UNK = "UNK"

TILES = "0123456789.+-*/^!()|"


# ---------------------------------------------------------------------------
# Arithmetic
# ---------------------------------------------------------------------------

def is_big(v):
    return type(v) is tuple


def is_int(v):
    return v[2] if is_big(v) else v.denominator == 1


def sign(v):
    if is_big(v):
        return v[1]
    return (v > 0) - (v < 0)


def _guard(v):
    if v.numerator.bit_length() > GUARD_BITS or v.denominator.bit_length() > GUARD_BITS:
        return ("B", sign(v), v.denominator == 1)
    return v


def op_add(a, b):
    if UNK in (a, b) or (is_big(a) and is_big(b)):
        return UNK
    if is_big(b):
        a, b = b, a
    if not is_big(a):
        return _guard(a + b)
    if b == 0:
        return a
    # a known-integer BIG is huge, so it keeps its sign; a tiny one would not
    return ("B", a[1] if a[2] else 0, a[2] and b.denominator == 1)


def op_neg(a):
    if a == UNK:
        return UNK
    return ("B", -a[1], a[2]) if is_big(a) else -a


def op_sub(a, b):
    return op_add(a, op_neg(b))


def op_mul(a, b):
    if UNK not in (a, b) and Fraction(0) in (a, b):
        return Fraction(0)
    if UNK in (a, b):
        return UNK
    if is_big(a) or is_big(b):
        return ("B", sign(a) * sign(b), is_int(a) and is_int(b))
    return _guard(a * b)


def op_div(a, b):
    if UNK in (a, b):
        return UNK
    if not is_big(b) and b == 0:
        return None
    if not is_big(a) and a == 0:
        return Fraction(0)
    if is_big(a) or is_big(b):
        return ("B", sign(a) * sign(b), False)
    return _guard(a / b)


def _pow_int(a, positive):
    """is_int of a^p for a small Fraction a and an integer p of the given sign."""
    return a.denominator == 1 if positive else abs(a.numerator) == 1


def op_pow(a, b):
    if UNK in (a, b):
        return UNK
    if is_big(b):
        if is_big(a) or not b[2] or b[1] == 0:
            return UNK  # exponent may be fractional (invalid) or of unknown sign
        if a == 0:
            return Fraction(0) if b[1] > 0 else None
        if a == 1:
            return Fraction(1)
        if a == -1:
            return UNK  # parity not tracked
        return ("B", 1 if a > 0 else 0, _pow_int(a, b[1] > 0))
    if b.denominator != 1:
        return None  # integer exponents only, even when the root is exact (4^0.5)
    p = b.numerator
    if is_big(a):
        if p == 0:
            return Fraction(1)
        return ("B", a[1] if p % 2 else abs(a[1]), a[2] and p > 0)
    if a == 0:
        return Fraction(0) if p > 0 else None  # 0^0, 0^-n invalid
    if a == 1:
        return Fraction(1)
    if a == -1:
        return Fraction(-1 if p % 2 else 1)
    width = max(a.numerator.bit_length(), a.denominator.bit_length())
    if abs(p) * (width - 1) > GUARD_BITS:
        return ("B", -1 if a < 0 and p % 2 else 1, _pow_int(a, p > 0))
    return _guard(a ** p)


def op_fact(a):
    if a == UNK:
        return UNK
    if is_big(a):
        if a[2] and a[1] > 0:
            return ("B", 1, True)
        return None if a[2] and a[1] < 0 else UNK
    if a.denominator != 1 or a < 0 or a == 2:
        return None  # 2! = 2 is trivial; 0! = 1! = 1 is allowed
    if a > FACT_MAX:
        return ("B", 1, True)
    return Fraction(math.factorial(int(a)))


def op_abs(a):
    if a == UNK:
        return UNK
    if sign(a) >= 0:
        return None  # |x| of a non-negative x is trivial
    return ("B", 1, a[2]) if is_big(a) else -a


# Trivial operands (by value): identities and absorbing elements hide the other operand, so
# they are invalid. Left operand values, right operand values.
TRIVIAL = {
    "+": ({0}, {0}),
    "-": ({0}, {0}),          # 0-x is just -x
    "*": ({0, 1}, {0, 1}),
    "/": ({0}, {1}),
    "^": ({0, 1, -1}, {0, 1}),  # (-1)^n only shows parity
}


def _nontrivial(op, f):
    left, right = TRIVIAL[op]

    def g(a, b):
        if (not is_big(a) and a in left) or (not is_big(b) and b in right):
            return None
        return f(a, b)
    return g


BINOPS = {op: _nontrivial(op, f) for op, f in
          {"+": op_add, "-": op_sub, "*": op_mul, "/": op_div, "^": op_pow}.items()}


def rhs_string(v):
    """Canonical RHS for value v, or None if it is not a terminating decimal."""
    if v is None or v == UNK or is_big(v):
        return None
    d = v.denominator
    k2 = k5 = 0
    while d % 2 == 0:
        d //= 2
        k2 += 1
    while d % 5 == 0:
        d //= 5
        k5 += 1
    if d != 1:
        return None
    k = max(k2, k5)
    scaled = abs(v.numerator) * 10 ** k // v.denominator
    s = str(scaled)
    if k:
        s = s.rjust(k + 1, "0")
        s = s[:-k] + "." + s[-k:]
    return ("-" if v < 0 else "") + s


# ---------------------------------------------------------------------------
# Parser (brute-force path and guess validation)
# AST: ('n', Fraction) | ('neg', x) | (op, x, y) | ('!', x) | ('||', x)
# Parentheses are transparent in the AST.
# ---------------------------------------------------------------------------

class ParseError(Exception):
    pass


class Parser:
    def __init__(self, s):
        self.s = s
        self.i = 0

    def peek(self):
        return self.s[self.i] if self.i < len(self.s) else ""

    def eat(self, c):
        if self.peek() != c:
            raise ParseError
        self.i += 1

    def parse(self):
        node = self.expr()
        if self.i != len(self.s):
            raise ParseError
        return node

    def expr(self):
        if self.peek() == "-":
            self.i += 1
            node = ("neg", self.term())
        else:
            node = self.term()
        while self.peek() in ("+", "-"):
            op = self.s[self.i]
            self.i += 1
            node = (op, node, self.term())
        return node

    def term(self):
        node = self.power()
        while self.peek() in ("*", "/"):
            op = self.s[self.i]
            self.i += 1
            node = (op, node, self.power())
        return node

    def power(self):
        base = self.postfix()
        if self.peek() == "^":
            self.i += 1
            return ("^", base, self.power())
        return base

    def postfix(self):
        node = self.atom()
        if self.peek() == "!":
            self.i += 1
            node = ("!", node)
            if self.peek() == "!":
                raise ParseError  # n!! is ambiguous; write (n!)!
        return node

    def atom(self):
        c = self.peek()
        if c.isdigit():
            return self.number()
        for open_, close, tag in (("(", ")", None), ("|", "|", "||")):
            if c == open_:
                self.i += 1
                inner = self.expr()
                self.eat(close)
                return inner if tag is None else (tag, inner)
        raise ParseError

    def number(self):
        j = self.i
        while self.peek().isdigit():
            self.i += 1
        ip = self.s[j:self.i]
        if len(ip) > 1 and ip[0] == "0":
            raise ParseError
        if self.peek() != ".":
            return ("n", Fraction(int(ip)))
        self.i += 1
        k = self.i
        while self.peek().isdigit():
            self.i += 1
        fp = self.s[k:self.i]
        if not fp or fp[-1] == "0":
            raise ParseError
        return ("n", Fraction(int(ip + fp), 10 ** len(fp)))


def parse(s):
    try:
        return Parser(s).parse()
    except (ParseError, IndexError):
        return None


def evaluate(node):
    tag = node[0]
    if tag == "n":
        return node[1]
    if tag in BINOPS:
        a = evaluate(node[1])
        if a is None:
            return None
        b = evaluate(node[2])
        if b is None:
            return None
        return BINOPS[tag](a, b)
    a = evaluate(node[1])
    if a is None:
        return None
    return {"neg": op_neg, "!": op_fact, "||": op_abs}[tag](a)


def trivial(node):
    return node[0] == "n" or (node[0] == "neg" and node[1][0] == "n")


def has_pointless_paren(s, ast):
    stack, pairs = [], []
    for i, c in enumerate(s):
        if c == "(":
            stack.append(i)
        elif c == ")":
            pairs.append((stack.pop(), i))
    for a, b in pairs:
        if parse(s[:a] + s[a + 1:b] + s[b + 1:]) == ast:
            return True
    return False


def check_equation(eq, strict=False):
    """Validate a full equation string . Returns True/False."""
    if eq.count("=") != 1:
        return False
    lhs, rhs = eq.split("=")
    ast = parse(lhs)
    if ast is None or trivial(ast):
        return False
    if strict and has_pointless_paren(lhs, ast):
        return False
    return rhs_string(evaluate(ast)) == rhs


# ---------------------------------------------------------------------------
# Brute force
# ---------------------------------------------------------------------------

def brute(total, strict, out=None):
    count = 0
    big = unk = 0
    for L in range(1, total - 1):
        R = total - 1 - L
        for t in itertools.product(TILES, repeat=L):
            s = "".join(t)
            ast = parse(s)
            if ast is None or trivial(ast):
                continue
            if strict and "(" in s and has_pointless_paren(s, ast):
                continue
            v = evaluate(ast)
            if v == UNK or is_big(v):
                big += is_big(v)
                unk += v == UNK
                continue
            r = rhs_string(v)
            if r is not None and len(r) == R:
                count += 1
                if out:
                    out.write(f"{s}={r}\n")
    return count, big, unk


# ---------------------------------------------------------------------------
# Grammar DP. Expression classes by top node:
#   K literal, A atom (|x|, nontrivial paren group), F x!, P x^y, T x*y or x/y,
#   N -x (NK when x is trivial), S x+y / x-y.
# A paren group is K when its content is trivial, else A. In strict mode a paren group may
# only wrap a class that is not allowed bare in that position (otherwise it is pointless).
# ---------------------------------------------------------------------------

ALL = frozenset("KAFPTNS")
POS = {
    "fact": frozenset("KA"),
    "base": frozenset("KAF"),
    "exp": frozenset("KAFP"),
    "tl": frozenset("KAFPT"),
    "tr": frozenset("KAFP"),
    "neg": frozenset("KAFPT"),
    "sl": ALL,
    "sr": frozenset("KAFPT"),
    "all": ALL,
}
CLASSES = "K A F P T N NK S".split()


def literals(n):
    """Literal values of length n (no leading zeros, no trailing fractional zeros)."""
    out = []
    lo = 0 if n == 1 else 10 ** (n - 1)
    for v in range(lo, 10 ** n):
        out.append(Fraction(v))
    for a in range(1, n - 1):
        b = n - 1 - a
        ilo = 0 if a == 1 else 10 ** (a - 1)
        for ip in range(ilo, 10 ** a):
            for fp in range(10 ** b):
                if fp % 10 == 0:
                    continue
                out.append(Fraction(ip * 10 ** b + fp, 10 ** b))
    return out


class DP:
    def __init__(self, max_len, strict):
        self.strict = strict
        self.D = {c: [defaultdict(int) for _ in range(max_len + 1)] for c in CLASSES}
        self.cache = {}
        for n in range(1, max_len + 1):
            self.build(n)

    def classes_bare(self, pos):
        cl = POS[pos]
        out = [c for c in "KAFPTS" if c in cl]
        if "N" in cl:
            out += ["N", "NK"]
        return out

    def paren_content(self, pos):
        if not self.strict:
            return CLASSES
        cl = POS[pos]
        return [c for c in CLASSES if (c[0] if c != "NK" else "N") not in cl]

    def items(self, pos, n, split=False):
        """Merged {value: count} of everything that may stand at `pos` with length n.
        split=True returns (trivial, nontrivial) dicts."""
        key = (pos, n, split)
        if key in self.cache:
            return self.cache[key]
        triv, non = defaultdict(int), defaultdict(int)
        if n >= 1:
            for c in self.classes_bare(pos):
                tgt = triv if c in ("K", "NK") else non
                for v, k in self.D[c][n].items():
                    tgt[v] += k
        if n >= 3:
            for c in self.paren_content(pos):
                tgt = triv if c in ("K", "NK") else non
                for v, k in self.D[c][n - 2].items():
                    tgt[v] += k
        if split:
            res = (triv, non)
        else:
            res = defaultdict(int, non)
            for v, k in triv.items():
                res[v] += k
        self.cache[key] = res
        return res

    def build(self, n):
        D = self.D
        for v in literals(n):
            D["K"][n][v] += 1
        if n >= 3:
            for v, k in self.items("all", n - 2).items():
                r = op_abs(v)
                if r is not None:
                    D["A"][n][r] += k
        if n >= 2:
            for v, k in self.items("fact", n - 1).items():
                r = op_fact(v)
                if r is not None:
                    D["F"][n][r] += k
            triv, non = self.items("neg", n - 1, split=True)
            for src, c in ((triv, "NK"), (non, "N")):
                for v, k in src.items():
                    D[c][n][op_neg(v)] += k
        for cls, lp, rp, ops in (("P", "base", "exp", "^"), ("T", "tl", "tr", "*/"),
                                 ("S", "sl", "sr", "+-")):
            dst = D[cls][n]
            for i in range(1, n - 1):
                L = self.items(lp, i)
                R = self.items(rp, n - 1 - i)
                for op in ops:
                    f = BINOPS[op]
                    for a, ka in L.items():
                        for b, kb in R.items():
                            r = f(a, b)
                            if r is not None:
                                dst[r] += ka * kb

    def count(self, total):
        """Valid equations with `total` tiles, and the numbers of BIG and UNK LHS."""
        count = big = unk = 0
        for L in range(1, total - 1):
            R = total - 1 - L
            _, non = self.items("all", L, split=True)
            for v, k in non.items():
                if v == UNK or is_big(v):
                    big += k * is_big(v)
                    unk += k * (v == UNK)
                    continue
                r = rhs_string(v)
                if r is not None and len(r) == R:
                    count += k
        return count, big, unk


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("mode", choices=["dp", "brute"])
    ap.add_argument("totals", type=int, nargs="+")
    ap.add_argument("--strict", action="store_true", help="exclude pointless parentheses")
    ap.add_argument("--list", action="store_true", help="brute: print equations")
    args = ap.parse_args()
    if args.mode == "dp":
        t0 = time.time()
        dp = DP(max(args.totals) - 2, args.strict)
        print(f"# dp built in {time.time() - t0:.1f}s", file=sys.stderr)
        for t in args.totals:
            c, b, u = dp.count(t)
            print(f"{t}\t{c}\tbig={b}\tunk={u}")
    else:
        for t in args.totals:
            t0 = time.time()
            c, b, u = brute(t, args.strict, sys.stdout if args.list else None)
            print(f"{t}\t{c}\tbig={b}\tunk={u}\t{time.time() - t0:.1f}s", file=sys.stderr)


if __name__ == "__main__":
    main()
