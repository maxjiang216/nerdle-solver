#!/usr/bin/env python3
"""Play every equation of data/equations_N.txt as the secret through ./nerdle --len N (suggested
guesses only) and report the guess-count distribution. Usage: replay_interactive.py N [limit]"""
import collections
import os
import re
import subprocess
import sys

N = int(sys.argv[1])
limit = int(sys.argv[2]) if len(sys.argv) > 2 else None
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
pool = [l.strip() for l in open(os.path.join(root, "data", f"equations_{N}.txt")) if l.strip()]
if limit:
    pool = pool[::max(1, len(pool) // limit)]


def fb(g, a):
    r, c = ["B"] * len(a), {}
    for i, (x, y) in enumerate(zip(g, a)):
        if x == y:
            r[i] = "G"
        else:
            c[y] = c.get(y, 0) + 1
    for i, x in enumerate(g):
        if r[i] != "G" and c.get(x, 0) > 0:
            r[i] = "P"
            c[x] -= 1
    return "".join(r)


def play(secret):
    p = subprocess.Popen([os.path.join(root, "nerdle"), "--len", str(N)], cwd=root, stdin=subprocess.PIPE,
                         stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, bufsize=1)
    out = p.stdout
    buf = ""
    n = 0

    def read_until(*pats):
        nonlocal buf
        while True:
            for pat in pats:
                m = re.search(pat, buf)
                if m:
                    res, buf = buf[:m.end()], buf[m.end():]
                    return pat, res
            ch = out.read(1)
            if not ch:
                raise RuntimeError("eof")
            buf += ch

    while True:
        pat, text = read_until(r"that feedback\): ", r"Only one equation is possible: \S+\n", r"No candidates remain")
        if pat.startswith("Only"):
            n = int(re.findall(r"Guess (\d+)/", text)[-1]) + 1 if "Guess" in text else n + 1
            g = text.split(": ")[-1].strip()
            assert g == secret, (g, secret)
            break
        if pat.startswith("No"):
            n = -1
            break
        turn = int(re.findall(r"Guess (\d+)/", text)[-1])
        g = re.findall(r"Suggested: (\S+)", text)[-1]
        f = fb(g, secret)
        p.stdin.write("\n" + f + "\n")
        p.stdin.flush()
        if f == "G" * N:
            n = turn
            break
        n = turn
    try:
        p.stdin.write("q\nq\n")
        p.stdin.flush()
    except BrokenPipeError:
        pass
    p.kill()
    return n


dist = collections.Counter()
bad = []
for s in pool:
    n = play(s)
    dist[n] += 1
    if n < 0 or n > 6:
        bad.append((s, n))
tot = sum(dist.values())
print("games", tot, "mean %.4f" % (sum(k * v for k, v in dist.items()) / tot))
print("dist", dict(sorted(dist.items())))
print("fails (>6 or inconsistent):", len(bad), bad[:10])
