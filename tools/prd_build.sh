#!/usr/bin/env bash
# Builds PRD-MST, the graph tools and ECL-MST (from the official source) on a Linux GPU
# machine. Run from the project root; used by ec2_prd_bench.sh, prd_bench_reps.sh and
# prd_profile_ecl.sh.
#
#   tools/prd_build.sh            ARCH from nvidia-smi, ECL-MST repeated 5 times
#   ARCH=sm_89 RUNS=5 tools/prd_build.sh
#
# ECL-MST variants (bin/ecl-once, bin/ecl-rep, bin/ecl-fix), all -O3 -arch=$ARCH like PRD:
#   once  the official main, one run per process
#   rep   RUNS runs in the process, best kept (like prd_mst -r)
#   fix   rep with 256 samples for the filter threshold instead of 20
# Changes outside the algorithm, in all three: ULONG_MAX -> ULLONG_MAX (32 bit on Windows,
# no change on Linux), the clock fields CUDA 13 dropped from cudaDeviceProp are printed as 0,
# and ECL_NOVERIFY=1 in the environment skips the CPU MST check (minutes on 100M edges).
set -euo pipefail

RUNS=${RUNS:-5}
W=build/ec2
mkdir -p "$W" bin

if [[ -z "${ARCH:-}" ]]; then
    cap=$(nvidia-smi --query-gpu=compute_cap --format=csv,noheader | head -n1 | tr -d '.')
    ARCH="sm_${cap}"
fi
echo "build for $ARCH"

nvcc -O3 -arch="$ARCH" -o bin/prd_mst cuda/prd_mst.cu
gcc -std=gnu11 -O2 -o bin/gen_egr tools/gen_egr.c -lm
make --no-print-directory bin/snap_to_bin >/dev/null 2>&1 || \
    gcc -std=gnu11 -O2 -Iinclude -o bin/snap_to_bin tools/snap_to_bin.c -lm

[[ -d "$W/ECL-MST" ]] || git clone -q --depth 1 https://github.com/burtscher/ECL-MST.git "$W/ECL-MST"
echo "ECL-MST at $(git -C "$W/ECL-MST" log -1 --format='%h %ad' --date=short)"
src="$W/ECL-MST/source/ECL-MST_10.cu"
sed -e 's/\bULONG_MAX\b/ULLONG_MAX/g' \
    -e 's/deviceProp\.clockRate \* 0\.001/0.0/' -e 's/deviceProp\.memoryClockRate \* 0\.001/0.0/' \
    -e 's/^#include <climits>/#include <climits>\n#include <cstdlib>/' \
    -e 's/bool\* cpuMSTedges = cpuMST(g);/bool* cpuMSTedges = getenv("ECL_NOVERIFY") ? NULL : cpuMST(g);/' \
    -e 's/^\( *\)verify(g, cpuMSTedges, gpuMSTedges);/\1if (cpuMSTedges) verify(g, cpuMSTedges, gpuMSTedges);/' \
    "$src" >"$W/ecl_once.cu"
sed -e 's/gpuMSTedges = gpuMST<true>(g, threshold);/for (int r = 0; r < '"$RUNS"'; r++) { if (r) delete [] gpuMSTedges; gpuMSTedges = gpuMST<true>(g, threshold); }/' \
    -e 's/gpuMSTedges = gpuMST<false>(g, INT_MAX);/for (int r = 0; r < '"$RUNS"'; r++) { if (r) delete [] gpuMSTedges; gpuMSTedges = gpuMST<false>(g, INT_MAX); }/' \
    -e 's/bool\* gpuMSTedges;/bool* gpuMSTedges = NULL;/' "$W/ecl_once.cu" >"$W/ecl_rep.cu"
sed -e 's/int sorted_weights \[20\];/int sorted_weights [256];/' \
    -e 's/std::min(g.edges, 20);/std::min(g.edges, 256);/' \
    -e 's/sorted_weights\[std::min(19, /sorted_weights[std::min(num_samples - 1, /' "$W/ecl_rep.cu" >"$W/ecl_fix.cu"

# every patch must have applied, or the variants are not what their names say
check() { grep -q "$2" "$W/$1" || { echo "patch missing in $1: $2"; exit 1; }; }
check ecl_once.cu 'ECL_NOVERIFY'
check ecl_once.cu 'if (cpuMSTedges) verify'
check ecl_rep.cu 'for (int r = 0; r < '"$RUNS"
check ecl_fix.cu 'sorted_weights \[256\]'
check ecl_fix.cu 'std::min(num_samples - 1, '

cp "$W/ECL-MST/source/ECLgraph.h" "$W/"
for v in once rep fix; do nvcc -O3 -arch="$ARCH" -o "bin/ecl-$v" "$W/ecl_$v.cu"; done
echo "built bin/prd_mst, bin/gen_egr, bin/snap_to_bin, bin/ecl-{once,rep,fix}"
