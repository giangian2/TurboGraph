#!/usr/bin/env bash
# PRD-MST (cuda/prd_mst.cu) against ECL-MST on sparse graphs in .egr format.
# Run from the project root after cuda/build_prd.bat:
#
#   tools/bench_prd.sh          generates the graphs (once) and runs the table
#   RUNS=3 tools/bench_prd.sh
#
# Graphs go to res/mst/egr (ignored by git). ECL-MST is bin/ecl-mst.exe (ECL_MST
# overrides it): its "Dev" line is the device time, the best of RUNS launches is kept.
# PRD runs in three configurations, best of RUNS each, MST weight checked against Kruskal:
#
#   spec    pivot at the 75th percentile, finisher only when a round removes nothing
#   q.75    pivot at the 75th percentile, finisher when a round removes < 5%
#   adapt   percentile chosen to leave ~1.5 n light edges, finisher when a round removes < 20%
set -euo pipefail

D=res/mst/egr
RUNS=${RUNS:-5}
ECL=${ECL_MST:-bin/ecl-mst.exe}
PRD=${PRD:-bin/prd_mst.exe}
mkdir -p "$D"

gen() { [[ -s "$D/$1.egr" ]] || bin/gen_egr.exe "$D/$1.egr" "${@:2}" >/dev/null; }
gen road-2k-k65 road 2000 2000 0.65
gen bayarea     dot res/BayAreaUs_undirected.dot
gen grid2d-2k   grid2d 2000 2000
gen rgg-4m-d5   rgg 4000000 5
gen grid3d-160  grid3d 160 160 160
gen rgg-4m-d8   rgg 4000000 8
gen rgg-2m-d16  rgg 2000000 16

CONFIGS=("spec|-q 0.75 -t 0" "q.75|-q 0.75 -t 0.05" "adapt|-c 1.5 -t 0.2")

printf "%-12s %8s %9s %5s %8s" graph n m "m/n" "ECL ms"
for c in "${CONFIGS[@]}"; do printf " %15s" "${c%%|*} ms (x)"; done
printf "  check\n"
for f in road-2k-k65 bayarea grid2d-2k rgg-4m-d5 grid3d-160 rgg-4m-d8 rgg-2m-d16; do
    ecl=1e9
    for ((r = 0; r < RUNS; r++)); do
        t=$("$ECL" "$D/$f.egr" | awk '/^Dev/ { print $2 * 1000 }')
        ecl=$(awk -v a="$ecl" -v b="$t" 'BEGIN { print (b < a) ? b : a }')
    done
    row="" chk=""
    for c in "${CONFIGS[@]}"; do
        out=$("$PRD" "$D/$f.egr" -r "$RUNS" ${c#*|} || true)
        n=$(sed -n 's/.*: n \([0-9]*\),.*/\1/p' <<<"$out" | head -1)
        m=$(sed -n 's/.*, m \([0-9]*\) undirected.*/\1/p' <<<"$out" | head -1)
        prd=$(sed -n 's/^RESULT prd_ms=//p' <<<"$out")
        chk+=$(grep -o -E 'OK|MISMATCH' <<<"$out" || echo -)" "
        row+=$(printf " %8.1f (%4.2f)" "$prd" "$(awk -v a="$ecl" -v b="$prd" 'BEGIN { print a / b }')")
    done
    printf "%-12s %8d %9d %5.2f %8.1f%s  %s\n" "$f" "$n" "$m" "$(awk -v a="$m" -v b="$n" 'BEGIN { print a / b }')" \
        "$ecl" "$row" "$chk"
done
