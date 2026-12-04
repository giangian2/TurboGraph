#!/usr/bin/env bash
# Profiling of the PRD-MST pruning rounds: where the time goes, whether every round pays for
# itself, and whether more rounds, a growing light budget or a dynamic stop would be better.
# Then the kernel-level comparison with ECL-MST under nsys (ncu is blocked on vast.ai).
# Run from the project root after tools/prd_build.sh; at the end it runs
# tools/prd_analyze_rounds.py, which writes report.md.
#
#   tools/prd_profile_rounds.sh                         the default subset below
#   tools/prd_profile_rounds.sh real-orkut rmat-s22     only these
#   RMAX=8 RUNS=5 NSYS=0 tools/prd_profile_rounds.sh
#
# RUNS must match the RUNS of tools/prd_build.sh (ecl-rep computes that many times per process):
# the nsys section divides every kernel total by it.
#
# Background, from the web console:
#   setsid nohup tools/prd_profile_rounds.sh >rounds.log 2>&1 &
#   tar czf rounds.tar.gz results/rounds-*        (then download it)
#
# Output in results/rounds-<gpu>-<date>/:
#   trace.csv   prd_mst -trace: one row per pruning round and per finisher iteration, with the
#               time of every phase (CUDA events), the light edges and the light components.
#               Runs with -t 0 and -R $TRACE_RMAX, so every round is seen, also the useless ones.
#   sweep.csv   timed runs (best of RUNS) with exactly R rounds (-t 0 -R R), R = 0..RMAX, for
#               cc and msf and the light budget growth g = 1, 1.5, 2; plus the paper configuration
#               (-t 0.2) and a sweep of the light budget c. Rounds are deterministic (fixed pivot
#               seeds), so R = k in the sweep is the same pruning as the first k trace rows.
#   nsys/       per-kernel time of ECL-MST (ecl-rep) and PRD-MST (cc and msf), CSV
#   report.md   the analysis
set -euo pipefail

D=res/mst/egr
RUNS=${RUNS:-5}
RMAX=${RMAX:-6}
TRACE_RMAX=${TRACE_RMAX:-12}
NSYS=${NSYS:-1}
DEFAULT=(real-wiki-topcats real-pokec real-orkut real-lj real-hollywood real-gplus
         er-1m-d128 er-4m-d32 rmat-s22 rgg-4m-d32 rgg-16m-d8 grid2d-2k)
if (($#)); then GRAPHS=("$@"); else
    GRAPHS=(); for g in "${DEFAULT[@]}"; do [[ -s "$D/$g.egr" ]] && GRAPHS+=("$g"); done
fi
for g in "${GRAPHS[@]}"; do [[ -s "$D/$g.egr" ]] || { echo "$D/$g.egr missing"; exit 1; }; done
((${#GRAPHS[@]})) || { echo "no graph of the default list in $D (from $(pwd)): ls $D, or pass the names"; exit 1; }
for b in prd_mst ecl-rep gen_egr; do [[ -x bin/$b ]] || { echo "bin/$b missing: run tools/prd_build.sh"; exit 1; }; done
grep -q -- '-trace' cuda/prd_mst.cu || { echo "cuda/prd_mst.cu without -trace: update the checkout"; exit 1; }

gpu=$(nvidia-smi --query-gpu=name --format=csv,noheader | head -n1 | tr ' ' '_')
OUT="results/rounds-$gpu-$(date +%Y%m%d-%H%M)"
mkdir -p "$OUT/nsys"
{
    echo "date: $(date -Is)"
    nvidia-smi --query-gpu=name,memory.total,driver_version,compute_cap,clocks.max.sm,clocks.max.mem --format=csv
    nvcc --version | tail -n 2
    echo "TurboGraph: $(git rev-parse --short HEAD 2>/dev/null || echo '?') $(git diff --quiet cuda/prd_mst.cu 2>/dev/null || echo '(prd_mst.cu modified)')"
    echo "RUNS=$RUNS RMAX=$RMAX TRACE_RMAX=$TRACE_RMAX"
    echo "graphs: ${GRAPHS[*]}"
} >"$OUT/env.txt"
cat "$OUT/env.txt"

TRACE="$OUT/trace.csv"
SWEEP="$OUT/sweep.csv"
echo "graph,n,m,mode,c,g,t,R,ms,prune_ms,fin_ms,rounds,after_prune,fin_iters,check" >"$SWEEP"

# timed run: prd <graph> <mode> <c> <g> <t> <R> [extra...]
prd() {
    local g=$1 mode=$2 c=$3 gr=$4 t=$5 R=$6; shift 6
    local args=(-c "$c" -g "$gr" -t "$t" -r "$RUNS")
    [[ $mode == msf ]] && args+=(-m msf)
    [[ $R != -1 ]] && args+=(-R "$R")
    local o
    o=$(bin/prd_mst "$D/$g.egr" "${args[@]}" "$@" 2>&1 || true)
    local ms pr fi ro ap it ck
    read -r ms pr fi < <(sed -n 's/.*device time \([0-9.]*\) ms.*pruning \([0-9.]*\) ms, finisher \([0-9.]*\) ms.*/\1 \2 \3/p' <<<"$o")
    read -r ro ap it < <(sed -n 's/.*rounds \([0-9]*\), active after pruning \([0-9]*\) .*finisher iterations \([0-9]*\).*/\1 \2 \3/p' <<<"$o")
    if grep -q '> OK' <<<"$o"; then ck=ok; elif grep -q MISMATCH <<<"$o"; then ck=FAIL; else ck=-; fi
    [[ -z ${ms:-} ]] && { ck=FAIL; echo "$o" | tail -n 5 >&2; }
    echo "$g,$NM,$mode,$c,$gr,$t,$R,${ms:--1},${pr:--1},${fi:--1},${ro:--1},${ap:--1},${it:--1},$ck" >>"$SWEEP"
    printf "  %-3s c=%-4s g=%-3s t=%-3s R=%-2s %9s ms (prune %s, fin %s, rounds %s, left %s) %s\n" \
        "$mode" "$c" "$gr" "$t" "$R" "${ms:-?}" "${pr:-?}" "${fi:-?}" "${ro:-?}" "${ap:-?}" "$ck"
}

for g in "${GRAPHS[@]}"; do
    f="$D/$g.egr"
    NM=$(bin/gen_egr "$f" stats | sed -n 's/.*: n \([0-9]*\), m \([0-9]*\),.*/\1,\2/p')
    echo "== $g ($NM)"
    bin/gen_egr "$f" stats >>"$OUT/degrees.txt" 2>&1 || true

    # 1. per-round trace, every round until nothing is removed (or TRACE_RMAX)
    for cfg in "cc 1.5 1" "cc 1.5 1.5" "cc 1.5 2" "msf 1.5 1" "cc 0.75 1" "cc 3 1"; do
        read -r mode c gr <<<"$cfg"
        m=(); [[ $mode == msf ]] && m=(-m msf)
        bin/prd_mst "$f" "${m[@]}" -c "$c" -g "$gr" -t 0 -R "$TRACE_RMAX" -r 1 -nocheck -trace "$TRACE" -tag "$g" >/dev/null
    done
    echo "  trace done"

    # 2. time against the number of rounds (exactly R rounds), the first one checked
    first=1
    for cfg in "cc 1.5 1" "msf 1.5 1" "cc 1.5 1.5" "cc 1.5 2"; do
        read -r mode c gr <<<"$cfg"
        R0=0; [[ $gr != 1 ]] && R0=1  # R=0 (finisher only) does not depend on g
        for ((R = R0; R <= RMAX; R++)); do
            if ((first)); then prd "$g" "$mode" "$c" "$gr" 0 "$R"; first=0
            else prd "$g" "$mode" "$c" "$gr" 0 "$R" -nocheck; fi
        done
    done
    # 3. the paper configurations (-t 0.2, rounds chosen by the threshold) and the light budget c
    for t in 0.2 0.1 0.05; do prd "$g" cc 1.5 1 "$t" -1 -nocheck; prd "$g" msf 1.5 1 "$t" -1 -nocheck; done
    for c in 0.5 0.75 1 2 3 4; do prd "$g" cc "$c" 1 0.2 -1 -nocheck; done

    # 4. kernels under nsys, ECL-MST against PRD-MST (RUNS computations each, per-run average in the report)
    if ((NSYS)) && command -v nsys >/dev/null; then
        nsysrun() {  # name command...
            local name=$1; shift
            nsys profile -f true -t cuda -o "$OUT/nsys/$name" "$@" >"$OUT/nsys/$name.log" 2>&1 || true
            nsys stats -f csv -r cuda_gpu_kern_sum -o "$OUT/nsys/$name" "$OUT/nsys/$name.nsys-rep" >/dev/null 2>&1 ||
                nsys stats -f csv -r gpukernsum -o "$OUT/nsys/$name" "$OUT/nsys/$name.nsys-rep" >/dev/null 2>&1 || true
            rm -f "$OUT/nsys/$name.sqlite"
        }
        nsysrun "ecl-$g" env ECL_NOVERIFY=1 bin/ecl-rep "$f"
        nsysrun "prd-cc-$g" bin/prd_mst "$f" -c 1.5 -t 0.2 -r "$RUNS" -nocheck
        nsysrun "prd-msf-$g" bin/prd_mst "$f" -m msf -c 1.5 -t 0.2 -r "$RUNS" -nocheck
        echo "  nsys done"
    fi
done

if command -v python3 >/dev/null; then
    python3 tools/prd_analyze_rounds.py "$OUT" --runs "$RUNS" >"$OUT/report.md"
    head -n 80 "$OUT/report.md"
else
    echo "python3 missing: run tools/prd_analyze_rounds.py $OUT elsewhere"
fi
echo "results in $OUT:  tar czf rounds.tar.gz $OUT"
