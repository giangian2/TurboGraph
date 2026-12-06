#!/usr/bin/env python3
"""PNG charts of the PRD-MST experiments (matplotlib).

    python tools/prd_plots.py --bench results/<...>/bench-<gpu>-<date> \
                              [--rounds results/<...>/rounds-<gpu>-<date>] [--out res/plots]

--bench  output of tools/prd_bench_all.sh (raw.csv):
  speedup_lista_archi.png   speedup over ecl-rep of every PRD configuration with its natural input
                            (edge list, no CSR build), one row per graph, log scale, ECL-MST = 1
  riepilogo_geomedia.png    geometric mean of those speedups and graphs won, edge-list configurations only
  controllo_formato.png     PRD-CC with the edge list against the same CSR as ECL-MST (conversion
                            inside the timed region): how much of the speedup the input format explains
  ablazione_cc_msf.png      same pivot, rounds and finisher: light part as components (CC, CC-A) against
                            its full MSF, and pruning against the finisher alone
  controllo_ecl_fix.png     prd-auto against ECL-MST as published (ecl-rep) and with our threshold fix
                            (ecl-fix): how much of the speedup a better ECL threshold would take back
prd-auto is not a run: the configuration picked per graph by a rule fixed in advance from m/n alone
(AUTO_* below, the same in tools/prd_bench_summary.py).
--rounds output of tools/prd_profile_rounds.sh (sweep.csv, trace.csv, nsys/):
  round_tempo_vs_R.png      total time against the exact number of pruning rounds, per graph
  fasi_kernel.png           kernel time by phase, ECL-MST against PRD-CC (nsys)
  percolazione_round0.png   what round 0 removes against how connected its light subgraph is
Every chart is written to --out/<gpu>/ (the GPU name of the run).
"""
import argparse
import csv
import glob
import math
import os
import statistics
from collections import defaultdict

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
from matplotlib.ticker import FuncFormatter, LogLocator  # noqa: E402

# reference categorical palette, fixed order (validated: CVD and normal-vision separation pass);
# three slots sit below 3:1 on white, so every series also has its own marker and a legend
SERIES = ["#257de0", "#f47230", "#00b894", "#f2a600", "#ee7fac", "#008a17"]
MARKERS = ["o", "s", "D", "^", "v", "P"]
TEXT, TEXT2, GRID, REF = "#191919", "#666666", "#e6e6e6", "#9c9c9c"
STYLE = {"font.size": 9, "axes.edgecolor": "#bdbdbd", "axes.labelcolor": TEXT, "xtick.color": TEXT2,
         "ytick.color": TEXT2, "text.color": TEXT, "axes.titleweight": "bold", "axes.titlesize": 11,
         "axes.spines.top": False, "axes.spines.right": False, "figure.dpi": 150, "savefig.dpi": 150,
         "legend.frameon": False}

# PRD configurations with the edge list (headline) and with the CSR (control), in color order
EDGE = ["prd-auto", "prd-cc", "prd-cc-A", "prd-cc-g2", "prd-msf", "fin-only"]
LABEL = {"prd-auto": "PRD, regola a priori (m/n)", "prd-cc": "PRD-CC (c=1.5, t=0.2)",
         "prd-cc-A": "PRD-CC budget adattivo (-A)", "prd-cc-g2": "PRD-CC budget x2 (-g 2 -t 0.15)",
         "prd-msf": "PRD-MSF (ablazione)", "fin-only": "solo finisher (nessuna potatura)"}

# a-priori rule (fixed 2026-12-06 on the 21 graphs of the PRO 4000 run of 2026-12-04, before the
# ECL-MST and hub sets were measured); the same in tools/prd_bench_summary.py
AUTO_MAX_MN, AUTO_SPARSE, AUTO_DENSE = 5.0, "fin-only", "prd-cc-A"


def gm(xs):
    xs = [x for x in xs if x and x > 0]
    return math.exp(sum(map(math.log, xs)) / len(xs)) if xs else float("nan")


def times_fmt(x, _):
    return f"{x:g}x"


def save(fig, out, name):
    os.makedirs(out, exist_ok=True)
    p = os.path.join(out, name)
    fig.savefig(p, bbox_inches="tight", facecolor="white")
    plt.close(fig)
    print("wrote", p)


def read_bench(d):
    ms = defaultdict(list)
    gpu, graphs, mn = None, [], {}
    for r in csv.DictReader(open(os.path.join(d, "raw.csv"), newline="")):
        gpu = r["gpu"]
        if r["graph"] not in graphs:
            graphs.append(r["graph"])
        mn[r["graph"]] = int(r["m"]) / int(r["n"])
        v = float(r["ms"])
        if r["check"] != "FAIL" and v > 0:
            ms[(r["graph"], r["config"])].append(v)
    mean = {k: statistics.mean(v) for k, v in ms.items()}
    for g in graphs:  # the a-priori rule, as one more configuration
        k = (g, AUTO_SPARSE if mn[g] <= AUTO_MAX_MN else AUTO_DENSE)
        if k in mean:
            mean[(g, "prd-auto")] = mean[k]
    return gpu, graphs, mn, mean


def short(g):
    return g.replace("real-", "")


def note(ax, text):
    if text:
        ax.text(0, 1.005, text, transform=ax.transAxes, fontsize=7.5, color=TEXT2, va="bottom", ha="left")


def plot_bench(d, out_root, note_text=""):
    gpu, graphs, mn, mean = read_bench(d)
    out = os.path.join(out_root, gpu)
    gpu_label = gpu.replace("_", " ")
    cfgs = [c for c in EDGE if any((g, c) in mean for g in graphs)]
    sp = {(g, c): mean[(g, "ecl-rep")] / mean[(g, c)] for g in graphs for c in cfgs
          if (g, c) in mean and (g, "ecl-rep") in mean}
    order = sorted([g for g in graphs if (g, "prd-auto") in sp], key=lambda g: sp[(g, "prd-auto")])

    # 1. speedup with the edge list, dot plot
    fig, ax = plt.subplots(figsize=(8.2, 0.32 * len(order) + 1.6))
    with plt.style.context(STYLE):
        pass
    ax.axvline(1.0, color=REF, lw=1.2, zorder=1)
    ax.text(1.0, -0.65, " ECL-MST = 1", color=TEXT2, va="bottom", ha="left", fontsize=8)
    runs = [c for c in cfgs if c != "prd-auto"]
    off = {c: (i - (len(runs) - 1) / 2) * 0.13 for i, c in enumerate(runs)}
    for i, c in enumerate(runs):
        pts = [(sp[(g, c)], j + off[c]) for j, g in enumerate(order) if (g, c) in sp]
        ax.scatter([p[0] for p in pts], [p[1] for p in pts], s=26, marker=MARKERS[i], color=SERIES[i],
                   edgecolor="white", linewidth=0.8, label=LABEL[c], zorder=3)
    # the headline: a ring around the run the a-priori rule picks on each graph
    pick = [(g, AUTO_SPARSE if mn[g] <= AUTO_MAX_MN else AUTO_DENSE) for g in order]
    pts = [(sp[(g, c)], j + off[c]) for j, (g, c) in enumerate(pick) if (g, c) in sp and c in off]
    ax.scatter([p[0] for p in pts], [p[1] for p in pts], s=90, marker="o", facecolor="none", edgecolor=TEXT,
               linewidth=1.1, label=LABEL["prd-auto"], zorder=4)
    ax.set_xscale("log")
    ax.xaxis.set_major_locator(LogLocator(base=10, subs=(0.25, 0.5, 1, 2, 4, 8)))
    ax.xaxis.set_major_formatter(FuncFormatter(times_fmt))
    ax.xaxis.set_minor_formatter(FuncFormatter(lambda x, _: ""))
    ax.set_yticks(range(len(order)))
    ax.set_yticklabels([f"{short(g)}  (m/n {mn[g]:.0f})" for g in order])
    ax.grid(axis="x", color=GRID, lw=0.8, zorder=0)
    ax.set_ylim(-0.7, len(order) - 0.3)
    ax.set_xlabel("speedup su ECL-MST (tempo ECL / tempo PRD, scala log; > 1 = PRD più veloce)")
    ax.set_title(f"PRD-MST contro ECL-MST, input lista di archi — {gpu_label}", loc="left", pad=14)
    note(ax, note_text)
    ax.legend(loc="upper center", bbox_to_anchor=(0.5, -0.09 - 0.25 / max(len(order), 1)), ncol=2, fontsize=8)
    save(fig, out, "speedup_lista_archi.png")

    # 2. geometric mean and wins per configuration: edge list only (the CSR runs are a control, chart 3)
    allc = [c for c in EDGE if any((g, c) in mean for g in graphs)]
    rows = []
    for c in allc:
        xs = [mean[(g, "ecl-rep")] / mean[(g, c)] for g in graphs if (g, c) in mean and (g, "ecl-rep") in mean]
        rows.append((c, gm(xs), sum(x > 1 for x in xs), len(xs)))
    fig, ax = plt.subplots(figsize=(7.5, 0.38 * len(rows) + 1.2))
    ax.axvline(1.0, color=REF, lw=1.2, zorder=1)
    ys = list(range(len(rows)))[::-1]
    for y, (c, v, w, n) in zip(ys, rows):
        ax.barh(y, v, height=0.55, color=TEXT if c == "prd-auto" else SERIES[0], zorder=2)
        ax.text(v + 0.03, y, f"{v:.2f}x   vince su {w}/{n}", va="center", fontsize=8, color=TEXT)
    ax.set_yticks(ys)
    ax.set_yticklabels([LABEL[c] for c, *_ in rows])
    ax.set_xlim(0, max(r[1] for r in rows) * 1.45)
    ax.grid(axis="x", color=GRID, lw=0.8, zorder=0)
    ax.set_xlabel("media geometrica dello speedup su ECL-MST (1 = pari)")
    ax.set_title(f"Riepilogo su {len(graphs)} grafi — {gpu_label}", loc="left", pad=14)
    note(ax, note_text)
    save(fig, out, "riepilogo_geomedia.png")

    # 3. input format control: PRD-CC edge list vs CSR, dumbbell
    if any((g, "prd-cc-csr") in mean for g in graphs):
        fmt_order = sorted([g for g in graphs if (g, "prd-cc-csr") in mean and (g, "prd-cc") in mean],
                           key=lambda g: mean[(g, "ecl-rep")] / mean[(g, "prd-cc")])
        fig, ax = plt.subplots(figsize=(8.2, 0.32 * len(fmt_order) + 1.6))
        ax.axvline(1.0, color=REF, lw=1.2, zorder=1)
        for j, g in enumerate(fmt_order):
            a = mean[(g, "ecl-rep")] / mean[(g, "prd-cc")]
            b = mean[(g, "ecl-rep")] / mean[(g, "prd-cc-csr")]
            ax.plot([b, a], [j, j], color="#c8c8c8", lw=2, zorder=2, solid_capstyle="round")
        ax.scatter([mean[(g, "ecl-rep")] / mean[(g, "prd-cc")] for g in fmt_order], range(len(fmt_order)),
                   s=30, marker=MARKERS[0], color=SERIES[0], edgecolor="white", linewidth=0.8, zorder=3,
                   label="PRD-CC, input lista di archi (formato naturale)")
        ax.scatter([mean[(g, "ecl-rep")] / mean[(g, "prd-cc-csr")] for g in fmt_order], range(len(fmt_order)),
                   s=30, marker=MARKERS[1], color=SERIES[1], edgecolor="white", linewidth=0.8, zorder=3,
                   label="PRD-CC, stesso CSR di ECL (conversione nel tempo misurato)")
        ax.set_xscale("log")
        ax.xaxis.set_major_locator(LogLocator(base=10, subs=(0.25, 0.5, 1, 2, 4, 8)))
        ax.xaxis.set_major_formatter(FuncFormatter(times_fmt))
        ax.xaxis.set_minor_formatter(FuncFormatter(lambda x, _: ""))
        ax.set_yticks(range(len(fmt_order)))
        ax.set_yticklabels([short(g) for g in fmt_order])
        ax.grid(axis="x", color=GRID, lw=0.8, zorder=0)
        ax.set_ylim(-0.7, len(fmt_order) - 0.3)
        ax.text(1.0, -0.65, " ECL-MST = 1", color=TEXT2, va="bottom", ha="left", fontsize=8)
        ax.set_xlabel("speedup su ECL-MST (scala log)")
        ax.set_title(f"Controllo del formato di input — {gpu_label}", loc="left", pad=14)
        note(ax, note_text)
        ax.legend(loc="upper center", bbox_to_anchor=(0.5, -0.1 - 0.25 / max(len(fmt_order), 1)), ncol=1, fontsize=8)
        save(fig, out, "controllo_formato.png")

    # 4. ablation, same code: CC against MSF of the light part, and pruning against the finisher alone
    ab = [g for g in graphs if all((g, c) in mean for c in ("prd-cc", "prd-cc-A", "prd-msf", "fin-only"))]
    if ab:
        ser = [("PRD-MSF / PRD-CC", lambda g: mean[(g, "prd-msf")] / mean[(g, "prd-cc")]),
               ("PRD-MSF / PRD-CC-A", lambda g: mean[(g, "prd-msf")] / mean[(g, "prd-cc-A")]),
               ("solo finisher / miglior PRD con potatura",
                lambda g: mean[(g, "fin-only")] / min(mean[(g, c)] for c in ("prd-cc", "prd-cc-A", "prd-msf")))]
        ab.sort(key=lambda g: mn[g])
        fig, ax = plt.subplots(figsize=(8.2, 0.32 * len(ab) + 1.6))
        ax.axvline(1.0, color=REF, lw=1.2, zorder=1)
        for i, (lab, f) in enumerate(ser):
            ys = [j + (i - 1) * 0.18 for j in range(len(ab))]
            ax.scatter([f(g) for g in ab], ys, s=26, marker=MARKERS[i], color=SERIES[i], edgecolor="white",
                       linewidth=0.8, label=lab, zorder=3)
        ax.set_xscale("log")
        ax.xaxis.set_major_locator(LogLocator(base=10, subs=(0.25, 0.5, 1, 2, 4, 8)))
        ax.xaxis.set_major_formatter(FuncFormatter(times_fmt))
        ax.xaxis.set_minor_formatter(FuncFormatter(lambda x, _: ""))
        ax.set_yticks(range(len(ab)))
        ax.set_yticklabels([f"{short(g)}  (m/n {mn[g]:.0f})" for g in ab])
        ax.grid(axis="x", color=GRID, lw=0.8, zorder=0)
        ax.set_ylim(-0.7, len(ab) - 0.3)
        ax.set_xlabel("rapporto dei tempi (scala log; > 1 = vince la variante al denominatore)")
        ax.set_title(f"Ablazione a parità di codice, grafi per m/n crescente — {gpu_label}", loc="left", pad=14)
        note(ax, note_text)
        ax.legend(loc="upper center", bbox_to_anchor=(0.5, -0.09 - 0.25 / max(len(ab), 1)), ncol=2, fontsize=8)
        save(fig, out, "ablazione_cc_msf.png")

    # 5. ECL-MST as published against ECL-MST with our threshold fix
    fx = [g for g in graphs if all((g, c) in mean for c in ("prd-auto", "ecl-rep", "ecl-fix"))]
    if fx:
        fx.sort(key=lambda g: mean[(g, "ecl-rep")] / mean[(g, "prd-auto")])
        fig, ax = plt.subplots(figsize=(8.2, 0.32 * len(fx) + 1.6))
        ax.axvline(1.0, color=REF, lw=1.2, zorder=1)
        a = [mean[(g, "ecl-rep")] / mean[(g, "prd-auto")] for g in fx]
        b = [mean[(g, "ecl-fix")] / mean[(g, "prd-auto")] for g in fx]
        for j in range(len(fx)):
            ax.plot([a[j], b[j]], [j, j], color="#c8c8c8", lw=2, zorder=2, solid_capstyle="round")
        ax.scatter(a, range(len(fx)), s=30, marker=MARKERS[0], color=SERIES[0], edgecolor="white", linewidth=0.8,
                   zorder=3, label="contro ECL-MST pubblicato (ecl-rep)")
        ax.scatter(b, range(len(fx)), s=30, marker=MARKERS[1], color=SERIES[1], edgecolor="white", linewidth=0.8,
                   zorder=3, label="contro ECL-MST con soglia corretta (ecl-fix, 256 campioni)")
        ax.set_xscale("log")
        ax.xaxis.set_major_locator(LogLocator(base=10, subs=(0.25, 0.5, 1, 2, 4, 8)))
        ax.xaxis.set_major_formatter(FuncFormatter(times_fmt))
        ax.xaxis.set_minor_formatter(FuncFormatter(lambda x, _: ""))
        ax.set_yticks(range(len(fx)))
        ax.set_yticklabels([short(g) for g in fx])
        ax.grid(axis="x", color=GRID, lw=0.8, zorder=0)
        ax.set_ylim(-0.7, len(fx) - 0.3)
        ax.set_xlabel(f"speedup di PRD (regola a priori) su ECL-MST (scala log); media geom. "
                      f"{gm(a):.2f}x contro ecl-rep, {gm(b):.2f}x contro ecl-fix")
        ax.set_title(f"Quanto dello speedup recupera ECL-MST con una soglia migliore — {gpu_label}", loc="left", pad=14)
        note(ax, note_text)
        ax.legend(loc="upper center", bbox_to_anchor=(0.5, -0.1 - 0.25 / max(len(fx), 1)), ncol=1, fontsize=8)
        save(fig, out, "controllo_ecl_fix.png")


def plot_rounds(d, out_root):
    sweep = list(csv.DictReader(open(os.path.join(d, "sweep.csv"), newline="")))
    trace = list(csv.DictReader(open(os.path.join(d, "trace.csv"), newline="")))
    env = open(os.path.join(d, "env.txt")).read() if os.path.exists(os.path.join(d, "env.txt")) else ""
    gpu = "gpu"
    for line in env.splitlines():
        if line.startswith("NVIDIA") or "GeForce" in line or "RTX" in line:
            gpu = line.split(",")[0].strip().replace(" ", "_")
            break
    out = os.path.join(out_root, gpu)
    gpu_label = gpu.replace("_", " ")
    graphs = []
    for r in sweep:
        if r["graph"] not in graphs:
            graphs.append(r["graph"])

    def series(g, mode, gr):
        pts = {}
        for r in sweep:
            if r["graph"] != g or r["t"] not in ("0", "0.000", "0.0") or int(r["R"]) < 0 or float(r["ms"]) <= 0:
                continue
            if float(r["c"]) != 1.5:
                continue
            R = int(r["R"])
            if R == 0 or (r["mode"] == mode and float(r["g"]) == gr):
                if R == 0 and r["mode"] != mode and mode != "msf":
                    pass
                if R == 0 and r["mode"] != ("msf" if mode == "msf" else "cc"):
                    continue
                pts[R] = float(r["ms"])
        return sorted(pts.items())

    # 4. time against the number of rounds, small multiples
    cols = 4
    rows_n = math.ceil(len(graphs) / cols)
    fig, axs = plt.subplots(rows_n, cols, figsize=(11, 2.4 * rows_n + 0.8), squeeze=False)
    spec = [("cc", 1.0, "PRD-CC, budget fisso (g=1)"), ("cc", 2.0, "PRD-CC, budget x2 per round (g=2)"),
            ("msf", 1.0, "PRD-MSF")]
    for k, g in enumerate(graphs):
        ax = axs[k // cols][k % cols]
        for i, (mode, gr, lab) in enumerate(spec):
            pts = series(g, mode, gr)
            if not pts:
                continue
            ax.plot([p[0] for p in pts], [p[1] for p in pts], color=SERIES[i], lw=2, marker=MARKERS[i],
                    ms=4.5, markeredgecolor="white", markeredgewidth=0.6, label=lab, zorder=3)
        ax.set_title(short(g), fontsize=9, loc="left")
        ax.grid(color=GRID, lw=0.7)
        ax.set_ylim(bottom=0)
        ax.set_xticks(range(0, 7))
        if k % cols == 0:
            ax.set_ylabel("ms")
        if k // cols == rows_n - 1:
            ax.set_xlabel("round di potatura (0 = solo finisher)")
    for k in range(len(graphs), rows_n * cols):
        axs[k // cols][k % cols].axis("off")
    h, lab = axs[0][0].get_legend_handles_labels()
    fig.legend(h, lab, loc="lower center", ncol=3, bbox_to_anchor=(0.5, -0.01), fontsize=9)
    fig.suptitle(f"Tempo totale in funzione del numero di round (scale y indipendenti) — {gpu_label}",
                 x=0.01, ha="left", fontweight="bold", fontsize=11)
    fig.tight_layout(rect=(0, 0.04, 1, 0.97))
    save(fig, out, "round_tempo_vs_R.png")

    # 5. kernel phases, ECL-MST against PRD-CC (nsys, per computation)
    runs = 5
    cat_ecl = {"initWL": "scansione CSR / costruzione liste", "initPM": "Borůvka", "kernel1": "Borůvka",
               "kernel2": "Borůvka", "kernel3": "Borůvka"}

    def cat_prd(k):
        return "Borůvka" if k.startswith("k_fin") else "potatura"
    cats = ["scansione CSR / costruzione liste", "potatura", "Borůvka"]
    colors = {cats[0]: SERIES[1], cats[1]: SERIES[2], cats[2]: SERIES[0]}
    data = {}
    for f in glob.glob(os.path.join(d, "nsys", "*_cuda_gpu_kern_sum.csv")):
        base = os.path.basename(f).replace("_cuda_gpu_kern_sum.csv", "")
        if base.startswith("ecl-"):
            prog, g = "ECL-MST", base[4:]
        elif base.startswith("prd-cc-"):
            prog, g = "PRD-CC", base[7:]
        else:
            continue
        rows = list(csv.reader(open(f, newline="")))
        h = rows[0]
        it = next(i for i, c in enumerate(h) if "Total Time" in c)
        iname = next(i for i, c in enumerate(h) if c.strip() == "Name")
        acc = defaultdict(float)
        for r in rows[1:]:
            if len(r) <= iname:
                continue
            k = r[iname].split("(")[0].replace("void ", "").split("<")[0].strip()
            c = cat_ecl.get(k, "Borůvka") if prog == "ECL-MST" else cat_prd(k)
            acc[c] += float(r[it]) / 1e6 / runs
        data[(g, prog)] = acc
    gs = [g for g in graphs if (g, "ECL-MST") in data and (g, "PRD-CC") in data]
    if gs:
        gs.sort(key=lambda g: sum(data[(g, "ECL-MST")].values()) / max(sum(data[(g, "PRD-CC")].values()), 1e-9))
        fig, ax = plt.subplots(figsize=(8.6, 0.62 * len(gs) + 1.4))
        ylabels, ypos = [], []
        y = 0
        for g in gs:
            for prog in ("PRD-CC", "ECL-MST"):
                left = 0.0
                for c in cats:
                    v = data[(g, prog)].get(c, 0.0)
                    if v > 0:
                        ax.barh(y, v, left=left, height=0.72, color=colors[c], edgecolor="white", linewidth=1.5,
                                label=c, zorder=2)
                        left += v
                ax.text(left + 0.4, y, f"{left:.1f} ms", va="center", fontsize=7.5, color=TEXT2)
                ylabels.append(f"{short(g)} · {prog}")
                ypos.append(y)
                y += 1
            y += 0.6
        ax.set_yticks(ypos)
        ax.set_yticklabels(ylabels, fontsize=8)
        ax.invert_yaxis()
        ax.grid(axis="x", color=GRID, lw=0.8, zorder=0)
        ax.set_xlabel("ms per calcolo (somma dei kernel, nsys)")
        hh, ll = ax.get_legend_handles_labels()
        uniq = dict(zip(ll, hh))
        ax.legend([uniq[c] for c in cats if c in uniq], [c for c in cats if c in uniq], loc="upper center",
                  bbox_to_anchor=(0.5, -0.06 - 0.3 / len(gs)), ncol=3, fontsize=8)
        ax.set_title(f"Dove va il tempo: fasi dei kernel, ECL-MST contro PRD-CC — {gpu_label}", loc="left")
        save(fig, out, "fasi_kernel.png")

    # 6. round 0: light subgraph connectivity against what it removes. The x axis counts the light
    # components in excess of the final forest (n - |MSF|): vertices isolated in the whole graph
    # (many in R-MAT) are components that no budget can merge, and say nothing about the pivot
    final = {}
    for r in trace:
        if r["kind"] == "total" and r["mode"] == "cc" and float(r["c"]) == 1.5 and float(r["g"]) == 1.0:
            final[r["graph"]] = int(r["n"]) - int(r["nr_out"])
    pts = []
    for r in trace:
        if r["kind"] == "round" and r["mode"] == "cc" and float(r["c"]) == 1.5 and float(r["g"]) == 1.0                 and r["round"] == "0" and r["graph"] in final:
            n = int(r["n"])
            na, nb = int(r["na_in"]), int(r["na_out"])
            pts.append((short(r["graph"]), (int(r["light_comps"]) - final[r["graph"]]) / n, 100 * (na - nb) / na))
    if pts:
        fig, ax = plt.subplots(figsize=(7.4, 4.8))
        ax.scatter([p[1] for p in pts], [p[2] for p in pts], s=40, color=SERIES[0], edgecolor="white",
                   linewidth=0.8, zorder=3)
        placed = []
        for name, x, yv in sorted(pts, key=lambda p: -p[2]):
            dy = 3
            for px, py in placed:  # labels of nearby points go below
                if abs(px - x) < 0.06 and abs(py - yv) < 4:
                    dy = -10
            placed.append((x, yv))
            ax.annotate(name, (x, yv), xytext=(5, dy), textcoords="offset points", fontsize=7.5, color=TEXT)
        ax.grid(color=GRID, lw=0.8, zorder=0)
        ax.set_xlim(-0.03, 1.03)
        ax.set_ylim(-3, 103)
        ax.set_xlabel("componenti leggere in eccesso / n  (componenti dopo il round 0 − componenti dell'MSF)")
        ax.set_ylabel("archi tolti dal round 0 (%)")
        ax.set_title(f"Round 0 (c=1.5): connessione del sottografo leggero e potatura — {gpu_label}", loc="left")
        save(fig, out, "percolazione_round0.png")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--bench")
    ap.add_argument("--rounds")
    ap.add_argument("--out", default="res/plots")
    ap.add_argument("--note", default="", help="one line printed under the title of the --bench charts")
    a = ap.parse_args()
    plt.rcParams.update(STYLE)
    if a.bench:
        plot_bench(a.bench, a.out, a.note)
    if a.rounds:
        plot_rounds(a.rounds, a.out)
    if not a.bench and not a.rounds:
        ap.print_help()


if __name__ == "__main__":
    main()
