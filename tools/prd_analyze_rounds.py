#!/usr/bin/env python3
"""Analysis of tools/prd_profile_rounds.sh: writes a Markdown report on stdout.

    python3 tools/prd_analyze_rounds.py results/rounds-<gpu>-<date> [--runs 5] > report.md

Standard library only. Sections:
  1. time against the number of rounds R (sweep.csv): best R (oracle), the -t 0.2 rule,
     the finisher alone; how much an oracle stop would gain
  2. every round (trace.csv): light edges, light components, what it removes, what it costs
     per phase, and its marginal value = finisher time saved - round time (from the sweep)
  3. stopping rules replayed on the trace, priced with the sweep: fixed thresholds t, and a
     cost-based rule (continue while the predicted removal of the next round saves more
     finisher time than the round costs); rho = finisher cost per edge / round cost per edge
  4. growth of the light budget (-g) and its size (-c)
  5. kernels under nsys: ECL-MST against PRD-MST by phase
"""
import csv
import glob
import math
import os
import sys
from collections import defaultdict


def fnum(x):
    try:
        return float(x)
    except (TypeError, ValueError):
        return float("nan")


def read_csv(path):
    if not os.path.exists(path):
        return []
    with open(path, newline="") as f:
        return list(csv.DictReader(f))


def fmt(x, d=2):
    if x is None or (isinstance(x, float) and math.isnan(x)):
        return "-"
    return f"{x:.{d}f}"


def table(head, rows):
    out = ["| " + " | ".join(head) + " |", "|" + "---|" * len(head)]
    out += ["| " + " | ".join(str(c) for c in r) + " |" for r in rows]
    return "\n".join(out)


def geomean(xs):
    xs = [x for x in xs if x and x > 0 and not math.isnan(x)]
    return math.exp(sum(map(math.log, xs)) / len(xs)) if xs else float("nan")


def main():
    try:
        sys.stdout.reconfigure(encoding="utf-8")
    except AttributeError:
        pass
    args = sys.argv[1:]
    runs = 5
    if "--runs" in args:
        i = args.index("--runs")
        runs = int(args[i + 1])
        del args[i:i + 2]
    if not args:
        print(__doc__)
        sys.exit(1)
    out = args[0]
    trace = read_csv(os.path.join(out, "trace.csv"))
    sweep = [r for r in read_csv(os.path.join(out, "sweep.csv")) if r["check"] != "FAIL" and fnum(r["ms"]) > 0]
    fails = [r for r in read_csv(os.path.join(out, "sweep.csv")) if r["check"] == "FAIL"]

    graphs = []
    for r in sweep + trace:
        if r["graph"] not in graphs:
            graphs.append(r["graph"])

    # sweep[(graph, mode, c, g, t, R)] -> row
    S = {}
    for r in sweep:
        key = (r["graph"], r["mode"], fnum(r["c"]), fnum(r["g"]), fnum(r["t"]), int(r["R"]))
        S[key] = r

    def sw(g, mode, c, gr, t, R):
        return S.get((g, mode, float(c), float(gr), float(t), int(R)))

    def sw_R(g, mode, c, gr, R):  # exactly R rounds (-t 0); R=0 does not depend on g
        if R == 0:
            return sw(g, mode, c, 1, 0, 0) or sw(g, "cc", c, 1, 0, 0)
        return sw(g, mode, c, gr, 0, R)

    # trace[(graph, mode, c, g)] -> {"round": [...], "fin": [...], "total": row}
    T = defaultdict(lambda: {"round": [], "msf_round": [], "fin": [], "light_fin": [], "total": None})
    for r in trace:
        key = (r["graph"], r["mode"], fnum(r["c"]), fnum(r["g"]))
        if r["kind"] == "total":
            T[key]["total"] = r
        else:
            T[key][r["kind"]].append(r)

    p = print
    p(f"# Profilazione dei round di PRD-MST — `{os.path.basename(out.rstrip('/'))}`\n")
    env = os.path.join(out, "env.txt")
    if os.path.exists(env):
        p("```\n" + open(env).read().strip() + "\n```\n")
    if fails:
        p("**Esecuzioni fallite:** " + ", ".join(f"{r['graph']} {r['mode']} R={r['R']} t={r['t']}" for r in fails) + "\n")

    # ------------------------------------------------------------------ 1. time vs R
    p("## 1. Tempo in funzione del numero di round\n")
    p("Ogni cella: tempo totale in ms (migliore di RUNS) con esattamente R round (`-t 0 -R R`), "
      "R = 0 è il solo finisher. **oracolo** = il migliore R; **t=0.2** = la regola attuale "
      "(`-c 1.5 -t 0.2`), tra parentesi i round che fa.\n")
    Rs = sorted({int(r["R"]) for r in sweep if int(r["R"]) >= 0})
    rows = []
    summary = []
    for g in graphs:
        for mode, gr in (("cc", 1), ("msf", 1), ("cc", 1.5), ("cc", 2)):
            cells, best = [], None
            for R in Rs:
                r = sw_R(g, mode, 1.5, gr, R)
                v = fnum(r["ms"]) if r else float("nan")
                cells.append(v)
                if r and (best is None or v < best[1]):
                    best = (R, v)
            if best is None:
                continue
            ref = sw(g, mode, 1.5, 1, 0.2, -1) if gr == 1 else None
            fin0 = cells[0] if Rs and Rs[0] == 0 else float("nan")
            row = [g, f"{mode} g={gr}"] + [("**" + fmt(v) + "**") if best and v == best[1] else fmt(v) for v in cells]
            row += [f"R={best[0]}", fmt(fnum(ref["ms"])) + f" ({ref['rounds']})" if ref else "-",
                    fmt(fnum(ref["ms"]) / best[1]) + "x" if ref else "-"]
            rows.append(row)
            if ref:
                summary.append((g, mode, best, fnum(ref["ms"]), int(ref["rounds"]), fin0))
    p(table(["grafo", "config"] + [f"R={R}" for R in Rs] + ["oracolo", "t=0.2 (round)", "t=0.2 / oracolo"], rows))
    p()
    if summary:
        p("Riassunto (cc e msf con g=1): quanto si perde con la regola t=0.2 rispetto al miglior numero "
          "di round, e se la potatura conviene affatto (oracolo contro solo finisher).\n")
        rows = []
        for g, mode, best, ref, rref, fin0 in summary:
            rows.append([g, mode, f"{best[0]} / {rref}", fmt(best[1]), fmt(ref), fmt(100 * (ref / best[1] - 1), 1) + "%",
                         fmt(fin0), fmt(fin0 / best[1]) + "x"])
        p(table(["grafo", "modo", "R oracolo / R t=0.2", "ms oracolo", "ms t=0.2", "perdita t=0.2",
                 "ms solo finisher", "guadagno potatura"], rows))
        for mode in ("cc", "msf"):
            xs = [ref / best[1] for g, m, best, ref, _, _ in summary if m == mode]
            if xs:
                p(f"\n- {mode}: t=0.2 è in media geometrica {fmt(100 * (geomean(xs) - 1), 1)}% sopra l'oracolo "
                  f"(peggiore {fmt(100 * (max(xs) - 1), 1)}%).")
        p()

    # ------------------------------------------------------------------ 2. every round
    p("## 2. Round per round (trace, cc c=1.5 g=1, fino a quando un round non toglie nulla)\n")
    p("- **leggeri/attivi**: frazione degli archi attivi sotto il pivot; **comp/n**: componenti leggere per vertice "
      "(vicino a 1 = il sottografo leggero è sotto la soglia di percolazione e non pota);\n"
      "- **tolti %att**: archi tolti / archi attivi all'inizio del round; **cum % rimovibili**: archi tolti finora / "
      "archi che non sono nell'MST (m − |MST|): 100% = potatura perfetta;\n"
      "- tempi per fase in ms (eventi CUDA): pivot+init, hook leggeri, compress, prune+compattazione; "
      "**ns/arco** = tempo del round / archi attivi;\n"
      "- **valore** = (finisher(R=k) − finisher(R=k+1)) − (potatura(R=k+1) − potatura(R=k)) dalla sweep, in ms: "
      "positivo = il round k si ripaga.\n")
    rho_all = []
    for g in graphs:
        key = (g, "cc", 1.5, 1.0)
        tr = T.get(key)
        if not tr or not tr["round"]:
            continue
        tot = tr["total"]
        m = int(tot["na_in"]) if tot else int(tr["round"][0]["m"])
        n = int(tr["round"][0]["n"])
        mst = int(tot["nr_out"]) if tot else n - 1
        removable = max(m - mst, 1)
        p(f"### {g} (n {n}, m {m}, m/n {m / n:.1f}, |MST| {mst})\n")
        rows, cum = [], 0
        for r in sorted(tr["round"], key=lambda r: int(r["round"])):
            k = int(r["round"])
            na, nb, nl = int(r["na_in"]), int(r["na_out"]), int(r["n_light"])
            cum += na - nb
            ms = fnum(r["ms_sum"])
            val = "-"
            a, b = sw_R(g, "cc", 1.5, 1, k), sw_R(g, "cc", 1.5, 1, k + 1)
            if a and b:
                v = (fnum(a["fin_ms"]) - fnum(b["fin_ms"])) - (fnum(b["prune_ms"]) - fnum(a["prune_ms"]))
                val = ("+" if v >= 0 else "") + fmt(v)
            rows.append([k, fmt(fnum(r["qr"]), 3), fmt(nl / max(na, 1), 3), fmt(int(r["light_comps"]) / n, 3),
                         fmt(100 * (na - nb) / max(na, 1), 1), fmt(100 * cum / removable, 1), fmt(nb / n),
                         fmt(fnum(r["ms_a"])), fmt(fnum(r["ms_b"])), fmt(fnum(r["ms_c"])), fmt(fnum(r["ms_d"])),
                         fmt(ms), fmt(1e6 * ms / max(na, 1), 2), val])
        p(table(["r", "q", "leggeri/attivi", "comp/n", "tolti %att", "cum % rimovibili", "attivi dopo /n",
                 "pivot", "hook", "compress", "prune", "round ms", "ns/arco", "valore ms"], rows))
        fin = tr["fin"]
        if fin:
            fms = sum(fnum(r["ms_sum"]) for r in fin)
            na0 = int(fin[0]["na_in"])
            ph = [sum(fnum(r[c]) for r in fin) for c in ("ms_a", "ms_b", "ms_c", "ms_d")]
            p(f"\nFinisher dopo {len(tr['round'])} round: {len(fin)} iterazioni, {fmt(fms)} ms su {na0} archi "
              f"(min {fmt(ph[0])}, hook {fmt(ph[1])}, jump {fmt(ph[2])}, compact {fmt(ph[3])}); "
              f"iterazione 1: {fmt(fnum(fin[0]['ms_sum']))} ms = {fmt(100 * fnum(fin[0]['ms_sum']) / max(fms, 1e-9), 0)}%.")
        # rho: finisher cost per edge (finisher alone, R=0) / round cost per active edge (round 0)
        f0 = sw_R(g, "cc", 1.5, 1, 0)
        r0 = tr["round"][0]
        if f0:
            fin_ns = 1e6 * fnum(f0["fin_ms"]) / m
            rnd_ns = 1e6 * fnum(r0["ms_sum"]) / int(r0["na_in"])
            rho_all.append((g, fin_ns, rnd_ns, fin_ns / rnd_ns))
            p(f"\nrho = finisher {fmt(fin_ns)} ns/arco (solo finisher su m) / round 0 {fmt(rnd_ns)} ns/arco = "
              f"**{fmt(fin_ns / rnd_ns)}**: un round conviene se toglie più di circa 1/rho = "
              f"{fmt(100 * rnd_ns / fin_ns, 1)}% degli archi attivi.")
        # msf rounds of the same graph, for the comparison
        mr = T.get((g, "msf", 1.5, 1.0))
        if mr and mr["msf_round"]:
            rows = []
            for r in sorted(mr["msf_round"], key=lambda r: int(r["round"])):
                na, nb = int(r["na_in"]), int(r["na_out"])
                rows.append([r["round"], r["n_light"], fmt(100 * (na - nb) / max(na, 1), 1), fmt(nb / n),
                             fmt(fnum(r["ms_a"])), fmt(fnum(r["ms_b"])), fmt(fnum(r["ms_c"])), fmt(fnum(r["ms_sum"]))])
            p("\nStesso grafo, ablazione msf (parte leggera risolta con il suo MSF):\n")
            p(table(["r", "leggeri", "tolti %att", "attivi dopo /n", "pivot+split", "Borůvka leggeri", "filter",
                     "round ms"], rows))
        p()
    if rho_all:
        p("### rho per grafo\n")
        p("Se rho è circa costante tra i grafi, una soglia fissa t ≈ 1/rho è già la regola giusta; se varia molto "
          "serve una regola dinamica che stimi rho a runtime (il round 0 misura già il proprio costo per arco).\n")
        p(table(["grafo", "finisher ns/arco", "round0 ns/arco", "rho", "soglia 1/rho"],
                [[g, fmt(a), fmt(b), fmt(c), fmt(100 / c, 1) + "%"] for g, a, b, c in rho_all]))
        p()

    # ------------------------------------------------------------------ 3. stopping rules
    p("## 3. Regole di arresto rigiocate sul trace\n")
    p("Il trace (cc c=1.5 g=1, `-t 0`) dà per ogni round gli archi tolti; ogni regola sceglie dopo quanti round "
      "fermarsi usando solo informazioni disponibili a runtime, e il suo tempo è quello misurato nella sweep con "
      "esattamente quei round (le scelte oltre RMAX restano senza tempo).\n"
      "- **t=x**: si ferma dopo il primo round che toglie meno di x degli archi attivi (la regola attuale);\n"
      "- **costo**: dopo il round k prevede che il round k+1 tolga removed_k·(removed_k/removed_{k−1}) archi e "
      "costi round_k·na_out/na_in; continua se rho_g·(costo per arco del round)·(archi previsti) > costo previsto, "
      "con rho_g misurato su quel grafo (limite superiore di una regola calibrata);\n"
      "- **costo rho=med**: la stessa con la mediana di rho su tutti i grafi (una sola costante, realistica);\n"
      "- **skip0**: come t=0.2, ma se il round 0 toglie meno di 1/rho_med degli archi si salta del tutto la "
      "potatura (il round 0 è già pagato).\n")
    rho_med = sorted(x[3] for x in rho_all)[len(rho_all) // 2] if rho_all else 3.0
    rho_of = {g: c for g, _, _, c in rho_all}

    def stop_threshold(rounds, t):
        for i, r in enumerate(rounds):
            na, nb = int(r["na_in"]), int(r["na_out"])
            if na - nb == 0 or na - nb < t * na:
                return i + 1
        return len(rounds)

    def stop_cost(rounds, rho):
        for i, r in enumerate(rounds):
            na, nb = int(r["na_in"]), int(r["na_out"])
            rem = na - nb
            if rem == 0:
                return i + 1
            if i == 0:
                if rem * rho < na:  # round 0 did not pay: stop (its cost is spent)
                    return 1
                continue
            prev = int(rounds[i - 1]["na_in"]) - int(rounds[i - 1]["na_out"])
            pred_rem = rem * rem / max(prev, 1)
            ms = fnum(r["ms_sum"])
            pred_cost = ms * nb / na
            if rho * (ms / na) * pred_rem < pred_cost:
                return i + 1
        return len(rounds)

    rules = [("t=0.05", lambda g, rs: stop_threshold(rs, 0.05)), ("t=0.1", lambda g, rs: stop_threshold(rs, 0.1)),
             ("t=0.2", lambda g, rs: stop_threshold(rs, 0.2)), ("t=0.3", lambda g, rs: stop_threshold(rs, 0.3)),
             ("t=0.5", lambda g, rs: stop_threshold(rs, 0.5)),
             ("costo", lambda g, rs: stop_cost(rs, rho_of.get(g, rho_med))),
             ("costo rho=med", lambda g, rs: stop_cost(rs, rho_med))]
    rows = []
    ratios = defaultdict(list)
    for g in graphs:
        tr = T.get((g, "cc", 1.5, 1.0))
        if not tr or not tr["round"]:
            continue
        rs = sorted(tr["round"], key=lambda r: int(r["round"]))
        opts = {R: fnum(sw_R(g, "cc", 1.5, 1, R)["ms"]) for R in Rs if sw_R(g, "cc", 1.5, 1, R)}
        if not opts:
            continue
        bestR = min(opts, key=opts.get)
        row = [g, f"{bestR}: {fmt(opts[bestR])}"]
        for name, rule in rules:
            k = rule(g, rs)
            v = opts.get(k)
            row.append(f"{k}: {fmt(v)}" if v else f"{k}: >RMAX")
            if v:
                ratios[name].append(v / opts[bestR])
        # skip0
        r0 = rs[0]
        rem0 = (int(r0["na_in"]) - int(r0["na_out"])) / int(r0["na_in"])
        if rem0 < 1 / rho_med and 0 in opts:
            v = opts[0] + fnum(r0["ms_sum"])  # finisher alone + the wasted round 0
            row.append(f"0+r0: {fmt(v)}")
        else:
            k = stop_threshold(rs, 0.2)
            v = opts.get(k)
            row.append(f"{k}: {fmt(v)}" if v else f"{k}: >RMAX")
        if v:
            ratios["skip0"].append(v / opts[bestR])
        rows.append(row)
    p(table(["grafo", "oracolo R: ms"] + [n for n, _ in rules] + ["skip0"], rows))
    p("\nMedia geometrica tempo / oracolo (1.00 = sceglie sempre il miglior R; solo grafi con tempo):\n")
    p(table(["regola", "media geom.", "peggiore", "grafi"],
            [[n, fmt(geomean(v), 3), fmt(max(v), 3), len(v)] for n, v in ratios.items() if v]))
    p(f"\nrho mediana usata: {fmt(rho_med)}.\n")

    # ------------------------------------------------------------------ 4. g and c
    p("## 4. Budget leggero: crescita -g e dimensione -c\n")
    rows = []
    for g in graphs:
        row = [g]
        for gr in (1, 1.5, 2):
            opts = {R: fnum(sw_R(g, "cc", 1.5, gr, R)["ms"]) for R in Rs if sw_R(g, "cc", 1.5, gr, R)}
            if opts:
                bR = min(opts, key=opts.get)
                row.append(f"{fmt(opts[bR])} (R={bR})")
            else:
                row.append("-")
        for c in (0.5, 0.75, 1, 1.5, 2, 3, 4):
            r = sw(g, "cc", c, 1, 0.2, -1)
            row.append(f"{fmt(fnum(r['ms']))} ({r['rounds']})" if r else "-")
        rows.append(row)
    p("Colonne g: migliore su R con c=1.5. Colonne c: regola t=0.2, g=1, tra parentesi i round.\n")
    p(table(["grafo", "g=1", "g=1.5", "g=2"] + [f"c={c}" for c in (0.5, 0.75, 1, 1.5, 2, 3, 4)], rows))
    p()
    # trace of g: how the light budget changes removal per round
    rows = []
    for g in graphs:
        for gr in (1.0, 1.5, 2.0):
            tr = T.get((g, "cc", 1.5, gr))
            if not tr or not tr["round"]:
                continue
            rs = sorted(tr["round"], key=lambda r: int(r["round"]))[:6]
            n = int(rs[0]["n"])
            rows.append([g, gr] + [f"{fmt(100 * (int(r['na_in']) - int(r['na_out'])) / int(r['na_in']), 0)}% "
                                   f"/{fmt(int(r['light_comps']) / n, 2)}" for r in rs])
    if rows:
        p("Tolti per round (% degli attivi) / componenti leggere per vertice, primi 6 round:\n")
        p(table(["grafo", "g"] + [f"r{i}" for i in range(6)], rows))
        p()

    # ------------------------------------------------------------------ 5. nsys
    p("## 5. Kernel sotto nsys: ECL-MST contro PRD-MST\n")
    files = sorted(glob.glob(os.path.join(out, "nsys", "*kern*sum*.csv")))
    if not files:
        p("(nessun CSV di nsys)\n")
    else:
        p(f"ms per calcolo (somma dei kernel / {runs} calcoli per processo). La differenza tra il tempo misurato "
          "(eventi, sweep t=0.2) e la somma dei kernel è sincronizzazione e lancio: per PRD una copia D2H per round "
          "e per iterazione del finisher.\n")

        def phase(name):
            k = name.split("(")[0].replace("void ", "").split("<")[0].strip()
            ecl = {"initPM": "init", "initWL": "worklist (scan CSR + filtro)", "kernel1": "minimo per componente",
                   "kernel2": "unione", "kernel3": "reset"}
            prd = {"k_pivot": "pivot+init", "k_init": "pivot+init", "k_hook_light": "hook leggeri",
                   "k_hook_light_plain": "hook leggeri", "k_compress": "compress", "k_prune": "prune+compatta",
                   "k_split": "msf split/filter", "k_roots": "msf split/filter", "k_filter": "msf split/filter",
                   "k_fin_init": "Borůvka", "k_fin_min": "Borůvka", "k_fin_hook": "Borůvka",
                   "k_fin_jump": "Borůvka", "k_fin_compact": "Borůvka"}
            return ecl.get(k) or prd.get(k) or k

        per = defaultdict(lambda: defaultdict(lambda: [0.0, 0]))  # file -> phase -> [ms, launches]
        for f in files:
            with open(f, newline="") as fh:
                rows = list(csv.reader(fh))
            hi = next((i for i, r in enumerate(rows) if any("Total Time" in c for c in r)), None)
            if hi is None:
                continue
            h = rows[hi]
            it = next(i for i, c in enumerate(h) if "Total Time" in c)
            ii = next((i for i, c in enumerate(h) if c.startswith("Instances") or c == "Calls"), None)
            iname = next(i for i, c in enumerate(h) if c.strip() == "Name")
            base = os.path.basename(f).split("_cuda_gpu_kern_sum")[0].split("_gpukernsum")[0]
            for r in rows[hi + 1:]:
                if len(r) <= iname:
                    continue
                ph = phase(r[iname])
                per[base][ph][0] += fnum(r[it]) / 1e6 / runs
                per[base][ph][1] += fnum(r[ii]) / runs if ii is not None else 0
        for g in graphs:
            names = [x for x in (f"ecl-{g}", f"prd-cc-{g}", f"prd-msf-{g}") if x in per]
            if not names:
                continue
            p(f"### {g}\n")
            rows = []
            for nm in names:
                tot = sum(v[0] for v in per[nm].values())
                meas = None
                if nm.startswith("prd-cc"):
                    r = sw(g, "cc", 1.5, 1, 0.2, -1)
                    meas = fnum(r["ms"]) if r else None
                elif nm.startswith("prd-msf"):
                    r = sw(g, "msf", 1.5, 1, 0.2, -1)
                    meas = fnum(r["ms"]) if r else None
                for ph, (ms, launches) in sorted(per[nm].items(), key=lambda x: -x[1][0]):
                    rows.append([nm.split(f"-{g}")[0], ph, fmt(ms, 3), fmt(100 * ms / max(tot, 1e-9), 0) + "%", fmt(launches, 1)])
                rows.append([nm.split(f"-{g}")[0], "**totale kernel**", f"**{fmt(tot, 3)}**", "",
                             f"misurato {fmt(meas)}" if meas else ""])
            p(table(["programma", "fase", "ms/calcolo", "quota", "lanci/calcolo"], rows))
            p()


if __name__ == "__main__":
    main()
