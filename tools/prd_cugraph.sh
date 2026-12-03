#!/usr/bin/env bash
# cuGraph's minimum_spanning_tree (RAFT Borůvka) on the PRD-MST benchmark graphs.
# Run from the project root after tools/prd_build.sh and the graph scripts.
#
#   tools/prd_cugraph.sh                       the graphs of results/reps-*/ (default list)
#   tools/prd_cugraph.sh real-orkut rmat-s23   only these
#   REPS=5 RUNS=5 tools/prd_cugraph.sh
#
# Installs cuGraph from pypi.nvidia.com in build/cugraph-venv on the first run (cu13 wheels,
# cu12 if those are missing: a CUDA 13 driver runs both). Each repetition is a fresh
# process that keeps the best of RUNS MST calls, as prd_bench_reps.sh does for the others.
# Output: results/cugraph-<gpu>-<date>/ with env.txt, raw.csv (same columns as
# prd_bench_reps.sh) and summary.txt (mean +- sd of the MST call and of the graph build).
set -euo pipefail

REPS=${REPS:-5}
RUNS=${RUNS:-5}
D=res/mst/egr
V=build/cugraph-venv
DEFAULT=(grid2d-2k rgg-4m-d8 rgg-1m-d32 rgg-250k-d128 er-1m-d32 er-250k-d128
         real-pokec real-wiki-topcats real-gplus real-orkut
         grid2d-8k rgg-16m-d8 rgg-4m-d32 rgg-1m-d128 er-4m-d32 er-1m-d128 rmat-s22 rmat-s23
         real-lj real-hollywood real-usa-road-rw real-indochina
         real-europe-osm-rw real-indochina-rw real-uk-2002-rw)
if (($#)); then GRAPHS=("$@"); else
    GRAPHS=(); for g in "${DEFAULT[@]}"; do [[ -s "$D/$g.egr" ]] && GRAPHS+=("$g"); done
fi
[[ -x bin/prd_mst ]] || { echo "bin/prd_mst missing: run tools/prd_build.sh"; exit 1; }

if [[ ! -x "$V/bin/python" ]]; then
    python3 -m venv "$V" || { apt-get install -y -qq python3-venv >/dev/null && python3 -m venv "$V"; }
    "$V/bin/pip" install -q --upgrade pip
    "$V/bin/pip" install -q --extra-index-url=https://pypi.nvidia.com cugraph-cu13 ||
        "$V/bin/pip" install -q --extra-index-url=https://pypi.nvidia.com cugraph-cu12
fi
"$V/bin/python" -c 'import cugraph; print("cugraph", cugraph.__version__)'

gpu=$(nvidia-smi --query-gpu=name --format=csv,noheader | head -n1 | tr ' ' '_')
OUT="results/cugraph-$gpu-$(date +%Y%m%d-%H%M)"
mkdir -p "$OUT"
{
    echo "date: $(date -Is)"
    nvidia-smi --query-gpu=name,memory.total,driver_version,compute_cap --format=csv
    "$V/bin/python" -c 'import cugraph, cudf, sys; print("python", sys.version.split()[0], "cugraph", cugraph.__version__, "cudf", cudf.__version__)'
    "$V/bin/pip" list 2>/dev/null | grep -iE '^(pylibraft|libraft|cugraph|libcugraph)' || true
    echo "TurboGraph: $(git rev-parse --short HEAD 2>/dev/null || echo '?')"
    echo "REPS=$REPS RUNS=$RUNS"
    echo "graphs: ${GRAPHS[*]}"
} >"$OUT/env.txt"
cat "$OUT/env.txt"

CSV="$OUT/raw.csv"
echo "gpu,graph,n,m,config,rep,ms,check" >"$CSV"
for g in "${GRAPHS[@]}"; do
    for ((r = 1; r <= REPS; r++)); do
        "$V/bin/python" tools/prd_cugraph.py "$CSV" "$RUNS" "$r" "$D/$g.egr" 2>&1 | grep -E '^(==|RESULT|  MISMATCH|  no ref)|Error|error' ||
            echo "$gpu,$g,0,0,cugraph,$r,-1,FAIL" >>"$CSV"
    done
done

awk -F, 'NR > 1 && $8 != "FAIL" { k = $2 SUBSEP $5; s[k] += $7; q[k] += $7 * $7; c[k]++
    if (!($2 in seen)) { seen[$2] = 1; order[++ng] = $2 } }
NR > 1 && $8 == "FAIL" { fail[$2]++ }
END { printf "%-20s %22s %22s\n", "graph", "cugraph mst mean+-sd", "graph build mean+-sd"
    for (j = 1; j <= ng; j++) { g = order[j]; printf "%-20s", g
        split("cugraph cugraph-build", cf, " ")
        for (i = 1; i <= 2; i++) { k = g SUBSEP cf[i]
            if (c[k]) { m = s[k] / c[k]; v = q[k] / c[k] - m * m; printf " %13.2f +- %6.2f", m, (v > 0 ? sqrt(v) : 0) }
            else printf " %22s", "FAIL" }
        printf "\n" }
    for (g in fail) printf "FAILED: %s (%d)\n", g, fail[g] }' "$CSV" | tee "$OUT/summary.txt"
echo "results in $OUT"
