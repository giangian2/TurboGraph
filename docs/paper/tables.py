"""Writes the LaTeX tables of the paper (sections/tab_*.tex) from the results of the benches.

    .venv/bin/python docs/paper/tables.py results/epyc9124-20261211 results/epyc7642-v2

Every time is the median of the runs of tools/full_bench.sh; the operation
counts come from the -DMST_STATS build (ops_*.txt), the cache counts from
tools/cachesim.sh (callgrind.csv). Neither depends on the host, so they can come
from another run, the second argument. The notebook analysis.ipynb draws the
figures from the same files.
"""
import re
import sys
from pathlib import Path

import numpy as np
import pandas as pd

RUN = Path(sys.argv[1])
COUNTS = Path(sys.argv[2]) if len(sys.argv) > 2 else RUN
OUT = Path(__file__).resolve().parent / "sections"
SRC = RUN.as_posix()
CSRC = COUNTS.as_posix()
VARIANTS = ["kruskal", "quick", "q-star", "filter", "kbest", "prim"]


def medians(name):
    d = pd.read_csv(RUN / f"{name}.csv")
    d["tag"] = d["tag"].fillna("")
    keys = ["graph", "tag", "variant"]
    shape = d.groupby(keys)[["m", "avg_deg", "top_mean"]].first()
    return d.groupby(keys).ms.median().to_frame().join(shape).reset_index()


def times(name):
    return medians(name).pivot_table(index="graph", columns="variant", values="ms")


def stats(name):
    """STATS lines -> one row per (graph, variant), every counter a column."""
    rows = {}
    for line in open(COUNTS / name):
        f = line.split()
        if not f or f[0] != "STATS":
            continue
        kv = dict(x.split("=") for x in f[3:])
        rows[(f[1], f[2])] = {k: float(v) for k, v in kv.items()}
    return pd.DataFrame.from_dict(rows, orient="index")


def write(name, header, body):
    (OUT / f"tab_{name}.tex").write_text(header + body)
    print("wrote", OUT / f"tab_{name}.tex")


def short(g):
    return g.split("/", 1)[1]


# --- robustness summary over the 31 graphs of the suite ---------------------
t = times("robust")
t = t[~t.index.str.startswith("edge/")][VARIANTS]
ratio = t.div(t.min(axis=1), axis=0)
fastest = t.idxmin(axis=1).value_counts().reindex(VARIANTS, fill_value=0)
body = "\\begin{tabular}{@{}lrrrrrr@{}}\n\\toprule\n"
body += " & Kruskal & \\qk{} & quick star & \\fk{} & \\kbest{} & Prim \\\\\n\\midrule\n"
body += "geometric mean & " + " & ".join(f"{x:.2f}" for x in np.exp(np.log(ratio).mean())) + " \\\\\n"
body += "worst case & " + " & ".join(f"{x:.2f}" for x in ratio.max()) + " \\\\\n"
body += "fastest on & " + " & ".join(str(x) for x in fastest) + " \\\\\n"
body += "\\bottomrule\n\\end{tabular}\n"
write("robust", f"% generated from {SRC}/robust.csv (docs/paper/tables.py)\n", body)

# --- large graphs, sorted by the mean size of the 1% largest stars ----------
b = medians("big")
tb = b.pivot_table(index="graph", columns="variant", values="ms")
shape = b.groupby("graph")[["m", "avg_deg", "top_mean"]].first()
tb = shape.join(tb).sort_values("top_mean")
body = "\\begin{tabular}{@{}lrrrrrrrr@{}}\n\\toprule\n"
body += "graph & $m$ (M) & degree & top 1\\% & \\fk{} & \\kbest{} & \\qk{} & Prim & \\kbest{}/\\fk{} \\\\\n\\midrule\n"
for g, r in tb.iterrows():
    body += (f"{short(g)} & {r.m / 1e6:.1f} & {r.avg_deg:.0f} & {r.top_mean:.0f} & "
             f"{r['filter']:.0f} & {r.kbest:.0f} & {r.quick:.0f} & {r.prim:.0f} & "
             f"{r.kbest / r['filter']:.2f} \\\\\n")
body += "\\bottomrule\n\\end{tabular}\n"
write("big", f"% generated from {SRC}/big.csv (docs/paper/tables.py)\n", body)

# --- hub family -------------------------------------------------------------
HUBS = ["d50k-g1", "d50k-g10", "d50k-g10-link", "d50k-g1000", "d50k-g1000-link", "d50k-g1-unif"]
h = medians("hubs")
th = h.pivot_table(index="graph", columns="variant", values="ms")
m = h.groupby("graph").m.first()
oh = stats("ops_hubs.txt")
body = "\\begin{tabular}{@{}lrrrrrrrr@{}}\n\\toprule\n"
body += ("graph & $m$ (M) & \\fk{} & \\kbest{} & \\qk{} & Prim & \\kbest{}/\\fk{} & "
         "\\kbest{}/\\qk{} & refill$/m$ \\\\\n\\midrule\n")
for name in HUBS:
    g = "hubs/" + name
    r = th.loc[g]
    if name.endswith("unif"):
        body += "\\addlinespace\n"
    body += (f"{name:<16} & {m[g] / 1e6:.1f} & {r['filter']:.0f} & {r.kbest:.0f} & {r.quick:.0f} & "
             f"{r.prim:.0f} & {r.kbest / r['filter']:.2f} & {r.kbest / r.quick:.2f} & "
             f"{oh.loc[(g, 'kbest'), 'kb_refill_reads']:.2f} \\\\\n")
body += "\\bottomrule\n\\end{tabular}\n"
write("hubs", f"% times: {SRC}/hubs.csv (median); refills: {CSRC}/ops_hubs.txt (docs/paper/tables.py)\n", body)

# --- operation counts against times ------------------------------------------
OPS = [("uniform/complete", 1), ("uniform/dense", 1), ("uniform/mid", 1),
       ("sbm/dense-light-in", 2), ("jsbm/dense-40k", 2), ("real/gplus-ego", 2),
       ("real/twitter-ego", 2), ("hubs/d50k-g1", 2), ("hubs/d50k-g1000", 2),
       ("powerlaw/mid", 3), ("hubs/d50k-g1-unif", 3)]
os_ = pd.concat([stats("ops_suite.txt"), oh])
tt = pd.concat([t, th])
body = "\\begin{tabular}{@{}llrrrrrrrrrrr@{}}\n\\toprule\n"
body += (" & & \\multicolumn{4}{c}{\\qk{}} & \\multicolumn{4}{c}{\\kbest{}} & \\multicolumn{3}{c}{\\fk{}} \\\\\n"
         "\\cmidrule(lr){3-6}\\cmidrule(lr){7-10}\\cmidrule(l){11-13}\n"
         "graph & fam. & $k/m$ & reads & writes & \\find{} & pops & refill & writes & \\find{} & "
         "reads & writes & \\find{} \\\\\n\\midrule\n")
prev = 1
fmt = lambda x: f"{x:.1f}" if x >= 10 else f"{x:.2f}" if x >= 0.1 else f"{x:.3f}"
for g, fam in OPS:
    if fam != prev:
        body += "\\addlinespace\n"
        prev = fam
    q, k, f = os_.loc[(g, "quick")], os_.loc[(g, "kbest")], os_.loc[(g, "filter")]
    cells = [f"{q['qk_k/m']:.3f}", fmt(q.qs_reads), fmt(q.qs_writes), fmt(q.finds),
             f"{k.kb_pops / k.m:.3f}", fmt(k.kb_refill_reads), fmt(k.kb_refill_kept), fmt(k.finds),
             fmt(f.fk_split + f.qs_reads), fmt(f.fk_writes + f.qs_writes), fmt(f.finds)]
    body += f"{g:<18} & {fam} & " + " & ".join(cells) + " \\\\\n"
body += "\\bottomrule\n\\end{tabular}\n"
write("ops", f"% operation counts: {CSRC}/ops_{{suite,hubs}}.txt, build with -DMST_STATS, one run (docs/paper/tables.py)\n", body)

# --- measured times on the graphs of the operation counts -------------------
body = "\\begin{tabular}{@{}llrrrrr@{}}\n\\toprule\n"
body += (" & & \\multicolumn{3}{c}{time (ms)} & \\multicolumn{2}{c}{\\kbest{} time over} \\\\\n"
         "\\cmidrule(lr){3-5}\\cmidrule(l){6-7}\n"
         "graph & fam. & \\qk{} & \\kbest{} & \\fk{} & \\qk{} & \\fk{} \\\\\n\\midrule\n")
prev = 1
ms = lambda x: f"{x:.0f}" if x >= 100 else f"{x:.1f}"
for g, fam in OPS:
    if fam != prev:
        body += "\\addlinespace\n"
        prev = fam
    r = tt.loc[g]
    body += (f"{g:<18} & {fam} & {ms(r.quick)} & {ms(r.kbest)} & {ms(r['filter'])} & "
             f"{fmt(r.kbest / r.quick)} & {fmt(r.kbest / r['filter'])} \\\\\n")
body += "\\bottomrule\n\\end{tabular}\n"
write("times", f"% times: medians of {SRC}/robust.csv and {SRC}/hubs.csv (docs/paper/tables.py)\n", body)

# --- engineering -------------------------------------------------------------
e = medians("engineering")
e = e[e.variant == "kbest"].pivot_table(index="graph", columns="tag", values="ms")
body = "\\begin{tabular}{@{}lrr@{}}\n\\toprule\ngraph & 4-ary heap & no prefetch \\\\\n\\midrule\n"
for g, r in e.iterrows():
    body += f"{g} & {r.noradix / r.base:.2f} & {r.noprefetch / r.base:.2f} \\\\\n"
body += "\\bottomrule\n\\end{tabular}\n"
write("engineering", f"% generated from {SRC}/engineering.csv (docs/paper/tables.py)\n", body)

# --- cache simulation --------------------------------------------------------
f = COUNTS / "callgrind.csv"
if f.exists():
    c = pd.read_csv(f)
    c["L1"] = c.I1mr + c.D1mr + c.D1mw
    c["LL"] = c.ILmr + c.DLmr + c.DLmw
    c["BM"] = c.Bcm + c.Bim
    c["cyc"] = c.Ir + 10 * c.L1 + 100 * c.LL + 15 * c.BM
    c = c.set_index(["graph", "variant", "hwpref"])
    body = ("\\begin{tabular}{@{}llrrrrrrr@{}}\n\\toprule\n"
            "graph & & $I_r$ & L1 misses & mispred. & \\multicolumn{2}{c}{LL misses} & \\multicolumn{2}{c}{est. cycles} \\\\\n"
            "\\cmidrule(lr){6-7}\\cmidrule(l){8-9}\n"
            " & & & & & no pref. & pref. & no pref. & pref. \\\\\n\\midrule\n")
    first = True
    for g in ["jsbm/dense-40k", "real/twitter-ego", "powerlaw/mid", "uniform/dense"]:
        if (g, "filter", "no") not in c.index:
            continue
        if not first:
            body += "\\addlinespace\n"
        first = False
        for v, lab in [("filter", "\\fk{}"), ("kbest", "\\kbest{}")]:
            no, yes = c.loc[(g, v, "no")], c.loc[(g, v, "yes")]
            name = re.sub("/", " ", short(g) if g.startswith("real/") else g) if v == "filter" else ""
            body += (f"{name} & {lab} & {no.Ir / 1e6:.0f} & {no.L1 / 1e6:.2f} & {no.BM / 1e6:.2f} & {no.LL / 1e6:.2f} & "
                     f"{yes.LL / 1e6:.2f} & {no.cyc / 1e6:.0f} & {yes.cyc / 1e6:.0f} \\\\\n")
    body += "\\bottomrule\n\\end{tabular}\n"
    write("cachesim", f"% generated from {CSRC}/callgrind.csv (docs/paper/tables.py)\n", body)
