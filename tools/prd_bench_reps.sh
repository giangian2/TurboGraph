#!/usr/bin/env bash
# Repeated measurements of PRD-MST against ECL-MST, for mean and spread.
# Run from the project root after tools/prd_build.sh and the graph scripts.
#
#   tools/prd_bench_reps.sh                      every graph of the default list present in res/mst/egr
#   tools/prd_bench_reps.sh real-orkut rmat-s23  only these
#   REPS=10 tools/prd_bench_reps.sh
#
# Each repetition starts a fresh process per configuration; inside it every program
# computes RUNS=5 times and reports its best (ecl-rep and ecl-fix are built that way by
# prd_build.sh, prd_mst takes -r 5). The configurations are interleaved within a
# repetition, so clock or thermal drift spreads over all of them.
# Repetition 1 checks every result (ECL-MST against its CPU MST, PRD-MST against Kruskal);
# the later ones skip the checks, which take minutes on 100M edges.
#
# Output: results/reps-<gpu>-<date>/ with
#   env.txt       GPU, driver, nvcc, CPU, git revisions
#   raw.csv       gpu,graph,n,m,config,rep,ms,check   one line per measurement
#   summary.txt   mean, standard deviation, min and max per graph and configuration,
#                 and the speedup of the best PRD configuration (by mean) over ecl-rep
set -euo pipefail

REPS=${REPS:-5}
RUNS=${RUNS:-5}
D=res/mst/egr
DEFAULT=(grid2d-2k rgg-4m-d8 rgg-1m-d32 rgg-250k-d128 er-1m-d32 er-250k-d128
         real-pokec real-wiki-topcats real-gplus real-orkut
         grid2d-8k rgg-16m-d8 rgg-4m-d32 rgg-1m-d128 er-4m-d32 er-1m-d128 rmat-s22 rmat-s23
         real-lj real-hollywood real-usa-road-rw real-indochina
         real-europe-osm-rw real-indochina-rw real-uk-2002-rw)
if (($#)); then GRAPHS=("$@"); else
    GRAPHS=(); for g in "${DEFAULT[@]}"; do [[ -s "$D/$g.egr" ]] && GRAPHS+=("$g"); done
fi
for b in prd_mst ecl-rep ecl-fix; do [[ -x bin/$b ]] || { echo "bin/$b missing: run tools/prd_build.sh"; exit 1; }; done

gpu=$(nvidia-smi --query-gpu=name --format=csv,noheader | head -n1 | tr ' ' '_')
OUT="results/reps-$gpu-$(date +%Y%m%d-%H%M)"
mkdir -p "$OUT"
{
    echo "date: $(date -Is)"
    nvidia-smi --query-gpu=name,memory.total,driver_version,compute_cap,clocks.max.sm,clocks.max.mem --format=csv
    nvcc --version | tail -n 2
    lscpu | grep -E 'Model name|^CPU\(s\)' || true
    free -g 2>/dev/null | head -n 2 || true
    echo "TurboGraph: $(git rev-parse --short HEAD 2>/dev/null || echo '?')"
    echo "ECL-MST: $(git -C build/ec2/ECL-MST log -1 --format='%h %ad' --date=short 2>/dev/null || echo '?')"
    echo "REPS=$REPS RUNS=$RUNS"
    echo "graphs: ${GRAPHS[*]}"
} >"$OUT/env.txt"
cat "$OUT/env.txt"

CSV="$OUT/raw.csv"
echo "gpu,graph,n,m,config,rep,ms,check" >"$CSV"
best_ecl() { awk '/^Dev/ { v = $2 * 1000; if (b == "" || v < b) b = v } END { print (b == "" ? -1 : b) }'; }
prd_ms() { local v; v=$(sed -n 's/^RESULT prd_ms=//p'); echo "${v:--1}"; }

for g in "${GRAPHS[@]}"; do
    f="$D/$g.egr"
    nm=$(bin/gen_egr "$f" stats | sed -n 's/.*: n \([0-9]*\), m \([0-9]*\),.*/\1,\2/p')
    echo "== $g ($nm)"
    for ((r = 1; r <= REPS; r++)); do
        if ((r == 1)); then nv=""; chk=""; else nv=1; chk="-nocheck"; fi
        for cfg in ecl-rep ecl-fix prd-cc prd-msf fin-only; do
            case $cfg in
                ecl-rep) o=$(env ${nv:+ECL_NOVERIFY=1} bin/ecl-rep "$f" 2>&1 || true); ms=$(best_ecl <<<"$o")
                         c=$(grep -q 'all good' <<<"$o" && echo ok || { [[ -n $nv ]] && echo - || echo FAIL; }) ;;
                ecl-fix) o=$(env ${nv:+ECL_NOVERIFY=1} bin/ecl-fix "$f" 2>&1 || true); ms=$(best_ecl <<<"$o")
                         c=$(grep -q 'all good' <<<"$o" && echo ok || { [[ -n $nv ]] && echo - || echo FAIL; }) ;;
                prd-cc)  o=$(bin/prd_mst "$f" -c 1.5 -t 0.2 -r "$RUNS" $chk 2>&1 || true); ms=$(prd_ms <<<"$o")
                         c=$(grep -q '> OK' <<<"$o" && echo ok || { [[ -n $chk ]] && echo - || echo FAIL; }) ;;
                prd-msf) o=$(bin/prd_mst "$f" -m msf -c 1.5 -t 0.2 -r "$RUNS" $chk 2>&1 || true); ms=$(prd_ms <<<"$o")
                         c=$(grep -q '> OK' <<<"$o" && echo ok || { [[ -n $chk ]] && echo - || echo FAIL; }) ;;
                fin-only) o=$(bin/prd_mst "$f" -t 2 -r "$RUNS" -nocheck 2>&1 || true); ms=$(prd_ms <<<"$o"); c=- ;;
            esac
            [[ $ms == -1 ]] && c=FAIL
            echo "$gpu,$g,$nm,$cfg,$r,$ms,$c" >>"$CSV"
            printf "  rep %d %-8s %9s ms  %s\n" "$r" "$cfg" "$ms" "$c"
        done
    done
done

# --- summary -------------------------------------------------------------------------
awk -F, 'NR > 1 && $8 != "FAIL" {
    k = $2 SUBSEP $5; s[k] += $7; q[k] += $7 * $7; c[k]++
    if (!(k in mn) || $7 < mn[k]) mn[k] = $7
    if (!(k in mx) || $7 > mx[k]) mx[k] = $7
    if (!($2 in seen)) { seen[$2] = 1; order[++ng] = $2; mm[$2] = $4 / $3 }
}
NR > 1 && $8 == "FAIL" { fail[$2 SUBSEP $5]++ }
END {
    split("ecl-rep ecl-fix prd-cc prd-msf fin-only", cf, " ")
    printf "%-20s %6s", "graph", "m/n"
    for (i = 1; i <= 5; i++) printf " %20s", cf[i] " mean+-sd"
    printf " %10s %8s %8s\n", "best PRD", "vs ecl", "vs fix"
    for (j = 1; j <= ng; j++) {
        g = order[j]; printf "%-20s %6.1f", g, mm[g]
        best = ""; bm = 1e30
        for (i = 1; i <= 5; i++) {
            k = g SUBSEP cf[i]
            if (c[k]) {
                m = s[k] / c[k]; v = q[k] / c[k] - m * m; sd = v > 0 ? sqrt(v) : 0
                mean[cf[i]] = m
                printf " %11.2f +- %5.2f", m, sd
                if (i >= 3 && m < bm) { bm = m; best = cf[i] }
            } else { mean[cf[i]] = 0; printf " %20s", "FAIL" }
        }
        printf " %10s %7.2fx %7.2fx\n", best, (bm < 1e30 && mean["ecl-rep"]) ? mean["ecl-rep"] / bm : 0,
               (bm < 1e30 && mean["ecl-fix"]) ? mean["ecl-fix"] / bm : 0
        delete mean
    }
    for (k in fail) { split(k, p, SUBSEP); printf "FAILED: %s %s (%d)\n", p[1], p[2], fail[k] }
    printf "\nper configuration: min and max over the repetitions\n"
    for (j = 1; j <= ng; j++) { g = order[j]; printf "%-20s", g
        for (i = 1; i <= 5; i++) { k = g SUBSEP cf[i]; if (c[k]) printf "  %s %.2f-%.2f", cf[i], mn[k], mx[k] }
        printf "\n" }
}' "$CSV" | tee "$OUT/summary.txt"
echo "results in $OUT"
