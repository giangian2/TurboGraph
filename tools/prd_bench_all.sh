#!/usr/bin/env bash
# The full PRD-MST against ECL-MST benchmark: every graph prepared by prd_graphs_base.sh,
# prd_graphs_more.sh and prd_graphs_ecl.sh, every configuration of the CONFIGS list below, REPS interleaved repetitions.
# Run from the project root after tools/prd_build.sh (and the two graph scripts).
#
#   tools/prd_bench_all.sh                        every graph of the list present in res/mst/egr
#   tools/prd_bench_all.sh real-orkut rmat-s22    only these
#   tools/prd_bench_all.sh $(ONLY=ecl tools/prd_graphs_ecl.sh | sed '1,/^--- graphs ready/d')
#                                                 only the ECL-MST paper set
#   REPS=5 tools/prd_bench_all.sh
#
# Background, from the web console (one line):
#   setsid nohup tools/prd_bench_all.sh >bench.log 2>&1 </dev/null &
#
# Each repetition starts a fresh process per configuration; inside it every program computes
# RUNS=5 times and reports its best (ecl-rep/ecl-fix are built that way by prd_build.sh,
# prd_mst takes -r). Configurations are interleaved within a repetition, so clock or thermal
# drift spreads over all of them. Repetition 1 checks every result (ECL-MST against its CPU MST,
# PRD-MST against Kruskal); the later ones skip the checks.
# Input formats: ECL-MST receives a CSR and builds its edge worklists from it inside its timed
# region; PRD-MST receives the edge list. The *-csr configurations give PRD-MST the same CSR and
# build the edge list inside the timed region (prd_mst -csr): the control for the input format.
#
# Output: results/bench-<gpu>-<date>/ with
#   env.txt      GPU, driver, nvcc, CPU, git revisions, configurations
#   raw.csv      gpu,graph,n,m,config,rep,ms,check,rounds,after_prune
#   trace-A.csv  one prd_mst -A -trace run per graph: the rounds the adaptive budget chose
#   summary.md   tools/prd_bench_summary.py: mean and spread, speedups over ecl-rep, wins
#   plots/       tools/prd_plots.py: PNG charts (speedup, summary, input-format control)
set -euo pipefail

REPS=${REPS:-3}
RUNS=${RUNS:-5}
D=res/mst/egr

# name | program | arguments (the graph file goes first). Edit here to add or drop a variant.
CONFIGS=(
    "ecl-rep|ecl|bin/ecl-rep"
    "ecl-fix|ecl|bin/ecl-fix"
    "prd-cc|prd|-c 1.5 -t 0.2"
    "prd-cc-A|prd|-A"
    "prd-cc-g2|prd|-c 1.5 -g 2 -t 0.15"
    "prd-msf|prd|-m msf -c 1.5 -t 0.2"
    "fin-only|prd|-t 2"
    "prd-cc-csr|prd|-c 1.5 -t 0.2 -csr"
    "prd-cc-A-csr|prd|-A -csr"
    "prd-msf-csr|prd|-m msf -c 1.5 -t 0.2 -csr"
)
DEFAULT=(grid2d-2k rgg-4m-d8 rgg-1m-d32 rgg-250k-d128 er-1m-d32 er-250k-d128
         real-pokec real-wiki-topcats real-gplus real-orkut
         grid2d-8k rgg-16m-d8 rgg-4m-d32 rgg-1m-d128 er-4m-d32 er-1m-d128 rmat-s22 rmat-s23
         real-lj real-hollywood real-usa-road-rw
         real-europe-osm-rw real-indochina-rw real-uk-2002-rw
         ecl-2d-2e20 ecl-amazon0601 ecl-as-skitter ecl-citationCiteseer ecl-cit-Patents
         ecl-coPapersDBLP ecl-delaunay_n24 ecl-europe_osm ecl-in-2004 ecl-internet
         ecl-kron_g500-logn21 ecl-r4-2e23 ecl-rmat16 ecl-rmat22 ecl-soc-LiveJournal1
         ecl-USA-road-d.NY ecl-USA-road-d.USA
         hub-mawi-rw hub-wiki-talk-rw hub-eu-2005-rw hub-wb-edu-rw hub-coPapersCiteseer-rw)
if (($#)); then GRAPHS=("$@"); else
    GRAPHS=(); for g in "${DEFAULT[@]}"; do [[ -s "$D/$g.egr" ]] && GRAPHS+=("$g"); done
fi
for g in "${GRAPHS[@]}"; do [[ -s "$D/$g.egr" ]] || { echo "$D/$g.egr missing"; exit 1; }; done
((${#GRAPHS[@]})) || { echo "no graph in $D (from $(pwd)): run tools/prd_graphs_base.sh, tools/prd_graphs_more.sh, tools/prd_graphs_ecl.sh"; exit 1; }
for b in prd_mst ecl-rep ecl-fix gen_egr; do [[ -x bin/$b ]] || { echo "bin/$b missing: run tools/prd_build.sh"; exit 1; }; done
grep -q -- '"-csr"' cuda/prd_mst.cu || { echo "cuda/prd_mst.cu without -csr: git pull"; exit 1; }
[[ bin/prd_mst -nt cuda/prd_mst.cu ]] || { echo "bin/prd_mst older than cuda/prd_mst.cu: run tools/prd_build.sh"; exit 1; }

gpu=$(nvidia-smi --query-gpu=name --format=csv,noheader | head -n1 | tr ' ' '_')
OUT="results/bench-$gpu-$(date +%Y%m%d-%H%M)"
mkdir -p "$OUT"
{
    echo "date: $(date -Is)"
    nvidia-smi --query-gpu=name,memory.total,driver_version,compute_cap,clocks.max.sm,clocks.max.mem --format=csv
    nvcc --version | tail -n 2
    lscpu | grep -E 'Model name|^CPU\(s\)' || true
    free -g 2>/dev/null | head -n 2 || true
    echo "TurboGraph: $(git rev-parse --short HEAD 2>/dev/null || echo '?') $(git diff --quiet cuda/prd_mst.cu 2>/dev/null || echo '(prd_mst.cu modified)')"
    echo "ECL-MST: $(git -C build/ec2/ECL-MST log -1 --format='%h %ad' --date=short 2>/dev/null || echo '?')"
    echo "REPS=$REPS RUNS=$RUNS"
    echo "graphs: ${GRAPHS[*]}"
    echo "configurations:"; printf '  %s\n' "${CONFIGS[@]}"
} >"$OUT/env.txt"
cat "$OUT/env.txt"

CSV="$OUT/raw.csv"
echo "gpu,graph,n,m,config,rep,ms,check,rounds,after_prune" >"$CSV"
best_ecl() { awk '/^Dev/ { v = $2 * 1000; if (b == "" || v < b) b = v } END { print (b == "" ? -1 : b) }'; }

t_start=$(date +%s)
for gi in "${!GRAPHS[@]}"; do
    g=${GRAPHS[$gi]}
    f="$D/$g.egr"
    nm=$(bin/gen_egr "$f" stats | sed -n 's/.*: n \([0-9]*\), m \([0-9]*\),.*/\1,\2/p')
    echo "== [$((gi + 1))/${#GRAPHS[@]}] $g ($nm)  elapsed $(( ($(date +%s) - t_start) / 60 )) min"
    bin/prd_mst "$f" -A -r 1 -nocheck -trace "$OUT/trace-A.csv" -tag "$g" >/dev/null 2>&1 || echo "  (trace -A failed)"
    for ((r = 1; r <= REPS; r++)); do
        for entry in "${CONFIGS[@]}"; do
            IFS='|' read -r name prog args <<<"$entry"
            ro=-; ap=-
            if [[ $prog == ecl ]]; then
                if ((r == 1)); then o=$($args "$f" 2>&1 || true); else o=$(ECL_NOVERIFY=1 $args "$f" 2>&1 || true); fi
                ms=$(best_ecl <<<"$o")
                if grep -q 'all good' <<<"$o"; then c=ok; elif ((r == 1)); then c=FAIL; else c=-; fi
            else
                chk=-nocheck; ((r == 1)) && [[ $name != fin-only* ]] && chk=
                # shellcheck disable=SC2086
                o=$(bin/prd_mst "$f" $args -r "$RUNS" $chk 2>&1 || true)
                ms=$(sed -n 's/^RESULT prd_ms=//p' <<<"$o"); ms=${ms:--1}
                ro=$(sed -n 's/.*rounds \([0-9]*\), active after pruning \([0-9]*\) .*/\1/p' <<<"$o"); ro=${ro:--}
                ap=$(sed -n 's/.*rounds \([0-9]*\), active after pruning \([0-9]*\) .*/\2/p' <<<"$o"); ap=${ap:--}
                if grep -q '> OK' <<<"$o"; then c=ok; elif grep -q MISMATCH <<<"$o"; then c=FAIL; else c=-; fi
            fi
            if [[ $ms == -1 ]]; then c=FAIL; echo "$o" | tail -n 3 | sed 's/^/    /'; fi
            echo "$gpu,$g,$nm,$name,$r,$ms,$c,$ro,$ap" >>"$CSV"
            printf "  rep %d %-13s %9s ms  %-4s rounds %s\n" "$r" "$name" "$ms" "$c" "$ro"
        done
    done
done
echo "total $(( ($(date +%s) - t_start) / 60 )) min"

if command -v python3 >/dev/null; then
    python3 tools/prd_bench_summary.py "$OUT" >"$OUT/summary.md" && cat "$OUT/summary.md"
    python3 -c 'import matplotlib' 2>/dev/null || python3 -m pip install -q matplotlib >/dev/null 2>&1 || true
    python3 tools/prd_plots.py --bench "$OUT" --out "$OUT/plots" || echo "(charts not made: tools/prd_plots.py needs matplotlib)"
else
    echo "python3 missing: run tools/prd_bench_summary.py $OUT elsewhere"
fi
grep -q ',FAIL' "$CSV" && echo "WARNING: some results FAILED, see raw.csv"
echo "results in $OUT:  tar czf bench.tar.gz $OUT bench.log"
