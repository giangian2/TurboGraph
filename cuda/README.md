# cuda/ — Boruvka on the GPU

An optional add-on: the C11 engine does not depend on it and the top-level
`Makefile` does not build it. It holds a CUDA minimum spanning forest and the
benchmark that compares it with the Kruskal variants of `src/mst.c`.

| file | what |
|---|---|
| `boruvka.cu` | the algorithm. Exports `boruvka_gpu()` with a plain C ABI |
| `bench_mst.c` | benchmark, plain C: builds the graph, runs the CPU variants, loads the GPU library at run time and checks that every result has the same forest size and weight |
| `build.sh` / `build.bat` | Linux / Windows build of the library and the benchmark |
| `boruvka_v1.cu` | V1, work in progress: exact MST by hierarchical reduction in shared memory. `boruvka_gpu()` is still a stub that returns `NULL` |
| `test_v1.c` / `build_test.bat` | smoke test of V1 on a random graph, and its Windows build (`binench_test.exe`) |
| `V1.md` | design notes for V1 (in Italian): cycle property, shared memory budget, the two intra-block variants, plan for the paper |

The GPU side takes an array of edges in any order (`GraphEdge`: `int u, v;
double w`, what the `EdgeList` of the CPU variants holds) and returns the indices of the forest edges. It knows
nothing about `Graph` or the CSR: the library is loaded with `dlopen` /
`LoadLibrary`, so the engine and nvcc never have to share a toolchain.

## Build and run

From the project root.

Linux (CUDA toolkit and gcc):

    cuda/build.sh                 # ARCH=sm_86 cuda/build.sh for a specific GPU
    bin/bench_mst 1000000 16 3    # n, average degree, runs
    bin/bench_mst res/BayAreaUs_undirected.dot

Windows (CUDA toolkit, Visual Studio for nvcc's host compiler, and a **64 bit**
gcc on the PATH, e.g. WinLibs; a 32 bit MinGW cannot load a 64 bit DLL):

    cuda\build.bat                # set ARCH=sm_86 for another GPU (default sm_50)
    bin\bench_mst 1000000 16 3

If the library is missing, the benchmark still prints the CPU numbers.

On Windows run `cuda\build.bat` from `cmd` or PowerShell: Git Bash mangles
the path.

## How the algorithm works

Each round works on the edges that still join two different components:

1. every component finds its lightest incident edge with two `atomicMin`
   passes (weight key, then lowest position among ties: a strict total
   order, so the picks form no cycle longer than a mutual pair);
2. each component hooks onto the other end of its edge; in a mutual pair the
   smaller id stays a root;
3. pointer jumping flattens the hook forest;
4. the edges are relabeled to component ids and the internal ones are
   compacted away (scan + scatter).

The number of components at least halves per round. Results and the
comparison with the CPU algorithms are in `docs/MST.md`.

## PRD-MST (Pivot Reverse-Delete)

`prd_mst.cu` is a standalone, top-down alternative (plain C/CUDA, no Thrust or
CUB): each round samples 256 active weights, takes a percentile as pivot `p`,
computes the connected components of the light edges (`w <= p`) by atomic
hooking, and deletes every heavy edge whose ends fall in the same light
component (cycle property). When a round prunes little, a Borůvka hooking
finisher (edges relabeled to components, compact list of live roots) picks the
MST among the survivors. A sequential Kruskal checks the weight.

| file | what |
|---|---|
| `prd_mst.cu` | the algorithm, reads ECLgraph `.egr` (the input of ECL-MST) or generates a 2000x2000 mesh |
| `build_prd.bat` | Windows build of `bin\prd_mst.exe` and `bin\gen_egr.exe` |
| `../tools/gen_egr.c` | `.egr` generator: 2D/3D meshes, random geometric graphs, thinned meshes, DOT conversion |
| `../tools/bench_prd.sh` | PRD against `bin/ecl-mst.exe` on the sparse suite |

    cuda\build_prd.bat
    bin/prd_mst res/mst/egr/grid2d-2k.egr -c 1.5 -t 0.2 -v
    tools/bench_prd.sh

Options: `-q` fixed pivot percentile (default 0.75), `-c` adaptive pivot that
leaves about `c * n` light edges, `-t` minimum fraction a round must remove to
go on pruning (default 0.05; 0 = only stop when nothing is removed).
Later options: `-A` light budget that doubles every round from the light edges
counted in the previous one (`-g G` the same with a fixed schedule `c * G^r * n`);
`-m msf` ablation that solves the light part with its full MSF, as GBBS and
ECL-MST do; `-csr` the CSR of ECL-MST as input, with the edge list built inside
the timed region (the control for the input format). Full list at the top of
`prd_mst.cu`.

The tables below are the first runs on a GTX 750. The current results (RTX 4090,
RTX PRO 4000, 21-38 graphs, the input-format and threshold controls, and the
configuration rule chosen from m/n) are in `docs/prd-mst/risultati.md`. In short:
against ECL-MST as published, PRD-CC with its edge list is 1.58x faster in
geometric mean over 21 graphs (1.69x with the m/n rule); with the same CSR as input
1.19x; with the same CSR and ECL-MST's threshold fixed (256 samples), even on average
(1.17x over 37 graphs in the later run that adds 16 inputs of the ECL-MST paper), ahead on hub graphs and dense
graphs with random weights, behind on dense geometric graphs and road networks.

Device time on a GTX 750 (4 SMs, sm_52), best of 5, all results equal to
Kruskal. ECL-MST is v1.0 (`bin/ecl-mst.exe`, its `Dev` time):

| graph | n | m/n | ECL ms | PRD spec (q .75, t 0) | PRD q .75, t .05 | PRD adaptive (c 1.5, t .2) |
|---|---|---|---|---|---|---|
| road-2k-k65 (thinned mesh) | 4.0M | 1.30 | 44.0 | 433 (0.10x) | 51.6 (0.85x) | **40.3 (1.09x)** |
| bayarea (road) | 321k | 1.24 | 5.5 | 17.6 (0.31x) | 4.3 (1.26x) | **3.6 (1.53x)** |
| grid2d-2k | 4.0M | 2.00 | 93.8 | 726 (0.13x) | 84.1 (1.12x) | **64.0 (1.47x)** |
| rgg-4m-d5 | 4.0M | 2.50 | 115.2 | 309 (0.37x) | 98.9 (1.16x) | **59.7 (1.93x)** |
| grid3d-160 | 4.1M | 2.98 | 182.4 | 621 (0.29x) | 133.1 (1.37x) | **89.6 (2.04x)** |
| rgg-4m-d8 | 4.0M | 4.00 | 157.0 | 354 (0.44x) | 150.9 (1.04x) | **71.1 (2.21x)** |
| rgg-2m-d16 | 2.0M | 7.99 | 95.7 | 415 (0.23x) | 135.5 (0.71x) | **49.8 (1.92x)** |

What the numbers say:

- Pruning stalls at about 1.15-1.3 n active edges, never at n - 1: once the light
  subgraph falls below its percolation threshold it has no giant component and
  almost no heavy edge closes a cycle. Stopping only when a round removes
  nothing (spec) spends 10-20 rounds removing ~0%; the finisher is required.
- A fixed 75th percentile removes at most 25% of the active edges per round, so
  denser graphs need many rounds. What matters is the light edge count relative
  to n (it must percolate), not the fraction of m: the adaptive pivot keeps ~1.5 n
  light edges and needs 1-2 rounds everywhere.
- The finisher is half or more of the time: the stalled survivors (~1.2 n edges)
  still need a full Borůvka.

**Ablation** (`-t 2` skips the pruning: the finisher alone, a plain Borůvka with
relabeled edges and a list of live roots), ms:

| graph | finisher only | PRD adaptive |
|---|---|---|
| grid2d-2k | **44.3** | 64.1 |
| grid3d-160 | **82.3** | 87.8 |
| rgg-4m-d8 | **53.1** | 71.1 |
| rgg-2m-d16 | 51.0 | **49.7** |
| bayarea | **2.6** | 3.5 |

The win over ECL-MST comes from the finisher, not from the pruning: on this
suite the pivot rounds cost more than the work they remove, except at m/n ~ 8.

**Dense graphs** (~16M edges, best of 3, ms; `er` = uniform random, no locality):

| graph | m/n | ECL | PRD adaptive (c 1.5, t .2) | finisher only | vs ECL | pruning |
|---|---|---|---|---|---|---|
| rgg-1m-d32 | 16 | 78.0 | **34.8** | 53.8 | 2.2x | 2 rounds, 16.2% of m left |
| rgg-250k-d128 | 63 | 63.2 | **17.5** | 58.9 | 3.6x | 3 rounds, 3.9% left |
| er-1m-d32 | 16 | 111.7 | **69.2** | 188.1 | 1.6x | 3 rounds, 10.2% left |
| er-250k-d128 | 64 | 210.5 | **23.5** | 115.7 | 9.0x | 3 rounds, 2.8% left |

Here the pruning pays: 2-3 rounds of connected components on the light edges
remove 84-97% of the edges, and PRD beats both ECL-MST and its own finisher.
The regime is the opposite of the sparse one: pruning wins from m/n ~ 16 up.

**Fair ECL-MST check.** ECL-MST rebuilt from the official source
(github.com/burtscher/ECL-MST, `ECL-MST_10.cu`) with `-O3 -arch=sm_52` and 5
runs per process (best kept, like PRD) gives the same times as `bin/ecl-mst.exe`
(sm_50, one cold run) within 1%. On Windows the source needs `ULONG_MAX` ->
`ULLONG_MAX` (`unsigned long` is 32 bit there: no minimum is ever recorded and
the loop never ends) and `sys/time.h` replaced by `std::chrono`.

**Ablation: connected components vs MSF of the light part** (`-m msf` solves the
light edges with their full MSF, as GBBS and ECL-MST do; same pivot, rounds and
finisher), ms, best of 5, all checked against Kruskal:

| graph | m/n | ECL-MST | PRD-MSF | PRD-CC | MSF / CC |
|---|---|---|---|---|---|
| bayarea | 1.2 | 5.5 | 3.7 | 3.5 | 1.05 |
| grid2d-2k | 2 | 93.5 | **52.7** | 63.8 | 0.83 |
| rgg-4m-d8 | 4 | 156.8 | **60.4** | 71.1 | 0.85 |
| rgg-1m-d32 | 16 | 76.9 | 38.1 | **34.7** | 1.10 |
| rgg-250k-d128 | 63 | 62.1 | 26.4 | **17.7** | 1.49 |
| er-1m-d32 | 16 | 111.1 | 82.7 | **67.6** | 1.22 |
| er-250k-d128 | 64 | 209.2 | 36.6 | **22.9** | 1.59 |

Components only pay from m/n ~ 16 and the gain grows with density (up to
1.6x); on sparse graphs resolving the light edges at once is better. Most of
the gap to ECL-MST is not the components: PRD-MSF, the same scheme as ECL-MST,
already beats it 1.5-5.7x on this GPU.

**ECL-MST with a better threshold** (`ecl-fix`: the same code with 256 samples
instead of 20 for its filter threshold). Profiling shows that ECL-MST's 20-sample
estimate, with the index truncated to an int, lands anywhere from ~0.5 n to ~12 n
light edges: on er-250k-d128 it falls just below the percolation threshold and
the filter keeps 15.9M of 16M edges. ms, best of 5:

| graph | ECL-MST | ecl-fix | PRD-MSF | PRD-CC |
|---|---|---|---|---|
| grid2d-2k | 93.5 | 94.0 (no filter: avg degree < 4) | 52.7 | 63.8 |
| rgg-4m-d8 | 156.8 | 135.9 | 60.4 | 71.1 |
| rgg-1m-d32 | 76.9 | 70.4 | 38.1 | 34.7 |
| rgg-250k-d128 | 62.1 | 37.0 | 26.4 | 17.7 |
| er-1m-d32 | 111.1 | 109.4 | 82.7 | 67.6 |
| er-250k-d128 | 209.2 | 51.4 | 36.6 | 22.9 |

**Real graphs and community graphs** (`gen_egr bin` converts the MST-suite .bin,
Jaccard weights, see bench/jaccard.h; gplus is a truncated download: 64k
vertices, 8.3M edges; sbm-* are the DC-SBM graphs of tools/gen_mst_grid.sh), ms,
best of 5, all checked:

| graph | m/n | ECL-MST | ecl-fix | PRD-CC | PRD-CC -g 2 | PRD-MSF | finisher only |
|---|---|---|---|---|---|---|---|
| pokec | 13.7 | 177.0 | 176.1 | 177.0 | 165.6 | **118.4** | 194.8 |
| wiki-topcats | 14.2 | 177.5 | 175.9 | 131.0 | 118.8 | **96.9** | 181.5 |
| gplus (partial) | 128 | 46.2 | 48.2 | 24.7 | 24.8 | **21.5** | 26.3 |
| sbm-sparse-c2m-d30-hub21 | 7.7 | 185.8 | 183.7 | 144.9 | 127.7 | **99.0** | 116.2 |
| sbm-c300k-d300-hub | 94.5 | 191.1 | 198.4 | 95.5 | - | 95.7 | **63.0** |
| sbm-dense-c100k-d800 | 301 | 92.5 | 108.0 | 59.4 | - | **57.1** | 77.2 |

On real weights the components-only variant loses to PRD-MSF: the light edges
stay active, so a constant budget of c n picks the same light edges again each
round (Pokec stalls at 5.7 n active edges), and with weights correlated to the
structure the light edges sit in dense clusters, far from percolating. A growing
budget (`-g 2`: c 2^r n at round r) helps but does not close the gap.
