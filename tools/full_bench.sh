#!/usr/bin/env bash
# Runs the experiments of the paper and writes every timed run to CSV, for
# docs/paper/analysis.ipynb on the branch mst-evaluation. Run from the project root:
#
#   tools/full_bench.sh all                    every experiment
#   tools/full_bench.sh robust grid            only these
#   RUNS=7 CORE=2 OUT=results/my-run tools/full_bench.sh big
#
# Experiments (each one writes OUT/<name>.csv and OUT/<name>.log):
#
#   robust       mst_suite, every family: every variant (Kruskal, quick,
#                quick star, filter, K-best, Prim on a CSR given for free)
#   big          mst_big on syn/, real/, hub/: every variant. One process per
#                graph, so the large ones do not share memory pressure.
#   grid         mst_big on the DC-SBM grid (n300k, n1m, t100k): filter and
#                K-best at K 3 and K 8: degree and hub strength, one at a time
#   density      mst_big without hubs, average degree 260 - 1500: filter,
#                K-best at K 3 and K 8, Prim, qKruskal
#   engineering  K-best with one optimization off at a time: radix heap
#                (-DKB_RADIX=0: the 4-ary heap), prefetch
#   hubs         mst_big on the hub family (tools/gen_mst_hubs.sh):
#                filter, K-best, qKruskal, Prim
#   ops          operation counters (-DMST_STATS, one untimed run) on the
#                graphs of the operation-count table: OUT/ops_suite.txt and
#                OUT/ops_hubs.txt instead of a CSV
#
# Environment:
#   RUNS   timed runs per variant (default 7; the notebook takes the median)
#   CORE   core(s) for taskset (default 2)
#   OUT    output directory (default results/<host>-<yyyymmdd-hhmm>)
#
# Inputs: tools/fetch_mst_graphs.sh (and `big`), tools/gen_mst_grid.sh,
# tools/gen_mst_hubs.sh.
# Missing graphs are skipped by the benches, so a partial set still runs.
set -euo pipefail

RUNS=${RUNS:-7}
CORE=${CORE:-2}
OUT=${OUT:-results/$(hostname -s)-$(date +%Y%m%d-%H%M)}
mkdir -p "$OUT" bin

# --- machine description, once per output directory ----------------------
meta() {
    local f=$OUT/meta.txt
    [[ -s $f ]] && return
    {
        echo "date: $(date -Iseconds)"
        echo "commit: $(git rev-parse HEAD)$(git diff --quiet HEAD -- src include bench || echo ' (dirty)')"
        echo "runs: $RUNS"
        echo "core: $CORE"
        echo "kernel: $(uname -srm)"
        echo "compiler: $(gcc --version | head -1)"
        echo "memory: $(awk '/MemTotal/ {print $2, $3}' /proc/meminfo)"
        # EC2 instance type through IMDSv2; silent elsewhere
        local tok
        if tok=$(curl -s -m 1 -X PUT http://169.254.169.254/latest/api/token \
            -H "X-aws-ec2-metadata-token-ttl-seconds: 60" 2>/dev/null) && [[ -n $tok ]]; then
            echo "ec2: $(curl -s -m 1 -H "X-aws-ec2-metadata-token: $tok" \
                http://169.254.169.254/latest/meta-data/instance-type)"
        fi
        echo "governor: $(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor 2>/dev/null || echo n/a)"
        echo
        lscpu
    } >"$f"
}

# --- builds: one binary per (bench, tag), the flags compiled into mst.c ----
make --no-print-directory OPT=-O2 bin/libgraph.a >/dev/null
OBJS=$(ls build/*.o | grep -v -e "/mst.o")

build() { # bench tag flags
    gcc -std=c11 -Wall -Wextra -g -pthread -Iinclude -O2 $3 -DBIGFLAGS="\"$3\"" \
        "bench/$1.c" src/mst.c $OBJS -lm -o "bin/$1_$2"
}

# run <experiment> <bench> <build>... -- <graph filter>...
#
# A build is "tag|variants|flags": the binary bin/<bench>_<tag>, compiled with
# flags, runs the variants listed. The graphs are the outer loop and the
# builds the inner one, so the builds of one graph run back to back: a slow
# phase of the machine hits all of them, not one. One pinned process per
# (graph, build); every run appended to OUT/<experiment>.csv. mst_big filters
# are exact names (a trailing '$', see name_matches).
run() {
    local exp=$1 bench=$2
    shift 2
    local builds=()
    while [[ $1 != -- ]]; do
        builds+=("$1")
        shift
    done
    shift
    local spec tag variants flags exe
    for spec in "${builds[@]}"; do
        IFS='|' read -r tag variants flags <<<"$spec"
        build "$bench" "$tag" "$flags" >/dev/null
    done
    local suffix=""
    [[ $bench == mst_big ]] && suffix='$'
    for graph in "$@"; do
        for spec in "${builds[@]}"; do
            IFS='|' read -r tag variants flags <<<"$spec"
            echo "[$exp/$tag] $graph" >&2
            MST_CSV=$OUT/$exp.csv MST_TAG=$tag taskset -c "$CORE" "bin/${bench}_$tag" \
                "$graph$suffix" "$RUNS" "$variants" >>"$OUT/$exp.log"
        done
    done
}

BIG_GRAPHS=(syn/c1m-d120 syn/c1m-d120-hub syn/c300k-d300 syn/c300k-d300-hub
    real/gplus-ego real/pokec real/orkut hub/wiki-topcats hub/hollywood hub/indochina)
grid_graphs() { # names of the .bin in res/mst/grid starting with $1, as grid/<name>
    local f
    for f in res/mst/grid/"$1"*.bin; do
        [[ -e $f ]] && basename "$f" .bin | sed 's|^|grid/|'
    done
}

exp_robust() {
    # every family but the tiny correctness cases (the notebook drops edge/ too)
    run robust mst_suite "base|kruskal,quick,q-star,filter,kbest,prim|" -- \
        uniform/ sbm/ powerlaw/ geometric/ ties/ jsbm/ real/
}

exp_big() {
    run big mst_big "base|filter,kbest,q-star,quick,kruskal,prim|" -- "${BIG_GRAPHS[@]}"
}

exp_grid() {
    local graphs
    mapfile -t graphs < <(grid_graphs n300k; grid_graphs n1m; grid_graphs t100k)
    run grid mst_big "k3|filter,kbest|" "k8|kbest|-DKB_K=8" -- "${graphs[@]}"
}

exp_density() {
    local graphs
    mapfile -t graphs < <(echo grid/n300k-d260-g0; echo grid/n300k-d340-g0; grid_graphs x)
    run density mst_big "k3|filter,kbest,prim,quick|" "k8|kbest|-DKB_K=8" -- "${graphs[@]}"
}

ENGINEERING_BUILDS=("base|kbest|" "noradix|kbest|-DKB_RADIX=0" "noprefetch|kbest|-DKB_PREFETCH=0")
exp_engineering() {
    local graphs
    mapfile -t graphs < <(grid_graphs s60k)
    run engineering mst_big "${ENGINEERING_BUILDS[@]}" -- "${graphs[@]}" real/gplus-ego
    run engineering mst_suite "${ENGINEERING_BUILDS[@]}" -- jsbm/dense-40k real/facebook real/twitter-ego
}

HUB_GRAPHS=(hubs/d50k-g1 hubs/d50k-g10 hubs/d50k-g10-link hubs/d50k-g1000
    hubs/d50k-g1000-link hubs/d50k-g1-unif)

exp_hubs() {
    run hubs mst_big "base|filter,kbest,quick,prim|" -- "${HUB_GRAPHS[@]}"
}

# The counters go to stderr, one STATS line per (graph, variant).
OPS_SUITE=(uniform/complete uniform/dense uniform/mid sbm/dense jsbm/dense-4k
    jsbm/dense-40k jsbm/40k real/facebook real/gplus-ego real/twitter-ego powerlaw/mid)
exp_ops() {
    build mst_suite stats -DMST_STATS >/dev/null
    build mst_big stats -DMST_STATS >/dev/null
    local g
    for g in "${OPS_SUITE[@]}"; do
        echo "[ops] $g" >&2
        bin/mst_suite_stats "$g" 1 kruskal,quick,filter,kbest 2>&1 >/dev/null |
            grep '^STATS' >>"$OUT/ops_suite.txt"
    done
    for g in "${HUB_GRAPHS[@]}"; do
        echo "[ops] $g" >&2
        bin/mst_big_stats "$g\$" 1 quick,filter,kbest 2>&1 >/dev/null |
            grep '^STATS' >>"$OUT/ops_hubs.txt"
    done
}

ALL=(robust big grid density engineering hubs ops)
[[ $# -eq 0 ]] && {
    sed -n '2,/^set -e/p' "$0" | sed '$d; s/^# \{0,1\}//'
    exit 1
}
[[ $1 == all ]] && set -- "${ALL[@]}"

meta
for exp in "$@"; do
    if ! declare -F "exp_$exp" >/dev/null; then
        echo "unknown experiment: $exp (one of: ${ALL[*]})" >&2
        exit 1
    fi
    "exp_$exp"
done
echo "done: $OUT" >&2
