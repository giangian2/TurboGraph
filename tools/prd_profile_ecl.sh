#!/usr/bin/env bash
# Nsight Compute profile of ECL-MST (and PRD-MST for comparison) on graphs of similar size
# and different degree skew: on the RTX 4090 ECL-MST takes 25 ms on wiki-topcats and 6 ms
# on Pokec. Hypothesis: load imbalance in its per-vertex CSR scans on vertices of very
# high degree (wiki-topcats: max degree 238k, 21 vertices above 32k; Pokec: max 15k).
# Run from the project root after tools/prd_build.sh.
#
#   tools/prd_profile_ecl.sh                          wiki-topcats and Pokec
#   tools/prd_profile_ecl.sh real-orkut real-lj       other graphs
#
# Output in results/profile-<gpu>-<date>/: degree statistics, and per graph and program
# an .ncu-rep report, its per-kernel summary and the raw metrics as CSV.
# Metrics, per kernel launch:
#   gpu__time_duration.sum                              kernel time
#   sm__cycles_active.{min,avg,max}                     busy cycles per SM: max >> avg means a few
#                                                       SMs work long while the rest idle (imbalance)
#   smsp__thread_inst_executed_per_inst_executed.ratio  active threads per warp instruction (32 = no
#                                                       divergence)
#   sm__warps_active.avg.pct_of_peak_sustained_active   achieved occupancy
#   dram__throughput.avg.pct_of_peak_sustained_elapsed  memory bandwidth used
#   launch__grid_size                                   blocks launched
set -euo pipefail

D=res/mst/egr
GRAPHS=("$@")
((${#GRAPHS[@]})) || GRAPHS=(real-wiki-topcats real-pokec)
command -v ncu >/dev/null || { echo "ncu not found"; exit 1; }
for b in prd_mst ecl-once gen_egr; do [[ -x bin/$b ]] || { echo "bin/$b missing: run tools/prd_build.sh"; exit 1; }; done

gpu=$(nvidia-smi --query-gpu=name --format=csv,noheader | head -n1 | tr ' ' '_')
OUT="results/profile-$gpu-$(date +%Y%m%d-%H%M)"
mkdir -p "$OUT"
METRICS=gpu__time_duration.sum,sm__cycles_active.min,sm__cycles_active.avg,sm__cycles_active.max,smsp__thread_inst_executed_per_inst_executed.ratio,sm__warps_active.avg.pct_of_peak_sustained_active,dram__throughput.avg.pct_of_peak_sustained_elapsed,launch__grid_size

for g in "${GRAPHS[@]}"; do
    bin/gen_egr "$D/$g.egr" stats | tee -a "$OUT/degrees.txt"
done

prof() { # name kernel-regex command...
    local name=$1 kre=$2; shift 2
    echo "== profiling $name"
    if ! ncu --metrics "$METRICS" -k "regex:$kre" -f -o "$OUT/$name" "$@" >"$OUT/$name.log" 2>&1; then
        if grep -q ERR_NVGPUCTRPERM "$OUT/$name.log"; then
            echo "the GPU performance counters are disabled for this user/container (ERR_NVGPUCTRPERM):"
            echo "on a rented container only the host can enable them; trying nsys for the kernel times"
            if command -v nsys >/dev/null; then
                nsys profile -f true -o "$OUT/$name" --stats=true "$@" >"$OUT/$name.nsys.txt" 2>&1 || true
                grep -A 25 'cuda_gpu_kern_sum' "$OUT/$name.nsys.txt" || tail -n 40 "$OUT/$name.nsys.txt"
            fi
            return
        fi
        tail -n 20 "$OUT/$name.log"; return
    fi
    ncu -i "$OUT/$name.ncu-rep" --print-summary per-kernel >"$OUT/$name.summary.txt" 2>&1 || true
    ncu -i "$OUT/$name.ncu-rep" --page raw --csv --metrics "$METRICS" >"$OUT/$name.raw.csv" 2>&1 || true
    cat "$OUT/$name.summary.txt"
}

for g in "${GRAPHS[@]}"; do
    # ECL-MST, one run, no CPU check: initWL scans the CSR per vertex, kernel1-3 are its Borůvka steps
    prof "ecl-$g" 'initWL|initPM|kernel[123]' env ECL_NOVERIFY=1 bin/ecl-once "$D/$g.egr"
    # PRD-MST, the configuration that wins on real graphs, one run, no check
    prof "prd-msf-$g" '^k_' bin/prd_mst "$D/$g.egr" -m msf -c 1.5 -t 0.2 -r 1 -nocheck
done
echo "results in $OUT (send the *.summary.txt files and degrees.txt)"
