#!/usr/bin/env python3
"""cuGraph minimum_spanning_tree (RAFT's Borůvka solver) on the .egr graphs of the PRD-MST
benchmark, timed like the other programs: graph already on the GPU, best of RUNS calls in
one process. Run through tools/prd_cugraph.sh, which installs cuGraph in a venv.

    python tools/prd_cugraph.py OUT.csv RUNS REP graph.egr...

For each graph it calls the MST RUNS times and appends to OUT.csv, in the format of
tools/prd_bench_reps.sh,
    gpu,graph,n,m,config,rep,ms,check
one line with config "cugraph" (best MST call) and one with "cugraph-build" (best time to
build the cuGraph Graph from the edge list, renumbering included: not part of the MST time).
check, in repetition 1 only: MST weight and edge count against bin/prd_mst's own
Kruskal-checked result; "-" in the later repetitions.
Weights are passed as float64, so the integer weights below 2^30 stay exact.
"""
import re
import subprocess
import sys
import time

import numpy as np
import cupy as cp
import cudf
import cugraph


def read_egr(path):
    with open(path, "rb") as f:
        n, dm = np.fromfile(f, dtype=np.int32, count=2)
        nindex = np.fromfile(f, dtype=np.int32, count=n + 1)
        nlist = np.fromfile(f, dtype=np.int32, count=dm)
        wt = np.fromfile(f, dtype=np.int32, count=dm)
    if len(wt) != dm:
        raise SystemExit(f"{path}: truncated or without weights")
    src = np.repeat(np.arange(n, dtype=np.int32), np.diff(nindex))
    keep = src < nlist  # each undirected edge once
    return int(n), src[keep], nlist[keep], wt[keep].astype(np.float64)


def reference(path):
    """MST weight and edge count from PRD-MST, which checks itself against Kruskal."""
    out = subprocess.run(["bin/prd_mst", path, "-r", "1"], capture_output=True, text=True).stdout
    m = re.search(r"Kruskal: edges (\d+), weight (\d+) -> OK", out)
    return (int(m.group(1)), int(m.group(2))) if m else None


def sync():
    cp.cuda.runtime.deviceSynchronize()


def main():
    out_csv, runs, rep, paths = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4:]
    gpu = cp.cuda.runtime.getDeviceProperties(0)["name"].decode().replace(" ", "_")
    with open(out_csv, "a") as csv:
        for path in paths:
            name = path.rsplit("/", 1)[-1].removesuffix(".egr")
            n, s, d, w = read_egr(path)
            m = len(s)
            print(f"== {name} (n {n}, m {m})", flush=True)
            ref = reference(path) if rep == 1 else None
            df = cudf.DataFrame({"src": s, "dst": d, "wt": w})
            del s, d, w
            best = bestb = None
            chk = "-"
            for r in range(1, runs + 1):
                sync(); t0 = time.perf_counter()
                G = cugraph.Graph(directed=False)
                G.from_cudf_edgelist(df, source="src", destination="dst", edge_attr="wt")
                sync(); tb = (time.perf_counter() - t0) * 1e3
                sync(); t0 = time.perf_counter()
                T = cugraph.minimum_spanning_tree(G, weight="wt")
                sync(); ms = (time.perf_counter() - t0) * 1e3
                el = T.view_edge_list()
                wcol = [c for c in el.columns if c not in ("src", "dst")][0]
                cnt, tw = len(el), int(round(float(el[wcol].sum())))
                if rep == 1 and r == 1:
                    if ref is None:
                        chk = "FAIL"
                        print("  no reference weight from bin/prd_mst", flush=True)
                    elif (cnt, tw) in ((ref[0], ref[1]), (2 * ref[0], 2 * ref[1])):  # once or both directions
                        chk = "ok"
                    else:
                        chk = "FAIL"
                        print(f"  MISMATCH: cuGraph {cnt} edges weight {tw}, "
                              f"Kruskal {ref[0]} edges weight {ref[1]}", flush=True)
                print(f"  run {r}: mst {ms:9.3f} ms  build {tb:9.3f} ms  edges {cnt} weight {tw}", flush=True)
                best = ms if best is None else min(best, ms)
                bestb = tb if bestb is None else min(bestb, tb)
                del G, T, el
            csv.write(f"{gpu},{name},{n},{m},cugraph,{rep},{best:.3f},{chk}\n")
            csv.write(f"{gpu},{name},{n},{m},cugraph-build,{rep},{bestb:.3f},-\n")
            csv.flush()
            print(f"RESULT {name} cugraph_ms={best:.3f} build_ms={bestb:.3f} {chk}", flush=True)
            del df


if __name__ == "__main__":
    main()
