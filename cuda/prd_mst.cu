/*
 * PRD-MST: Pivot Reverse-Delete Minimum Spanning Tree on the GPU.
 *
 * Top-down: start from the whole graph and delete, in bulk, the edges that
 * close a cycle. Every round, on the edges still active:
 *
 *   1. pivot p = high percentile (default 75th) of a random sample of 256 active weights;
 *   2. light = active edges with w <= p, heavy = active edges with w > p (a logical split,
 *      nothing is rebuilt: the kernels just test w against p);
 *   3. connected components of the light subgraph, by atomic hooking + path halving; each warp
 *      queues its light edges in shared memory and unites them 32 at a time;
 *   4. every heavy edge (u, v) with comp[u] == comp[v] closes a cycle made only of
 *      edges of weight <= p < w(u, v): by the cycle property it is in no MST, and
 *      all of them are removed in one parallel pass (state[e] = REMOVED);
 *   5. when a round removes nothing (or less than a fraction -t of the active edges:
 *      the survivors are already close to a tree, or all weights are equal) a hooking
 *      finisher (Borůvka on the active edges only) picks the MST among the survivors.
 *
 * The edges live in one linear COO array (u, v, w, id) plus a state byte per edge.
 * The active ones are compacted between rounds (warp-aggregated append, no scan
 * library): no CSR, no supernode contraction, no reallocation.
 *
 * Plain C/CUDA, no Thrust or CUB. Input: an ECLgraph .egr file (the format of
 * ECL-MST) or, with no file, a generated 2D mesh. A sequential Kruskal checks
 * the result.
 *
 *   prd_mst [graph.egr] [-q quantile] [-c light_per_vertex] [-t min_prune_fraction] [-r runs] [-nocheck] [-v]
 *           [-plainhook] [-R max_rounds] [-trace file.csv] [-tag name] [-A] [-csr]
 *
 *   -q  pivot percentile, default 0.75
 *   -c  adaptive pivot instead: the percentile that leaves about c * n light edges
 *       (the light subgraph must stay above its percolation threshold to prune much)
 *   -m msf  ablation: solve the light part with its full MSF (as GBBS and ECL-MST do) instead of
 *           only its connected components; same pivot, rounds and finisher
 *   -g  with -c: the light budget of round r is c * g^r * n (the light edges stay active,
 *       so a constant budget picks the same light edges again), default 1
 *   -t  stop pruning when a round removes less than this fraction of the active edges,
 *       default 0.05 (0 = only when a round removes nothing,
 *       above 1 = no pruning at all: the finisher alone, for the ablation)
 *   -plainhook  unite each light edge in the lane that read it, without the warp queue (ablation)
 *   -R  at most this many pruning rounds (0 = finisher only), default unlimited
 *   -trace file.csv  profiling: one extra run (not counted in the best time) that times every
 *       phase of every round and finisher iteration with CUDA events, counts the light edges and
 *       the light components of every round, and appends one CSV row per round / iteration
 *       (header written if the file is empty); see tools/prd_profile_rounds.sh
 *   -tag name  graph name written in the trace rows (default: the input path)
 *   -A  adaptive light budget (with -c): in CC mode the light edges stay active, so a round with the
 *       same budget re-tests the same light subgraph. Each round takes g times (default 2) the light
 *       edges the previous one had, measured by k_prune, so the light subgraph always grows; pruning
 *       stops when a round removes less than -t (default 0.15 with -A: below about 1/rho, the ratio of
 *       finisher to round cost per edge measured on the RTX 4090, a round does not pay for itself).
 *   -csr  the input stays a CSR on the GPU (as ECL-MST receives it) and the edge list is built from
 *       it inside the timed region (one thread per adjacency entry, balanced on hubs)
 *
 * Build (see cuda/build_prd.bat): nvcc -O3 -arch=sm_52 cuda/prd_mst.cu -o bin/prd_mst
 */
#include <cuda_runtime.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <chrono>

#define CK(call)                                                                                   \
    do {                                                                                           \
        cudaError_t e_ = (call);                                                                   \
        if (e_ != cudaSuccess) {                                                                   \
            fprintf(stderr, "CUDA error %s at %s:%d\n", cudaGetErrorString(e_), __FILE__, __LINE__); \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

enum { ACTIVE = 0, REMOVED = 1, IN_MST = 2 };
static const int TPB = 256;
static const int SAMPLE = 256;
static const unsigned long long NONE = ~0ull;

// ---------------------------------------------------------------------------------------------
// device helpers

// representative with path halving; parent[x] <= x always holds (hooks go from the larger
// root to the smaller), the ECL-CC invariant that keeps it wait-free
__device__ __forceinline__ int rep(int x, int *parent) {
    int cur = parent[x];
    if (cur != x) {
        int next, prev = x;
        while (cur > (next = parent[cur])) {
            parent[prev] = next;
            prev = cur;
            cur = next;
        }
    }
    return cur;
}

__device__ __forceinline__ void unite(int a, int b, int *parent) {
    int ra = rep(a, parent), rb = rep(b, parent);
    while (ra != rb) {
        if (ra < rb) { int t = ra; ra = rb; rb = t; }  // ra is the larger: hook ra -> rb
        int ret = atomicCAS(&parent[ra], ra, rb);
        if (ret == ra) break;
        ra = ret;  // somebody hooked ra first: continue from what it points to
    }
}

// append under a warp-aggregated atomic: one atomicAdd per warp
__device__ __forceinline__ int warp_append(bool keep, int *counter) {
    unsigned mask = __ballot_sync(0xffffffffu, keep);
    int lane = threadIdx.x & 31;
    int leader = __ffs(mask) - 1;
    int base = 0;
    if (lane == leader) base = atomicAdd(counter, __popc(mask));
    base = __shfl_sync(0xffffffffu, base, leader < 0 ? 0 : leader);
    return base + __popc(mask & ((1u << lane) - 1));
}

__device__ __forceinline__ uint32_t hash32(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352dU;
    x ^= x >> 15; x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

// ---------------------------------------------------------------------------------------------
// pruning rounds

// one block: 256 random active weights, bitonic sort in shared memory, pick the quantile
__global__ void k_pivot(const int4 *E, int na, uint32_t seed, float q, int *pivot) {
    __shared__ int s[SAMPLE];
    int t = threadIdx.x;
    s[t] = E[hash32(seed * 2654435761u + t) % (uint32_t)na].z;
    __syncthreads();
    for (int k = 2; k <= SAMPLE; k <<= 1)
        for (int j = k >> 1; j > 0; j >>= 1) {
            int o = t ^ j;
            if (o > t) {
                bool up = (t & k) == 0;
                int a = s[t], b = s[o];
                if ((a > b) == up) { s[t] = b; s[o] = a; }
            }
            __syncthreads();
        }
    if (t == 0) *pivot = s[(int)(q * (SAMPLE - 1))];
}

__global__ void k_init(int *parent, int n) {
    for (int i = blockIdx.x * blockDim.x + threadIdx.x; i < n; i += gridDim.x * blockDim.x) parent[i] = i;
}

// plain version: the lane that reads a light edge unites it, the lanes with a heavy edge idle
__global__ void k_hook_light_plain(const int4 *__restrict__ E, int na, const int *pivot, int *parent) {
    const int p = *pivot;
    for (int i = blockIdx.x * blockDim.x + threadIdx.x; i < na; i += gridDim.x * blockDim.x) {
        int4 e = E[i];
        if (e.z <= p) unite(e.x, e.y, parent);
    }
}

// warp queue: every warp reads 32 consecutive edges per step (coalesced, as before), appends the
// light ones to its own buffer in shared memory and runs unite only when the buffer holds a full
// warp of them, so all 32 lanes unite together. The buffer is a stack: below 32 entries before the
// append, at most 63 after, and the 32 on top are consumed. Whatever is left is united at the end.
static const int QCAP = 64;
__global__ void k_hook_light(const int4 *__restrict__ E, int na, const int *pivot, int *parent) {
    __shared__ int2 queue[TPB / 32][QCAP];
    const int p = *pivot;
    const int lane = threadIdx.x & 31;
    int2 *buf = queue[threadIdx.x >> 5];
    int cnt = 0;  // same value in every lane of the warp
    const int stride = gridDim.x * blockDim.x;
    // base is the warp's first edge: uniform in the warp, so whole warps iterate together
    for (int base = blockIdx.x * blockDim.x + (threadIdx.x & ~31); base < na; base += stride) {
        int i = base + lane;
        int4 e = make_int4(0, 0, 0, 0);
        bool light = false;
        if (i < na) {
            e = E[i];
            light = e.z <= p;
        }
        unsigned mask = __ballot_sync(0xffffffffu, light);
        if (light) buf[cnt + __popc(mask & ((1u << lane) - 1))] = make_int2(e.x, e.y);
        cnt += __popc(mask);
        __syncwarp();  // the appends are visible to every lane
        if (cnt >= 32) {
            cnt -= 32;
            int2 x = buf[cnt + lane];
            unite(x.x, x.y, parent);
            __syncwarp();  // the slots are read before the next append overwrites them
        }
    }
    if (lane < cnt) {
        int2 x = buf[lane];
        unite(x.x, x.y, parent);
    }
}

// full path compression: afterwards parent[x] is the root of x, a single load in k_prune
__global__ void k_compress(int *parent, int n) {
    for (int i = blockIdx.x * blockDim.x + threadIdx.x; i < n; i += gridDim.x * blockDim.x) {
        int r = parent[i];
        if (r != i) {
            int next;
            while (r > (next = parent[r])) r = next;
            parent[i] = r;
        }
    }
}

// heavy edges inside one light component are deleted, everything else is compacted into out
__global__ void k_prune(const int4 *__restrict__ E, int na, const int *pivot, const int *__restrict__ parent,
                        unsigned char *state, int4 *out, int *nout, int *nlight) {
    const int p = *pivot;
    const int stride = gridDim.x * blockDim.x;
    // whole warps iterate together (warp_append needs every lane)
    int limit = (na + 31) & ~31;
    int light = 0;  // lane 0: light edges seen by its warp
    for (int i = blockIdx.x * blockDim.x + threadIdx.x; i < limit + stride; i += stride) {
        if (i - (int)(threadIdx.x & 31) >= na) break;
        bool valid = i < na;
        int4 e = valid ? E[i] : make_int4(0, 0, 0, 0);
        light += __popc(__ballot_sync(0xffffffffu, valid && e.z <= p));
        bool keep = valid;
        if (valid && e.z > p && parent[e.x] == parent[e.y]) {
            keep = false;
            state[e.w] = REMOVED;
        }
        int pos = warp_append(keep, nout);
        if (keep) out[pos] = e;
    }
    if (nlight && (threadIdx.x & 31) == 0 && light) atomicAdd(nlight, light);
}

// -csr: edge list from the CSR, in the same order as the host builds it (u ascending, then the CSR
// order; edge id = position). Every warp owns a contiguous chunk of adjacency entries and walks it 32
// at a time; the vertex u of entry j is the last one with idx[u] <= j, found between the row of the
// previous step and a galloping bound (a few steps, balanced however skewed the degrees). Pass 1
// counts the kept entries (v > u) per warp, an exclusive scan turns the counts into offsets, pass 2
// writes.
__device__ __forceinline__ int csr_row(const int *__restrict__ idx, int lo, int hi, int j) {
    while (lo < hi) {
        int mid = (lo + hi + 1) >> 1;
        if (idx[mid] <= j) lo = mid; else hi = mid - 1;
    }
    return lo;
}
template <bool WRITE>
__global__ void k_csr2coo(const int *__restrict__ idx, const int *__restrict__ adj, const int *__restrict__ wt, int n,
                          int len, int *wcnt, int4 *out) {
    const int lane = threadIdx.x & 31;
    const int W = gridDim.x * blockDim.x / 32, w = (blockIdx.x * blockDim.x + threadIdx.x) / 32;
    const int chunk = ((len + W - 1) / W + 31) & ~31;
    const int ws = min(w * chunk, len), we = min(ws + chunk, len);
    if (ws >= we) {
        if (!WRITE && lane == 0) wcnt[w] = 0;
        return;
    }
    int ucur = 0;
    if (lane == 0) ucur = csr_row(idx, 0, n - 1, ws);
    ucur = __shfl_sync(0xffffffffu, ucur, 0);
    const int out0 = WRITE ? wcnt[w] : 0;
    int count = 0;
    for (int base = ws; base < we; base += 32) {
        const int i = base + lane, wlast = min(base + 31, we - 1);
        int hi = 0;
        if (lane == 0) {  // gallop from ucur to the row of wlast
            int lo = ucur, step = 1;
            while (lo + step < n && idx[lo + step] <= wlast) { lo += step; step <<= 1; }
            hi = csr_row(idx, lo, min(lo + step, n - 1), wlast);
        }
        hi = __shfl_sync(0xffffffffu, hi, 0);
        bool keep = false;
        int u = 0, v = 0;
        if (i < we) {
            v = adj[i];
            u = csr_row(idx, ucur, hi, i);
            keep = v > u;
        }
        unsigned mask = __ballot_sync(0xffffffffu, keep);
        if (WRITE && keep) {
            int pos = out0 + count + __popc(mask & ((1u << lane) - 1));
            out[pos] = make_int4(u, v, wt[i], pos);
        }
        count += __popc(mask);
        ucur = hi;
    }
    if (!WRITE && lane == 0) wcnt[w] = count;
}
// exclusive prefix sum of a[0..len) in one block of 1024 threads
__global__ void k_scan_excl(int *a, int len) {
    __shared__ int s[1024];
    const int t = threadIdx.x, per = (len + 1023) / 1024, b = t * per, e = min(b + per, len);
    int sum = 0;
    for (int i = b; i < e; i++) sum += a[i];
    s[t] = sum;
    __syncthreads();
    for (int o = 1; o < 1024; o <<= 1) {
        int x = t >= o ? s[t - o] : 0;
        __syncthreads();
        s[t] += x;
        __syncthreads();
    }
    int run = s[t] - sum;
    for (int i = b; i < e; i++) { int x = a[i]; a[i] = run; run += x; }
}

// ---------------------------------------------------------------------------------------------
// finisher: Borůvka hooking on the surviving edges. Strict order (weight, position), so the
// picks form no cycle except mutual pairs, which the smaller root breaks. The edges carry
// component ids (relabeled after every iteration) and the vertex kernels run on a compact
// list of the live roots only, so an iteration costs O(active edges + live roots), not O(n).

__global__ void k_fin_init(int *parent, int *roots, unsigned long long *best, int n) {
    for (int i = blockIdx.x * blockDim.x + threadIdx.x; i < n; i += gridDim.x * blockDim.x) {
        parent[i] = i; roots[i] = i; best[i] = NONE;
    }
}

__global__ void k_fin_min(const int4 *__restrict__ E, int na, unsigned long long *best) {
    for (int i = blockIdx.x * blockDim.x + threadIdx.x; i < na; i += gridDim.x * blockDim.x) {
        int4 e = E[i];  // e.x != e.y: internal edges are dropped by the compaction
        unsigned long long key = ((unsigned long long)(unsigned)e.z << 32) | (unsigned)i;
        if (key < best[e.x]) atomicMin(&best[e.x], key);
        if (key < best[e.y]) atomicMin(&best[e.y], key);
    }
}

// parent[r] == r for every listed root here; hooks write parent[r] of the hooking root only
__global__ void k_fin_hook(const int4 *__restrict__ E, const int *__restrict__ roots, int nr,
                           const unsigned long long *__restrict__ best, int *parent,
                           unsigned char *state, unsigned long long *wsum, int *cnt) {
    unsigned long long w = 0;  // per thread, reduced per warp at the end (every lane gets there)
    int k_cnt = 0;
    for (int i = blockIdx.x * blockDim.x + threadIdx.x; i < nr; i += gridDim.x * blockDim.x) {
        int c = roots[i];
        unsigned long long k = best[c];
        if (k == NONE) continue;
        int4 e = E[(unsigned)(k & 0xffffffffu)];
        int other = e.x == c ? e.y : e.x;
        if (best[other] == k && c < other) continue;  // mutual pair: the smaller stays root
        parent[c] = other;
        state[e.w] = IN_MST;
        w += (unsigned)e.z;
        k_cnt++;
    }
    // one atomic pair per warp instead of per hooked root: on graphs with n ~ m (roads, grids) the
    // first iteration hooks tens of millions of roots onto the same two counters
    for (int o = 16; o > 0; o >>= 1) {
        w += __shfl_down_sync(0xffffffffu, w, o);
        k_cnt += __shfl_down_sync(0xffffffffu, k_cnt, o);
    }
    if ((threadIdx.x & 31) == 0 && k_cnt) {
        atomicAdd(wsum, w);
        atomicAdd(cnt, k_cnt);
    }
}

// pointer jumping over the old roots; the ones still roots and with an edge stay listed
__global__ void k_fin_jump(const int *__restrict__ roots, int nr, int *parent, unsigned long long *best,
                           int *out, int *nout) {
    const int stride = gridDim.x * blockDim.x;
    int limit = (nr + 31) & ~31;
    for (int i = blockIdx.x * blockDim.x + threadIdx.x; i < limit + stride; i += stride) {
        if (i - (int)(threadIdx.x & 31) >= nr) break;
        bool keep = false;
        int c = 0;
        if (i < nr) {
            c = roots[i];
            int r = parent[c];
            while (r != parent[r]) r = parent[r];
            parent[c] = r;
            keep = r == c && best[c] != NONE;  // NONE: no edge left, the component is final
            best[c] = NONE;
        }
        int pos = warp_append(keep, nout);
        if (keep) out[pos] = c;
    }
}

__global__ void k_fin_compact(const int4 *__restrict__ E, int na, const int *__restrict__ parent, int4 *out,
                              int *nout) {
    const int stride = gridDim.x * blockDim.x;
    int limit = (na + 31) & ~31;
    for (int i = blockIdx.x * blockDim.x + threadIdx.x; i < limit + stride; i += stride) {
        if (i - (int)(threadIdx.x & 31) >= na) break;
        bool keep = false;
        int4 e = make_int4(0, 0, 0, 0);
        if (i < na) {
            e = E[i];
            e.x = parent[e.x];
            e.y = parent[e.y];
            keep = e.x != e.y;
        }
        int pos = warp_append(keep, nout);
        if (keep) out[pos] = e;
    }
}

// ---------------------------------------------------------------------------------------------
// ablation (-m msf): the light part solved as GBBS and ECL-MST do, with its full MSF
// (the same Borůvka as the finisher), light edges resolved and gone, heavy edges filtered
// against the components of that MSF. Everything else is the same code as PRD.

__global__ void k_split(const int4 *__restrict__ E, int na, const int *pivot, int4 *L, int *nL, int4 *H, int *nH) {
    const int p = *pivot;
    const int stride = gridDim.x * blockDim.x;
    int limit = (na + 31) & ~31;
    for (int i = blockIdx.x * blockDim.x + threadIdx.x; i < limit + stride; i += stride) {
        if (i - (int)(threadIdx.x & 31) >= na) break;
        bool valid = i < na;
        int4 e = valid ? E[i] : make_int4(0, 0, 0, 0);
        bool light = valid && e.z <= p, heavy = valid && e.z > p;
        int pl = warp_append(light, nL);
        int ph = warp_append(heavy, nH);
        if (light) L[pl] = e;
        if (heavy) H[ph] = e;
    }
}

__global__ void k_roots(const int *__restrict__ parent, int n, int *out, int *nout) {
    const int stride = gridDim.x * blockDim.x;
    int limit = (n + 31) & ~31;
    for (int i = blockIdx.x * blockDim.x + threadIdx.x; i < limit + stride; i += stride) {
        if (i - (int)(threadIdx.x & 31) >= n) break;
        bool keep = i < n && parent[i] == i;
        int pos = warp_append(keep, nout);
        if (keep) out[pos] = i;
    }
}

// profiling only (-trace): light edges and light components of a round
__global__ void k_count_light(const int4 *__restrict__ E, int na, const int *pivot, int *cnt) {
    const int p = *pivot;
    int c = 0;
    for (int i = blockIdx.x * blockDim.x + threadIdx.x; i < na; i += gridDim.x * blockDim.x) c += E[i].z <= p;
    for (int o = 16; o > 0; o >>= 1) c += __shfl_down_sync(0xffffffffu, c, o);
    if ((threadIdx.x & 31) == 0 && c) atomicAdd(cnt, c);
}
__global__ void k_count_roots(const int *__restrict__ parent, int n, int *cnt) {
    int c = 0;
    for (int i = blockIdx.x * blockDim.x + threadIdx.x; i < n; i += gridDim.x * blockDim.x) c += parent[i] == i;
    for (int o = 16; o > 0; o >>= 1) c += __shfl_down_sync(0xffffffffu, c, o);
    if ((threadIdx.x & 31) == 0 && c) atomicAdd(cnt, c);
}

// heavy edges: relabel to the current roots (full chase: roots dropped early by the
// Borůvka keep a pointer that may be one hook old), drop the internal ones
__global__ void k_filter(const int4 *__restrict__ E, int na, const int *__restrict__ parent, unsigned char *state,
                         int4 *out, int *nout) {
    const int stride = gridDim.x * blockDim.x;
    int limit = (na + 31) & ~31;
    for (int i = blockIdx.x * blockDim.x + threadIdx.x; i < limit + stride; i += stride) {
        if (i - (int)(threadIdx.x & 31) >= na) break;
        bool keep = false;
        int4 e = make_int4(0, 0, 0, 0);
        if (i < na) {
            e = E[i];
            int a = e.x, b = e.y;
            while (a != parent[a]) a = parent[a];
            while (b != parent[b]) b = parent[b];
            e.x = a; e.y = b;
            keep = a != b;
            if (!keep) state[e.w] = REMOVED;
        }
        int pos = warp_append(keep, nout);
        if (keep) out[pos] = e;
    }
}

// ---------------------------------------------------------------------------------------------
// host

struct Graph {
    int n;
    size_t m;      // undirected edges
    int4 *edges;   // (u, v, w, id), u < v
};

static int *h_idx = NULL, *h_adj = NULL, *h_wt = NULL;  // -csr: the CSR kept for the GPU
static int h_len = 0;
static bool keep_csr = false;

static Graph read_egr(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    int n, dm;
    if (fread(&n, 4, 1, f) != 1 || fread(&dm, 4, 1, f) != 1) { fprintf(stderr, "bad header\n"); exit(1); }
    int *idx = (int *)malloc(((size_t)n + 1) * 4), *lst = (int *)malloc((size_t)dm * 4), *wt = (int *)malloc((size_t)dm * 4);
    if (fread(idx, 4, (size_t)n + 1, f) != (size_t)n + 1 || fread(lst, 4, dm, f) != (size_t)dm ||
        fread(wt, 4, dm, f) != (size_t)dm) {
        fprintf(stderr, "%s: truncated or without weights\n", path);
        exit(1);
    }
    fclose(f);
    Graph g;
    g.n = n;
    g.edges = (int4 *)malloc((size_t)dm / 2 * sizeof(int4) + 16);
    size_t m = 0;
    for (int u = 0; u < n; u++)
        for (int j = idx[u]; j < idx[u + 1]; j++)
            if (lst[j] > u) { g.edges[m] = make_int4(u, lst[j], wt[j], (int)m); m++; }
    g.m = m;
    if (keep_csr) { h_idx = idx; h_adj = lst; h_wt = wt; h_len = dm; }
    else { free(idx); free(lst); free(wt); }
    return g;
}

static uint64_t xs = 0x9E3779B97F4A7C15ull;
static uint64_t xrand() { xs ^= xs << 13; xs ^= xs >> 7; xs ^= xs << 17; return xs; }

static Graph gen_mesh(int W, int H) {
    Graph g;
    g.n = W * H;
    g.edges = (int4 *)malloc((size_t)2 * W * H * sizeof(int4));
    size_t m = 0;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int id = y * W + x;
            if (x + 1 < W) { g.edges[m] = make_int4(id, id + 1, 1 + (int)(xrand() % 1000000), (int)m); m++; }
            if (y + 1 < H) { g.edges[m] = make_int4(id, id + W, 1 + (int)(xrand() % 1000000), (int)m); m++; }
        }
    g.m = m;
    return g;
}

// sequential Kruskal: (weight, count) of the minimum spanning forest
static int *uf;
static int uf_find(int x) {
    while (uf[x] != x) { uf[x] = uf[uf[x]]; x = uf[x]; }
    return x;
}
static int cmp_w(const void *a, const void *b) {
    const int4 *x = (const int4 *)a, *y = (const int4 *)b;
    return x->z < y->z ? -1 : x->z > y->z;
}
static void kruskal(const Graph &g, unsigned long long *w, int *cnt) {
    int4 *e = (int4 *)malloc(g.m * sizeof(int4));
    memcpy(e, g.edges, g.m * sizeof(int4));
    qsort(e, g.m, sizeof(int4), cmp_w);
    uf = (int *)malloc(g.n * sizeof(int));
    for (int i = 0; i < g.n; i++) uf[i] = i;
    *w = 0; *cnt = 0;
    for (size_t i = 0; i < g.m; i++) {
        int a = uf_find(e[i].x), b = uf_find(e[i].y);
        if (a != b) { uf[a] = b; *w += (unsigned)e[i].z; (*cnt)++; }
    }
    free(uf); free(e);
}

struct Result {
    double ms, prune_ms;
    unsigned long long w;
    int cnt, rounds, fin_iters;
    size_t after_prune;
};

static bool hook_plain = false;  // -plainhook: light edges united by the lane that read them
static int max_rounds = 1 << 30;  // -R
static bool adaptive = false;     // -A
static int *d_idx = NULL, *d_adj = NULL, *d_wt = NULL, *d_wcnt = NULL;  // -csr, on the GPU

// ---- profiling (-trace): per-phase CUDA events, one CSV row per round / finisher iteration
static FILE *g_trace = NULL;      // non-NULL only during the trace run
static char g_cfg[256];           // graph,mode,c,g,t,R columns
static cudaEvent_t g_ev[6];
static void ev(int i) { if (g_trace) CK(cudaEventRecord(g_ev[i])); }
static float ev_ms(int a, int b) {
    float m;
    CK(cudaEventSynchronize(g_ev[b]));
    CK(cudaEventElapsedTime(&m, g_ev[a], g_ev[b]));
    return m;
}
// kind: round | msf_round | light_fin | fin | total; ms_a..ms_d are kind-specific phases
//   round:     a = pivot + init, b = hook light, c = compress, d = prune + compaction
//   msf_round: a = pivot + split + roots, b = Borůvka of the light edges (see light_fin rows), c = filter
//   fin / light_fin: a = min, b = hook, c = jump, d = compact
static void trace_row(const char *kind, int round, int idx, long long pivot, double qr, long long na_in,
                      long long n_light, long long comps, long long na_out, long long nr_in, long long nr_out,
                      float a, float b, float c, float d) {
    if (!g_trace) return;
    fprintf(g_trace, "%s,%s,%d,%d,%lld,%.4f,%lld,%lld,%lld,%lld,%lld,%lld,%.4f,%.4f,%.4f,%.4f,%.4f\n", g_cfg, kind, round,
            idx, pivot, qr, na_in, n_light, comps, na_out, nr_in, nr_out, a, b, c, d, a + b + c + d);
}
static const char *TRACE_HEADER =
    "graph,n,m,mode,c,g,t,R,kind,round,idx,pivot,qr,na_in,n_light,light_comps,na_out,nr_in,nr_out,"
    "ms_a,ms_b,ms_c,ms_d,ms_sum\n";

static int grid_for(size_t work, int sms) {
    size_t b = (work + TPB - 1) / TPB;
    size_t cap = (size_t)sms * 32;
    if (b > cap) b = cap;
    return b ? (int)b : 1;
}

// Borůvka on the na edges in *cur (labels = roots listed in *rcur), until no edge is left.
// dCnt[0], dCnt[1] must be 0 on entry and are 0 on exit; dCnt[2] counts the MST edges.
static int boruvka(int4 **cur, int4 **nxt, int na, int **rcur, int **rnxt, int nr, int *dParent,
                   unsigned long long *dBest, unsigned char *dState, int *dCnt, unsigned long long *dW, int sms,
                   bool verbose, const char *tag, int round = -1) {
    int iters = 0;
    while (na > 0) {
        ev(0);
        k_fin_min<<<grid_for(na, sms), TPB>>>(*cur, na, dBest);
        ev(1);
        k_fin_hook<<<grid_for(nr, sms), TPB>>>(*cur, *rcur, nr, dBest, dParent, dState, dW, dCnt + 2);
        ev(2);
        k_fin_jump<<<grid_for(nr, sms), TPB>>>(*rcur, nr, dParent, dBest, *rnxt, dCnt + 1);
        ev(3);
        k_fin_compact<<<grid_for(na, sms), TPB>>>(*cur, na, dParent, *nxt, dCnt);
        ev(4);
        int c2[2];
        CK(cudaMemcpy(c2, dCnt, 2 * sizeof(int), cudaMemcpyDeviceToHost));
        CK(cudaMemsetAsync(dCnt, 0, 2 * sizeof(int)));
        if (g_trace)
            trace_row(round < 0 ? "fin" : "light_fin", round, iters, -1, 0, na, -1, -1, c2[0], nr, c2[1], ev_ms(0, 1),
                      ev_ms(1, 2), ev_ms(2, 3), ev_ms(3, 4));
        iters++;
        if (verbose) printf("  %s %d: active %d -> %d, roots %d -> %d\n", tag, iters, na, c2[0], nr, c2[1]);
        int4 *t = *cur; *cur = *nxt; *nxt = t;
        int *rt = *rcur; *rcur = *rnxt; *rnxt = rt;
        na = c2[0];
        nr = c2[1];
    }
    return iters;
}

static Result run(const Graph &g, int4 *dE0, int4 *dA, int4 *dB, int *dParent, int *dRoots,
                  unsigned long long *dBest, unsigned char *dState, int *dCnt, int *dPivot,
                  unsigned long long *dW, float q, float cfac, float growth, float tmin, int sms, bool verbose,
                  bool msf, int4 *dL, int4 *dL2) {
    Result R = {};
    cudaEvent_t t0, t1, tp;
    CK(cudaEventCreate(&t0)); CK(cudaEventCreate(&t1)); CK(cudaEventCreate(&tp));
    int n = g.n;
    int na = (int)g.m;
    if (!d_idx) CK(cudaMemcpy(dA, dE0, (size_t)na * sizeof(int4), cudaMemcpyDeviceToDevice));
    CK(cudaDeviceSynchronize());

    CK(cudaEventRecord(t0));
    if (d_idx) {  // -csr: the edge list is built here, inside the timed region, as ECL-MST does
        const int gb = grid_for(h_len, sms), nw = gb * TPB / 32;
        k_csr2coo<false><<<gb, TPB>>>(d_idx, d_adj, d_wt, n, h_len, d_wcnt, dA);
        k_scan_excl<<<1, 1024>>>(d_wcnt, nw);
        k_csr2coo<true><<<gb, TPB>>>(d_idx, d_adj, d_wt, n, h_len, d_wcnt, dA);
    }
    CK(cudaMemsetAsync(dState, ACTIVE, g.m));
    int4 *cur = dA, *nxt = dB;
    const int gn = grid_for(n, sms);
    int *rcur = dRoots, *rnxt = dRoots + n;
    if (msf) {
        k_fin_init<<<gn, TPB>>>(dParent, dRoots, dBest, n);
        CK(cudaMemsetAsync(dW, 0, sizeof(unsigned long long)));
        CK(cudaMemsetAsync(dCnt, 0, 5 * sizeof(int)));
    }
    for (int round = 0; msf && round < max_rounds && tmin <= 1.0f && na > 0 && na >= n; round++) {
        float qr = q;
        if (cfac > 0) {
            qr = cfac * (float)n / (float)na;
            if (qr > 0.9f) qr = 0.9f;
            if (qr < 0.05f) qr = 0.05f;
        }
        ev(0);
        k_pivot<<<1, SAMPLE>>>(cur, na, 0x1234u + round, qr, dPivot);
        k_split<<<grid_for(na, sms), TPB>>>(cur, na, dPivot, dL, dCnt + 3, nxt, dCnt + 4);
        k_roots<<<gn, TPB>>>(dParent, n, rcur, dCnt + 1);
        int c5[5];
        CK(cudaMemcpy(c5, dCnt, 5 * sizeof(int), cudaMemcpyDeviceToHost));
        CK(cudaMemsetAsync(dCnt + 1, 0, sizeof(int)));
        CK(cudaMemsetAsync(dCnt + 3, 0, 2 * sizeof(int)));
        int nl = c5[3], nh = c5[4], nr0 = c5[1];
        int4 *lc = dL, *ln = dL2;
        float ms_split = 0;
        ev(5);
        if (g_trace) ms_split = ev_ms(0, 5);
        FILE *tr = g_trace;
        cudaEvent_t eb0, eb1;  // the Borůvka records its own rows with g_ev, so bracket it separately
        if (tr) { CK(cudaEventCreate(&eb0)); CK(cudaEventCreate(&eb1)); CK(cudaEventRecord(eb0)); }
        R.fin_iters += boruvka(&lc, &ln, nl, &rcur, &rnxt, nr0, dParent, dBest, dState, dCnt, dW, sms, verbose,
                               "light msf", round);
        if (tr) CK(cudaEventRecord(eb1));
        ev(0);
        k_filter<<<grid_for(nh, sms), TPB>>>(nxt, nh, dParent, dState, cur, dCnt);
        ev(1);
        int ns;
        CK(cudaMemcpy(&ns, dCnt, sizeof(int), cudaMemcpyDeviceToHost));
        if (tr) {
            float mb;
            CK(cudaEventElapsedTime(&mb, eb0, eb1));
            int p;
            CK(cudaMemcpy(&p, dPivot, sizeof(int), cudaMemcpyDeviceToHost));
            trace_row("msf_round", round, 0, p, qr, na, nl, -1, ns, nr0, -1, ms_split, mb, ev_ms(0, 1), 0);
            CK(cudaEventDestroy(eb0)); CK(cudaEventDestroy(eb1));
        }
        CK(cudaMemsetAsync(dCnt, 0, sizeof(int)));
        R.rounds++;
        if (verbose) printf("  round %d (msf): light %d resolved, heavy %d -> %d\n", round, nl, nh, ns);
        int removed = na - ns;  // light edges resolved + heavy edges dropped
        na = ns;
        if (removed == 0 || removed < tmin * (na + removed)) break;
    }
    // pruning rounds
    float lnext = cfac * (float)n;  // -A: light edges wanted in the next round
    for (int round = 0; !msf && round < max_rounds && tmin <= 1.0f && na > 0 && na >= n; round++) {  // fewer than n edges: already a forest or close
        // fixed percentile q, or (cfac > 0) the one that leaves about cfac * n light edges
        float qr = q;
        if (cfac > 0) {
            qr = cfac * powf(growth, (float)round) * (float)n / (float)na;  // light budget grows: the light edges stay active
            if (adaptive) qr = lnext / (float)na;
            if (qr > 0.9f) qr = 0.9f;
            if (qr < 0.05f) qr = 0.05f;
        }
        ev(0);
        k_pivot<<<1, SAMPLE>>>(cur, na, 0x1234u + round, qr, dPivot);
        k_init<<<gn, TPB>>>(dParent, n);
        ev(1);
        if (hook_plain) k_hook_light_plain<<<grid_for(na, sms), TPB>>>(cur, na, dPivot, dParent);
        else k_hook_light<<<grid_for(na, sms), TPB>>>(cur, na, dPivot, dParent);
        ev(2);
        k_compress<<<gn, TPB>>>(dParent, n);
        ev(3);
        CK(cudaMemsetAsync(dCnt, 0, 2 * sizeof(int)));  // [0] survivors, [1] light edges (both 0 again below)
        k_prune<<<grid_for(na, sms), TPB>>>(cur, na, dPivot, dParent, dState, nxt, dCnt, dCnt + 1);
        ev(4);
        int c01[2];
        CK(cudaMemcpy(c01, dCnt, 2 * sizeof(int), cudaMemcpyDeviceToHost));
        CK(cudaMemsetAsync(dCnt + 1, 0, sizeof(int)));
        int nb = c01[0], nl = c01[1];
        if (g_trace) {  // counts after the timed phases; the trace run is not a timed run
            int c[2] = {0, 0}, p;
            CK(cudaMemsetAsync(dCnt + 3, 0, 2 * sizeof(int)));
            k_count_light<<<grid_for(na, sms), TPB>>>(cur, na, dPivot, dCnt + 3);
            k_count_roots<<<gn, TPB>>>(dParent, n, dCnt + 4);
            CK(cudaMemcpy(c, dCnt + 3, 2 * sizeof(int), cudaMemcpyDeviceToHost));
            CK(cudaMemsetAsync(dCnt + 3, 0, 2 * sizeof(int)));
            CK(cudaMemcpy(&p, dPivot, sizeof(int), cudaMemcpyDeviceToHost));
            trace_row("round", round, 0, p, qr, na, c[0], c[1], nb, -1, -1, ev_ms(0, 1), ev_ms(1, 2), ev_ms(2, 3),
                      ev_ms(3, 4));
        }
        R.rounds++;
        if (verbose) {
            int p;
            CK(cudaMemcpy(&p, dPivot, sizeof(int), cudaMemcpyDeviceToHost));
            printf("  round %d: pivot %d, active %d -> %d (removed %.1f%%)\n", round, p, na, nb,
                   100.0 * (na - nb) / na);
        }
        int removed = na - nb;
        int4 *t = cur; cur = nxt; nxt = t;
        na = nb;
        if (adaptive) {
            float f = (float)removed / (float)(na + removed);
            if (verbose) printf("  adaptive: light %d, removed %.1f%%\n", nl, 100.0f * f);
            if (f < tmin) break;              // below about 1/rho a round does not pay for itself
            lnext = growth * (float)nl;       // never the same light subgraph twice: only up
        } else if (removed == 0 || removed < tmin * (na + removed)) break;
    }
    R.after_prune = na;
    CK(cudaEventRecord(tp));

    // finisher: hooking on the survivors
    int nr;
    if (msf) {
        k_roots<<<gn, TPB>>>(dParent, n, rcur, dCnt + 1);
        CK(cudaMemcpy(&nr, dCnt + 1, sizeof(int), cudaMemcpyDeviceToHost));
        CK(cudaMemsetAsync(dCnt + 1, 0, sizeof(int)));
    } else {
        k_fin_init<<<gn, TPB>>>(dParent, dRoots, dBest, n);
        CK(cudaMemsetAsync(dW, 0, sizeof(unsigned long long)));
        CK(cudaMemsetAsync(dCnt, 0, 5 * sizeof(int)));
        nr = n;
    }
    R.fin_iters += boruvka(&cur, &nxt, na, &rcur, &rnxt, nr, dParent, dBest, dState, dCnt, dW, sms, verbose, "finisher");
    CK(cudaEventRecord(t1));
    CK(cudaEventSynchronize(t1));
    float ms;
    CK(cudaEventElapsedTime(&ms, t0, t1));
    CK(cudaGetLastError());
    R.ms = ms;
    CK(cudaEventElapsedTime(&ms, t0, tp));
    R.prune_ms = ms;
    if (g_trace) {
        int cnt;
        CK(cudaMemcpy(&cnt, dCnt + 2, sizeof(int), cudaMemcpyDeviceToHost));
        // total: na_in = m, na_out = active after pruning, nr_out = MST edges, a = pruning ms, b = finisher ms
        trace_row("total", R.rounds, R.fin_iters, -1, 0, (long long)g.m, -1, -1, (long long)R.after_prune, n, cnt,
                  (float)R.prune_ms, (float)(R.ms - R.prune_ms), 0, 0);
    }
    CK(cudaMemcpy(&R.w, dW, sizeof(R.w), cudaMemcpyDeviceToHost));
    CK(cudaMemcpy(&R.cnt, dCnt + 2, sizeof(int), cudaMemcpyDeviceToHost));
    CK(cudaEventDestroy(t0)); CK(cudaEventDestroy(t1)); CK(cudaEventDestroy(tp));
    return R;
}

int main(int argc, char **argv) {
    const char *path = NULL;
    float q = 0.75f, cfac = 0.0f, growth = 1.0f, tmin = 0.05f;
    bool t_set = false;
    int runs = 5;
    bool check = true, verbose = false, msf = false;
    const char *trace_path = NULL, *tag = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-q") && i + 1 < argc) q = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "-c") && i + 1 < argc) cfac = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "-g") && i + 1 < argc) growth = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "-t") && i + 1 < argc) { tmin = (float)atof(argv[++i]); t_set = true; }
        else if (!strcmp(argv[i], "-r") && i + 1 < argc) runs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-nocheck")) check = false;
        else if (!strcmp(argv[i], "-m") && i + 1 < argc) msf = !strcmp(argv[++i], "msf");
        else if (!strcmp(argv[i], "-v")) verbose = true;
        else if (!strcmp(argv[i], "-plainhook")) hook_plain = true;
        else if (!strcmp(argv[i], "-R") && i + 1 < argc) max_rounds = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-A")) adaptive = true;
        else if (!strcmp(argv[i], "-csr")) keep_csr = true;
        else if (!strcmp(argv[i], "-trace") && i + 1 < argc) trace_path = argv[++i];
        else if (!strcmp(argv[i], "-tag") && i + 1 < argc) tag = argv[++i];
        else path = argv[i];
    }

    auto h0 = std::chrono::steady_clock::now();
    if (keep_csr && !path) { fprintf(stderr, "-csr needs an .egr input\n"); return 1; }
    if (adaptive && cfac <= 0) cfac = 1.5f;
    if (adaptive && growth <= 1.0f) growth = 2.0f;
    if (adaptive && !t_set) tmin = 0.15f;
    Graph g = path ? read_egr(path) : gen_mesh(2000, 2000);
    double load_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - h0).count();
    printf("PRD-MST  input %s: n %d, m %zu undirected (avg degree %.2f), loaded in %.0f ms\n",
           path ? path : "generated 2000x2000 mesh", g.n, g.m, 2.0 * g.m / g.n, load_ms);
    if (cfac > 0) printf("  adaptive pivot: about %.2f n light edges per round", cfac);
    else printf("  pivot quantile %.2f", q);
    printf(", finisher below %.1f%% removed per round%s\n", 100.0 * tmin, msf ? ", light part: MSF (ablation)" : "");
    if (adaptive) printf("  adaptive budget: light edges x%.2f per round, stop below %.1f%% removed\n", growth, 100.0 * tmin);
    if (keep_csr) printf("  input: CSR on the GPU, edge list built inside the timed region\n");

    cudaDeviceProp prop;
    CK(cudaGetDeviceProperties(&prop, 0));
    int sms = prop.multiProcessorCount;
    printf("  GPU %s, %d SMs\n", prop.name, sms);

    int4 *dE0, *dA, *dB;
    int *dParent, *dRoots, *dCnt, *dPivot;
    unsigned long long *dBest, *dW;
    unsigned char *dState;
    CK(cudaMalloc(&dE0, g.m * sizeof(int4)));
    CK(cudaMalloc(&dA, g.m * sizeof(int4)));
    CK(cudaMalloc(&dB, g.m * sizeof(int4)));
    CK(cudaMalloc(&dParent, g.n * sizeof(int)));
    CK(cudaMalloc(&dRoots, 2 * (size_t)g.n * sizeof(int)));
    CK(cudaMalloc(&dBest, g.n * sizeof(unsigned long long)));
    CK(cudaMalloc(&dState, g.m));
    CK(cudaMalloc(&dCnt, 5 * sizeof(int)));
    CK(cudaMalloc(&dPivot, sizeof(int)));
    int4 *dL = NULL, *dL2 = NULL;
    if (msf) {
        CK(cudaMalloc(&dL, g.m * sizeof(int4)));
        CK(cudaMalloc(&dL2, g.m * sizeof(int4)));
    }
    CK(cudaMalloc(&dW, sizeof(unsigned long long)));
    if (keep_csr) {  // uploaded outside the timed region, as ECL-MST does
        CK(cudaMalloc(&d_idx, ((size_t)g.n + 1) * sizeof(int)));
        CK(cudaMalloc(&d_adj, (size_t)h_len * sizeof(int)));
        CK(cudaMalloc(&d_wt, (size_t)h_len * sizeof(int)));
        CK(cudaMalloc(&d_wcnt, (size_t)sms * 32 * (TPB / 32) * sizeof(int)));  // one count per warp of grid_for
        CK(cudaMemcpy(d_idx, h_idx, ((size_t)g.n + 1) * sizeof(int), cudaMemcpyHostToDevice));
        CK(cudaMemcpy(d_adj, h_adj, (size_t)h_len * sizeof(int), cudaMemcpyHostToDevice));
        CK(cudaMemcpy(d_wt, h_wt, (size_t)h_len * sizeof(int), cudaMemcpyHostToDevice));
    }
    cudaEvent_t c0, c1;
    CK(cudaEventCreate(&c0)); CK(cudaEventCreate(&c1));
    CK(cudaEventRecord(c0));
    CK(cudaMemcpy(dE0, g.edges, g.m * sizeof(int4), cudaMemcpyHostToDevice));
    CK(cudaEventRecord(c1));
    CK(cudaEventSynchronize(c1));
    float h2d;
    CK(cudaEventElapsedTime(&h2d, c0, c1));

    if (trace_path) {  // one extra, untimed run with per-phase events
        FILE *tf = fopen(trace_path, "a");
        if (!tf) { perror(trace_path); return 1; }
        fseek(tf, 0, SEEK_END);
        if (ftell(tf) == 0) fputs(TRACE_HEADER, tf);
        snprintf(g_cfg, sizeof g_cfg, "%s,%d,%zu,%s,%.3f,%.3f,%.3f,%d", tag ? tag : (path ? path : "mesh"), g.n, g.m,
                 msf ? (keep_csr ? "msf-csr" : "msf") : adaptive ? (keep_csr ? "cc-A-csr" : "cc-A") : (keep_csr ? "cc-csr" : "cc"), cfac > 0 ? cfac : -q, growth, tmin, max_rounds >= (1 << 30) ? -1 : max_rounds);
        for (int i = 0; i < 6; i++) CK(cudaEventCreate(&g_ev[i]));
        g_trace = tf;
        run(g, dE0, dA, dB, dParent, dRoots, dBest, dState, dCnt, dPivot, dW, q, cfac, growth, tmin, sms, false, msf,
            dL, dL2);
        g_trace = NULL;
        fclose(tf);
        for (int i = 0; i < 6; i++) CK(cudaEventDestroy(g_ev[i]));
    }

    Result best = {};
    best.ms = 1e30;
    for (int r = 0; r < runs; r++) {
        Result R = run(g, dE0, dA, dB, dParent, dRoots, dBest, dState, dCnt, dPivot, dW, q, cfac, growth, tmin, sms,
                       verbose && r == 0, msf, dL, dL2);
        if (R.ms < best.ms) best = R;
    }
    printf("  rounds %d, active after pruning %zu (%.1f%% of m, %.2f n), finisher iterations %d\n",
           best.rounds, best.after_prune, 100.0 * best.after_prune / g.m, (double)best.after_prune / g.n,
           best.fin_iters);
    printf("  MST edges %d, weight %llu\n", best.cnt, best.w);
    printf("  device time %.3f ms (best of %d): pruning %.3f ms, finisher %.3f ms; H2D %.3f ms\n", best.ms,
           runs, best.prune_ms, best.ms - best.prune_ms, h2d);

    int ok = 0;
    if (check && keep_csr) {  // the edge list built on the GPU must equal the host one, edge by edge
        const int gb = grid_for(h_len, sms), nw = gb * TPB / 32;
        k_csr2coo<false><<<gb, TPB>>>(d_idx, d_adj, d_wt, g.n, h_len, d_wcnt, dA);
        k_scan_excl<<<1, 1024>>>(d_wcnt, nw);
        k_csr2coo<true><<<gb, TPB>>>(d_idx, d_adj, d_wt, g.n, h_len, d_wcnt, dA);
        int4 *h = (int4 *)malloc(g.m * sizeof(int4));
        CK(cudaMemcpy(h, dA, g.m * sizeof(int4), cudaMemcpyDeviceToHost));
        size_t bad = 0;
        for (size_t i = 0; i < g.m; i++)
            bad += h[i].x != g.edges[i].x || h[i].y != g.edges[i].y || h[i].z != g.edges[i].z || h[i].w != g.edges[i].w;
        printf("  CSR -> edge list on the GPU: %zu of %zu edges differ from the host build -> %s\n", bad, g.m,
               bad ? "MISMATCH" : "IDENTICAL");
        if (bad) ok = 1;
        free(h);
    }
    if (check) {
        unsigned long long kw;
        int kc;
        kruskal(g, &kw, &kc);
        ok = (kw == best.w && kc == best.cnt) ? 0 : 1;
        printf("  Kruskal: edges %d, weight %llu -> %s\n", kc, kw, ok ? "MISMATCH" : "OK");
    }
    printf("RESULT prd_ms=%.3f\n", best.ms);
    return ok;
}
