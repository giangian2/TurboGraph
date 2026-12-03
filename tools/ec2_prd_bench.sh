#!/usr/bin/env bash
# PRD-MST against ECL-MST on a Linux GPU machine (e.g. an EC2 g5/g6/p4 instance).
# Run from the project root; needs the CUDA toolkit, gcc, git, curl and zcat.
#
#   tools/ec2_prd_bench.sh            build, generate/convert graphs, run the table
#   ARCH=sm_86 RUNS=5 tools/ec2_prd_bench.sh
#   SKIP_REAL=1 tools/ec2_prd_bench.sh   synthetic graphs only (no SNAP download)
#
# ECL-MST is cloned from github.com/burtscher/ECL-MST and built in three variants,
# all with the same -O3 -arch as PRD:
#   ecl-once  the official main: one run per process (what the paper times)
#   ecl-rep   the same, 5 runs in the process, best kept (like PRD -r)
#   ecl-fix   ecl-rep with 256 samples for the filter threshold instead of 20
# PRD runs as PRD-CC (-c 1.5 -t 0.2), PRD-MSF (-m msf, the light part solved with its
# MSF as ECL-MST and GBBS do) and finisher only (-t 2). Every result is checked:
# ECL against its CPU MST ("all good"), PRD against Kruskal ("OK").
set -euo pipefail

RUNS=${RUNS:-5}
W=build/ec2
D=res/mst/egr
mkdir -p "$W" "$D" bin res/mst/raw res/mst/bin_real

if [[ -z "${ARCH:-}" ]]; then
    cap=$(nvidia-smi --query-gpu=compute_cap --format=csv,noheader | head -n1 | tr -d '.')
    ARCH="sm_${cap}"
fi
echo "GPU: $(nvidia-smi --query-gpu=name,memory.total --format=csv,noheader | head -n1), arch $ARCH"

# --- build ---------------------------------------------------------------------------
nvcc -O3 -arch="$ARCH" -o bin/prd_mst cuda/prd_mst.cu
gcc -std=gnu11 -O2 -o bin/gen_egr tools/gen_egr.c -lm
make --no-print-directory bin/snap_to_bin >/dev/null 2>&1 || \
    gcc -std=gnu11 -O2 -Iinclude -o bin/snap_to_bin tools/snap_to_bin.c -lm

[[ -d "$W/ECL-MST" ]] || git clone -q --depth 1 https://github.com/burtscher/ECL-MST.git "$W/ECL-MST"
src="$W/ECL-MST/source/ECL-MST_10.cu"
# CUDA 13 dropped cudaDeviceProp::clockRate and memoryClockRate: ECL-MST only prints them
sed -e 's/\bULONG_MAX\b/ULLONG_MAX/g' \
    -e 's/deviceProp\.clockRate \* 0\.001/0.0/' -e 's/deviceProp\.memoryClockRate \* 0\.001/0.0/' \
    "$src" >"$W/ecl_once.cu"
sed -e 's/gpuMSTedges = gpuMST<true>(g, threshold);/for (int r = 0; r < '"$RUNS"'; r++) { if (r) delete [] gpuMSTedges; gpuMSTedges = gpuMST<true>(g, threshold); }/' \
    -e 's/gpuMSTedges = gpuMST<false>(g, INT_MAX);/for (int r = 0; r < '"$RUNS"'; r++) { if (r) delete [] gpuMSTedges; gpuMSTedges = gpuMST<false>(g, INT_MAX); }/' \
    -e 's/bool\* gpuMSTedges;/bool* gpuMSTedges = NULL;/' "$W/ecl_once.cu" >"$W/ecl_rep.cu"
sed -e 's/int sorted_weights \[20\];/int sorted_weights [256];/' \
    -e 's/std::min(g.edges, 20);/std::min(g.edges, 256);/' \
    -e 's/sorted_weights\[std::min(19, /sorted_weights[std::min(num_samples - 1, /' "$W/ecl_rep.cu" >"$W/ecl_fix.cu"
for v in once rep fix; do
    cp "$W/ECL-MST/source/ECLgraph.h" "$W/"
    nvcc -O3 -arch="$ARCH" -o "bin/ecl-$v" "$W/ecl_$v.cu"
done
grep -q 'sorted_weights \[256\]' "$W/ecl_fix.cu" || { echo "ecl-fix patch failed"; exit 1; }

# --- graphs --------------------------------------------------------------------------
gen() { [[ -s "$D/$1.egr" ]] || bin/gen_egr "$D/$1.egr" "${@:2}" >/dev/null; }
gen grid2d-2k     grid2d 2000 2000
gen rgg-4m-d8     rgg 4000000 8
gen rgg-1m-d32    rgg 1000000 32
gen rgg-250k-d128 rgg 250000 128
gen er-1m-d32     er 1000000 32
gen er-250k-d128  er 250000 128
GRAPHS=(grid2d-2k rgg-4m-d8 rgg-1m-d32 rgg-250k-d128 er-1m-d32 er-250k-d128)

if [[ -z "${SKIP_REAL:-}" ]]; then
    SNAP=https://snap.stanford.edu/data
    real() { # name url
        local raw="res/mst/raw/$(basename "$2")" bin="res/mst/bin_real/$1.bin"
        [[ -s "$raw" ]] || curl -fsSL -o "$raw" "$2"
        [[ -s "$bin" ]] || zcat "$raw" | bin/snap_to_bin "$bin"
        gen "real-$1" bin "$bin"
        GRAPHS+=("real-$1")
    }
    real pokec        "$SNAP/soc-pokec-relationships.txt.gz"
    real wiki-topcats "$SNAP/wiki-topcats.txt.gz"
    real gplus        "$SNAP/gplus_combined.txt.gz"
    real orkut        "$SNAP/bigdata/communities/com-orkut.ungraph.txt.gz"
fi

# --- table ---------------------------------------------------------------------------
best_ecl() { awk '/^Dev/ { v = $2 * 1000; if (b == "" || v < b) b = v } END { print (b == "" ? -1 : b) }'; }
prd_ms() { local v; v=$(sed -n 's/^RESULT prd_ms=//p'); echo "${v:--1}"; }

printf "%-18s %6s %9s %9s %9s %9s %9s %9s  %s\n" graph m/n ecl-once ecl-rep ecl-fix PRD-CC PRD-MSF fin-only checks
for f in "${GRAPHS[@]}"; do
    # a failed run leaves its column at -1 instead of stopping the table
    e1=$(bin/ecl-once "$D/$f.egr" 2>&1 || true); e2=$(bin/ecl-rep "$D/$f.egr" 2>&1 || true)
    e3=$(bin/ecl-fix "$D/$f.egr" 2>&1 || true)
    p1=$(bin/prd_mst "$D/$f.egr" -c 1.5 -t 0.2 -r "$RUNS" 2>&1 || true)
    p2=$(bin/prd_mst "$D/$f.egr" -m msf -c 1.5 -t 0.2 -r "$RUNS" 2>&1 || true)
    p3=$(bin/prd_mst "$D/$f.egr" -t 2 -r "$RUNS" -nocheck 2>&1 || true)
    mn=$(sed -n 's/.*avg degree \([0-9.]*\).*/\1/p' <<<"$p1" | head -1)
    chk="$(grep -c "all good" <<<"$e1$e2$e3" || true)/3 ecl, $(grep -c "> OK" <<<"$p1$p2" || true)/2 prd"
    printf "%-18s %6.1f %9.1f %9.1f %9.1f %9.1f %9.1f %9.1f  %s\n" "$f" "$(awk -v d="$mn" 'BEGIN { print d / 2 }')" \
        "$(best_ecl <<<"$e1")" "$(best_ecl <<<"$e2")" "$(best_ecl <<<"$e3")" \
        "$(prd_ms <<<"$p1")" "$(prd_ms <<<"$p2")" "$(prd_ms <<<"$p3")" "$chk"
done
