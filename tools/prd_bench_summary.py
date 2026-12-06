#!/usr/bin/env python3
"""Summary of tools/prd_bench_all.sh (raw.csv) as Markdown on stdout. Standard library only.

    python3 tools/prd_bench_summary.py results/bench-<gpu>-<date> > summary.md

Tables: mean (and standard deviation) per graph and configuration; speedup over ecl-rep of
every PRD configuration; best PRD with edge-list input and with CSR input; wins and geometric
means; where the adaptive budget (-A) gains or loses against the fixed one.

prd-auto is not a run: it is the configuration picked per graph by a rule fixed in advance,
from m/n alone (AUTO_* below, the same in tools/prd_plots.py), so it can be reported as a result,
unlike the "best a posteriori" rows.
"""
import csv
import math
import os
import statistics
import sys
from collections import defaultdict

# a-priori rule (fixed 2026-12-06 on the 21 graphs of the PRO 4000 run of 2026-12-04, before the
# ECL-MST and hub sets were measured): the finisher alone on sparse graphs, PRD-CC with the
# adaptive budget otherwise. No graph of that run has m/n between 4 and 8.7.
AUTO_MAX_MN, AUTO_SPARSE, AUTO_DENSE = 5.0, "fin-only", "prd-cc-A"


def auto_config(mn):
    return AUTO_SPARSE if mn <= AUTO_MAX_MN else AUTO_DENSE


def gm(xs):
    xs = [x for x in xs if x > 0]
    return math.exp(sum(map(math.log, xs)) / len(xs)) if xs else float("nan")


def table(head, rows):
    out = ["| " + " | ".join(head) + " |", "|" + "---|" * len(head)]
    out += ["| " + " | ".join(str(c) for c in r) + " |" for r in rows]
    return "\n".join(out)


def main():
    try:
        sys.stdout.reconfigure(encoding="utf-8")
    except AttributeError:
        pass
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(1)
    out = sys.argv[1]
    rows = list(csv.DictReader(open(os.path.join(out, "raw.csv"), newline="")))
    graphs, configs = [], []
    ms = defaultdict(list)
    fails = set()
    mn = {}
    for r in rows:
        g, c = r["graph"], r["config"]
        if g not in graphs:
            graphs.append(g)
        if c not in configs:
            configs.append(c)
        mn[g] = (int(r["n"]), int(r["m"]))
        v = float(r["ms"])
        if r["check"] == "FAIL" or v <= 0:
            fails.add((g, c))
        else:
            ms[(g, c)].append(v)
    mean = {k: statistics.mean(v) for k, v in ms.items() if (k not in fails)}
    sd = {k: (statistics.stdev(v) if len(v) > 1 else 0.0) for k, v in ms.items()}
    prd = [c for c in configs if not c.startswith("ecl")]
    edge = [c for c in prd if not c.endswith("-csr")]
    csrc = [c for c in prd if c.endswith("-csr")]
    p = print

    p(f"# PRD-MST contro ECL-MST — `{os.path.basename(out.rstrip('/'))}`\n")
    env = os.path.join(out, "env.txt")
    if os.path.exists(env):
        p("```\n" + open(env).read().strip() + "\n```\n")
    if fails:
        p("**Falliti (esclusi dalle medie):** " + ", ".join(f"{g} {c}" for g, c in sorted(fails)) + "\n")

    p("## Tempi medi (ms, ± deviazione standard sulle ripetizioni)\n")
    t = []
    for g in graphs:
        n, m = mn[g]
        row = [g, f"{m / n:.1f}"]
        best = min((mean[(g, c)] for c in configs if (g, c) in mean), default=None)
        for c in configs:
            k = (g, c)
            if k in fails:
                row.append("FAIL")
            elif k in mean:
                s = f"{mean[k]:.2f} ±{sd[k]:.2f}"
                row.append(f"**{s}**" if mean[k] == best else s)
            else:
                row.append("-")
        t.append(row)
    p(table(["grafo", "m/n"] + configs, t))

    # the a-priori rule as one more edge-list configuration (after the time table: it is not a run)
    if AUTO_SPARSE in edge and AUTO_DENSE in edge:
        for g in graphs:
            k = (g, auto_config(mn[g][1] / mn[g][0]))
            if k in mean:
                mean[(g, "prd-auto")] = mean[k]
        prd.insert(len(edge), "prd-auto")
        edge.append("prd-auto")

    p("\n## Speedup su ecl-rep (media / media; > 1 = PRD più veloce)\n")
    t = []
    sp = defaultdict(list)
    for g in graphs:
        e = mean.get((g, "ecl-rep"))
        row = [g]
        for c in prd:
            v = mean.get((g, c))
            if e and v:
                sp[c].append(e / v)
                row.append(f"{e / v:.2f}x")
            else:
                row.append("-")
        be = min(((mean[(g, c)], c) for c in edge if (g, c) in mean), default=None)
        bc = min(((mean[(g, c)], c) for c in csrc if (g, c) in mean), default=None)
        row.append(f"{e / be[0]:.2f}x {be[1]}" if e and be else "-")
        row.append(f"{e / bc[0]:.2f}x {bc[1]}" if e and bc else "-")
        if e and be:
            sp["_best_edge"].append(e / be[0])
        if e and bc:
            sp["_best_csr"].append(e / bc[0])
        t.append(row)
    p(table(["grafo"] + prd + ["migliore lista di archi", "migliore CSR"], t))

    p("\n## Riassunto\n")
    p(f"prd-auto: {AUTO_SPARSE} se m/n <= {AUTO_MAX_MN:g}, altrimenti {AUTO_DENSE} (regola fissata a priori).\n")
    fix = {g: mean[(g, "ecl-fix")] for g in graphs if (g, "ecl-fix") in mean}
    t = []
    for c in prd + ["_best_edge", "_best_csr"]:
        xs = sp.get(c, [])
        if not xs:
            continue
        name = {"_best_edge": "migliore PRD, lista di archi (a posteriori)",
                "_best_csr": "migliore PRD, CSR (a posteriori)", "prd-auto": "**prd-auto (regola a priori)**"}.get(c, c)
        fx = [fix[g] / mean[(g, c)] for g in graphs if g in fix and (g, c) in mean] if not c.startswith("_") else []
        t.append([name, "CSR (controllo)" if c.endswith("-csr") or c == "_best_csr" else "lista di archi",
                  f"{gm(xs):.2f}x", f"{min(xs):.2f}x", f"{max(xs):.2f}x", f"{sum(x > 1.0 for x in xs)}/{len(xs)}",
                  f"{gm(fx):.2f}x" if fx else "-"])
    p(table(["configurazione", "input PRD", "media geom. su ecl-rep", "min", "max", "grafi vinti",
             "media geom. su ecl-fix"], t))
    p("\nLe righe \"migliore\" scelgono la configurazione a posteriori per ogni grafo: sono un limite "
      "superiore, non un risultato da riportare come tale.\n")

    if "prd-cc" in prd and "prd-cc-A" in prd:
        p("## Budget adattivo (-A) contro budget fisso (prd-cc)\n")
        t = []
        for g in graphs:
            a, b = mean.get((g, "prd-cc-A")), mean.get((g, "prd-cc"))
            f = mean.get((g, "fin-only"))
            ms_ = mean.get((g, "prd-msf"))
            if a and b:
                ra = [r for r in rows if r["graph"] == g and r["config"] == "prd-cc-A"]
                rb = [r for r in rows if r["graph"] == g and r["config"] == "prd-cc"]
                t.append([g, f"{b:.2f} ({rb[0]['rounds']})", f"{a:.2f} ({ra[0]['rounds']})", f"{b / a:.2f}x",
                          f"{f:.2f}" if f else "-", f"{ms_:.2f}" if ms_ else "-"])
        p(table(["grafo", "prd-cc (round)", "prd-cc-A (round)", "guadagno -A", "fin-only", "prd-msf"], t))
        xs = [mean[(g, "prd-cc")] / mean[(g, "prd-cc-A")] for g in graphs
              if (g, "prd-cc") in mean and (g, "prd-cc-A") in mean]
        if xs:
            p(f"\n-A rispetto a prd-cc: media geometrica {gm(xs):.3f}x, peggiore {min(xs):.2f}x, migliore {max(xs):.2f}x.\n")

    if csrc:
        p("## Costo dell'input CSR (conversione dentro il tempo misurato)\n")
        t = []
        for g in graphs:
            row = [g]
            for c in csrc:
                a, b = mean.get((g, c)), mean.get((g, c[:-4]))
                row.append(f"+{a - b:.2f} ms ({100 * (a / b - 1):+.0f}%)" if a and b else "-")
            t.append(row)
        p(table(["grafo"] + [f"{c} − {c[:-4]}" for c in csrc], t))
        p()


if __name__ == "__main__":
    main()
