/*
 * Writes sparse weighted test graphs in the ECLgraph binary format (.egr),
 * the input of both ECL-MST and cuda/prd_mst.cu:
 *
 *   int nodes, int edges, int nindex[nodes + 1], int nlist[edges], int eweight[edges]
 *
 * edges counts both directions of every undirected edge (CSR, symmetric,
 * no self loops, no duplicates). Weights are random ints in [1, 2^30).
 *
 *   gen_egr out.egr grid2d W H [seed]        W x H 4-neighbour mesh
 *   gen_egr out.egr grid3d X Y Z [seed]      X x Y x Z 6-neighbour mesh
 *   gen_egr out.egr rgg N DEG [seed]         random geometric graph in the unit
 *                                            square, radius set for average degree DEG
 *   gen_egr out.egr road W H KEEP [seed]     grid2d with a fraction KEEP of the
 *                                            edges kept: sparse, road-like (deg ~ 4*KEEP)
 *   gen_egr out.egr er N DEG [seed]          uniform random graph (no locality), average degree DEG
 *   gen_egr out.egr bin FILE.bin             converts an MST-suite .bin (tools/snap_to_bin, gen_mst_bin):
 *                                            double weights in [0, 1] mapped monotonically to ints
 *   gen_egr out.egr dot FILE.dot             converts `a -- b [label="w"]` lines
 *   gen_egr out.egr rmat SCALE EF [seed]     R-MAT (Graph500 a,b,c = .57,.19,.19): 2^SCALE vertices,
 *                                            EF * 2^SCALE edges drawn (fewer after duplicates),
 *                                            vertex ids randomly permuted
 *   gen_egr out.egr dimacs FILE.gr           DIMACS shortest-path format (`a u v w`, 1-based),
 *                                            e.g. the 9th DIMACS challenge road networks; - = stdin
 *   gen_egr out.egr pairs FILE [seed]        plain `u v` lines (SNAP, headerless MatrixMarket), random
 *                                            uniform weights, ids kept (n = max id + 1); - = stdin
 *   gen_egr out.egr egr IN.egr [keep|random] [seed]
 *                                            rewrites an ECLgraph .egr (e.g. the ECL-MST inputs from
 *                                            cs.txstate.edu/~burtscher/research/ECLgraph): its weights are
 *                                            kept (clamped to [1, 2^30)) when it has them and "random" is
 *                                            not given, otherwise random uniform; self loops and duplicates
 *                                            dropped, back edges added (the input of ECL-MST and PRD-MST alike)
 *   gen_egr FILE.egr stats                   degree statistics of an existing .egr
 *
 * Build: gcc -O2 -o bin/gen_egr tools/gen_egr.c -lm
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { int u, v, w; } Edge;

static Edge *E;
static size_t m, cap;
static uint64_t rng = 88172645463325252ull;

static uint64_t next_rand(void) {
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return rng;
}
static int rand_w(void) { return 1 + (int)(next_rand() % ((1u << 30) - 1)); }
static double rand_unit(void) { return (next_rand() >> 11) * (1.0 / 9007199254740992.0); }

static void add(int u, int v, int w) {
    if (u == v) return;
    if (m == cap) {
        cap = cap ? cap * 2 : 1 << 20;
        E = realloc(E, cap * sizeof *E);
        if (!E) { fprintf(stderr, "out of memory\n"); exit(1); }
    }
    if (u > v) { int t = u; u = v; v = t; }
    E[m++] = (Edge){u, v, w};
}

static int cmp_uv(const void *a, const void *b) {
    const Edge *x = a, *y = b;
    if (x->u != y->u) return x->u < y->u ? -1 : 1;
    if (x->v != y->v) return x->v < y->v ? -1 : 1;
    return 0;
}

static void write_egr(const char *path, int n) {
    // drop duplicates (keep the first weight)
    qsort(E, m, sizeof *E, cmp_uv);
    size_t k = 0;
    for (size_t i = 0; i < m; i++)
        if (k == 0 || E[i].u != E[k - 1].u || E[i].v != E[k - 1].v) E[k++] = E[i];
    m = k;
    if (2 * m > 0x7fffffff) { fprintf(stderr, "too many edges for int CSR\n"); exit(1); }

    int *idx = calloc((size_t)n + 1, sizeof *idx);
    int *list = malloc(2 * m * sizeof *list);
    int *wt = malloc(2 * m * sizeof *wt);
    int *pos = malloc((size_t)n * sizeof *pos);
    for (size_t i = 0; i < m; i++) { idx[E[i].u + 1]++; idx[E[i].v + 1]++; }
    for (int i = 0; i < n; i++) idx[i + 1] += idx[i];
    memcpy(pos, idx, (size_t)n * sizeof *pos);
    // E is sorted by (u, v): filling in this order keeps every adjacency list sorted
    // for the lower neighbours first, then the higher ones
    for (size_t i = 0; i < m; i++) { int p = pos[E[i].v]++; list[p] = E[i].u; wt[p] = E[i].w; }
    for (size_t i = 0; i < m; i++) { int p = pos[E[i].u]++; list[p] = E[i].v; wt[p] = E[i].w; }

    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    int edges = (int)(2 * m);
    fwrite(&n, sizeof n, 1, f);
    fwrite(&edges, sizeof edges, 1, f);
    fwrite(idx, sizeof *idx, (size_t)n + 1, f);
    fwrite(list, sizeof *list, 2 * m, f);
    fwrite(wt, sizeof *wt, 2 * m, f);
    fclose(f);
    printf("%s: n %d, m %zu undirected (avg degree %.2f)\n", path, n, m, 2.0 * m / n);
    free(idx); free(list); free(wt); free(pos);
}

static void gen_grid2d(int W, int H, double keep) {
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int id = y * W + x;
            if (x + 1 < W && rand_unit() < keep) add(id, id + 1, rand_w());
            if (y + 1 < H && rand_unit() < keep) add(id, id + W, rand_w());
        }
}

static void gen_grid3d(int X, int Y, int Z) {
    for (int z = 0; z < Z; z++)
        for (int y = 0; y < Y; y++)
            for (int x = 0; x < X; x++) {
                int id = (z * Y + y) * X + x;
                if (x + 1 < X) add(id, id + 1, rand_w());
                if (y + 1 < Y) add(id, id + X, rand_w());
                if (z + 1 < Z) add(id, id + X * Y, rand_w());
            }
}

// points sorted into cells of side r; each point checks its own and the 8 neighbouring cells
static void gen_rgg(int n, double deg) {
    double r = sqrt(deg / (M_PI * n));
    int g = (int)(1.0 / r);
    if (g < 1) g = 1;
    double *px = malloc(n * sizeof *px), *py = malloc(n * sizeof *py);
    int *cell = malloc(n * sizeof *cell), *start = calloc((size_t)g * g + 1, sizeof *start);
    int *order = malloc(n * sizeof *order);
    // vertex ids follow the cells, so neighbours get close ids (as in a real mesh/road file)
    double *tx = malloc(n * sizeof *tx), *ty = malloc(n * sizeof *ty);
    for (int i = 0; i < n; i++) {
        tx[i] = rand_unit(); ty[i] = rand_unit();
        int cx = (int)(tx[i] * g), cy = (int)(ty[i] * g);
        if (cx >= g) cx = g - 1;
        if (cy >= g) cy = g - 1;
        cell[i] = cy * g + cx;
        start[cell[i] + 1]++;
    }
    for (int c = 0; c < g * g; c++) start[c + 1] += start[c];
    int *fill = malloc((size_t)g * g * sizeof *fill);
    memcpy(fill, start, (size_t)g * g * sizeof *fill);
    for (int i = 0; i < n; i++) order[fill[cell[i]]++] = i;
    for (int k = 0; k < n; k++) { px[k] = tx[order[k]]; py[k] = ty[order[k]]; }
    free(tx); free(ty); free(fill); free(order); free(cell);

    double r2 = r * r;
    for (int cy = 0; cy < g; cy++)
        for (int cx = 0; cx < g; cx++) {
            int c = cy * g + cx;
            for (int i = start[c]; i < start[c + 1]; i++)
                for (int dy = 0; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        if (dy == 0 && dx < 0) continue;
                        int nx = cx + dx, ny = cy + dy;
                        if (nx < 0 || nx >= g || ny >= g) continue;
                        int d = ny * g + nx;
                        for (int j = (d == c ? i + 1 : start[d]); j < start[d + 1]; j++) {
                            double ex = px[i] - px[j], ey = py[i] - py[j];
                            if (ex * ex + ey * ey <= r2) add(i, j, rand_w());
                        }
                    }
        }
    free(px); free(py); free(start);
}

static void gen_er(int n, double deg) {
    size_t target = (size_t)(deg * n / 2);
    for (size_t i = 0; i < target; i++) {
        int a = (int)(next_rand() % (uint64_t)n), b = (int)(next_rand() % (uint64_t)n);
        add(a, b, rand_w());
    }
}

// "MSTB", int n, uint64 m, then m x {int u, v; double w} (the GraphEdge of include/Graph.h)
static int gen_bin(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    char magic[4];
    int n;
    uint64_t mm;
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "MSTB", 4) || fread(&n, 4, 1, f) != 1 || fread(&mm, 8, 1, f) != 1) {
        fprintf(stderr, "%s: not an MSTB file\n", path);
        exit(1);
    }
    struct { int u, v; double w; } e;
    for (uint64_t i = 0; i < mm; i++) {
        if (fread(&e, sizeof e, 1, f) != 1) { fprintf(stderr, "%s: truncated\n", path); exit(1); }
        double w = e.w < 0 ? 0 : e.w > 1 ? 1 : e.w;
        add(e.u, e.v, 1 + (int)(w * ((1 << 30) - 2)));
    }
    fclose(f);
    return n;
}

static int gen_rmat(int scale, double ef) {
    const double a = 0.57, b = 0.19, c = 0.19;
    int n = 1 << scale;
    int *perm = malloc((size_t)n * sizeof *perm);
    for (int i = 0; i < n; i++) perm[i] = i;
    for (int i = n - 1; i > 0; i--) {
        int j = (int)(next_rand() % (uint64_t)(i + 1));
        int t = perm[i]; perm[i] = perm[j]; perm[j] = t;
    }
    size_t target = (size_t)(ef * n);
    for (size_t i = 0; i < target; i++) {
        int u = 0, v = 0;
        for (int bit = scale - 1; bit >= 0; bit--) {
            double r = rand_unit();
            if (r < a) {
            } else if (r < a + b) {
                v |= 1 << bit;
            } else if (r < a + b + c) {
                u |= 1 << bit;
            } else {
                u |= 1 << bit;
                v |= 1 << bit;
            }
        }
        add(perm[u], perm[v], rand_w());
    }
    free(perm);
    return n;
}

static int gen_dimacs(const char *path) {
    FILE *f = strcmp(path, "-") ? fopen(path, "r") : stdin;
    if (!f) { perror(path); exit(1); }
    char line[256];
    int n = 0;
    while (fgets(line, sizeof line, f)) {
        long u, v, w;
        if (line[0] == 'p') {
            char kind[16];
            long nn, mm;
            if (sscanf(line, "p %15s %ld %ld", kind, &nn, &mm) == 3) n = (int)nn;
        } else if (line[0] == 'a' && sscanf(line, "a %ld %ld %ld", &u, &v, &w) == 3) {
            if (w < 1) w = 1;
            if (w >= (1l << 30)) w = (1l << 30) - 1;
            add((int)(u - 1), (int)(v - 1), (int)w);  // both arcs present: write_egr keeps one
        }
    }
    if (f != stdin) fclose(f);
    return n;
}

// plain "u v" lines (SNAP, or MatrixMarket without its header), random uniform weights;
// ids are kept as they are, n = largest id + 1 (unused ids are isolated vertices)
static int gen_pairs(const char *path) {
    FILE *f = strcmp(path, "-") ? fopen(path, "r") : stdin;
    if (!f) { perror(path); exit(1); }
    char line[256];
    long maxid = -1;
    while (fgets(line, sizeof line, f)) {
        long u, v;
        if (line[0] == '#' || line[0] == '%') continue;
        if (sscanf(line, "%ld %ld", &u, &v) != 2 || u < 0 || v < 0 || u > 0x7ffffffe || v > 0x7ffffffe) continue;
        add((int)u, (int)v, rand_w());
        if (u > maxid) maxid = u;
        if (v > maxid) maxid = v;
    }
    if (f != stdin) fclose(f);
    return (int)(maxid + 1);
}

// an ECLgraph .egr, with or without its weight array (told apart by the file size)
static int gen_from_egr(const char *path, int force_random) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    int n, dm;
    if (fread(&n, 4, 1, f) != 1 || fread(&dm, 4, 1, f) != 1 || n < 0 || dm < 0) { fprintf(stderr, "%s: bad header\n", path); exit(1); }
    fseek(f, 0, SEEK_END);
    long long size = ftell(f), base = 8 + 4ll * ((long long)n + 1) + 4ll * dm;
    fseek(f, 8, SEEK_SET);
    if (size < base) { fprintf(stderr, "%s: truncated\n", path); exit(1); }
    int has_w = size >= base + 4ll * dm;
    int *idx = malloc(((size_t)n + 1) * sizeof *idx), *lst = malloc((size_t)dm * sizeof *lst);
    int *wt = has_w ? malloc((size_t)dm * sizeof *wt) : NULL;
    if (fread(idx, 4, (size_t)n + 1, f) != (size_t)n + 1 || fread(lst, 4, (size_t)dm, f) != (size_t)dm ||
        (has_w && fread(wt, 4, (size_t)dm, f) != (size_t)dm)) { fprintf(stderr, "%s: truncated\n", path); exit(1); }
    fclose(f);
    int keep = has_w && !force_random;
    fprintf(stderr, "%s: n %d, %d directed edges, weights %s\n", path, n, dm,
            keep ? "kept" : has_w ? "replaced by random ones" : "absent, random ones drawn");
    // every direction is added: write_egr drops the duplicates (first weight wins) and writes both
    // directions, so an input that is not symmetric comes out symmetric
    for (int u = 0; u < n; u++)
        for (int j = idx[u]; j < idx[u + 1]; j++) {
            int v = lst[j];
            if (v < 0 || v >= n) continue;
            int w;
            if (keep) {
                long long x = wt[j];
                w = (int)(x < 1 ? 1 : x >= (1ll << 30) ? (1ll << 30) - 1 : x);
            } else w = rand_w();
            add(u, v, w);
        }
    free(idx); free(lst); free(wt);
    return n;
}

static int cmp_int_desc(const void *a, const void *b) {
    int x = *(const int *)a, y = *(const int *)b;
    return (x < y) - (x > y);
}

// degree statistics: the skew that hurts vertex-centric scans (one thread or warp per vertex)
static void stats(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    int n, dm;
    if (fread(&n, 4, 1, f) != 1 || fread(&dm, 4, 1, f) != 1) { fprintf(stderr, "bad header\n"); exit(1); }
    int *idx = malloc(((size_t)n + 1) * sizeof *idx);
    if (fread(idx, 4, (size_t)n + 1, f) != (size_t)n + 1) { fprintf(stderr, "truncated\n"); exit(1); }
    fclose(f);
    int *deg = malloc((size_t)n * sizeof *deg);
    int isolated = 0, over1k = 0, over32k = 0;
    for (int i = 0; i < n; i++) {
        deg[i] = idx[i + 1] - idx[i];
        isolated += deg[i] == 0;
        over1k += deg[i] > 1024;
        over32k += deg[i] > 32768;
    }
    qsort(deg, n, sizeof *deg, cmp_int_desc);
    long long top = 0;
    int k = n / 100 ? n / 100 : 1;
    for (int i = 0; i < k; i++) top += deg[i];
    printf("%s: n %d, m %d, avg degree %.2f, max %d, p99 %d, p50 %d, top 1%% of vertices hold %.1f%% of the "
           "edge ends, deg > 1024: %d, deg > 32768: %d, isolated: %d\n",
           path, n, dm / 2, (double)dm / n, deg[0], deg[n / 100], deg[n / 2], 100.0 * top / dm, over1k, over32k,
           isolated);
    free(idx); free(deg);
}

static int gen_dot(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) { perror(path); exit(1); }
    char line[512];
    int maxid = -1;
    while (fgets(line, sizeof line, f)) {
        long a, b, w;
        if (sscanf(line, " %ld -- %ld [label=\"%ld\"]", &a, &b, &w) == 3) {
            if (w < 1) w = 1;
            if (w >= (1l << 30)) w = (1l << 30) - 1;
            add((int)a, (int)b, (int)w);
            if (a > maxid) maxid = (int)a;
            if (b > maxid) maxid = (int)b;
        }
    }
    fclose(f);
    return maxid + 1;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s out.egr grid2d W H | grid3d X Y Z | rgg N DEG | road W H KEEP | er N DEG | "
                        "rmat SCALE EF | bin FILE | dimacs FILE | dot FILE | egr IN.egr [keep|random] [seed];  %s FILE.egr stats\n",
                argv[0], argv[0]);
        return 1;
    }
    const char *out = argv[1], *kind = argv[2];
    int n;
    if (!strcmp(kind, "stats")) {
        stats(out);
        return 0;
    }
    if (!strcmp(kind, "rmat") && argc >= 5) {
        if (argc > 5) rng ^= strtoull(argv[5], 0, 10) * 0x9E3779B97F4A7C15ull;
        n = gen_rmat(atoi(argv[3]), atof(argv[4]));
    } else if (!strcmp(kind, "egr") && argc >= 4) {
        int force_random = argc > 4 && !strcmp(argv[4], "random");
        if (argc > 5) rng ^= strtoull(argv[5], 0, 10) * 0x9E3779B97F4A7C15ull;
        n = gen_from_egr(argv[3], force_random);
    } else if (!strcmp(kind, "dimacs") && argc >= 4) {
        n = gen_dimacs(argv[3]);
    } else if (!strcmp(kind, "pairs") && argc >= 4) {
        if (argc > 4) rng ^= strtoull(argv[4], 0, 10) * 0x9E3779B97F4A7C15ull;
        n = gen_pairs(argv[3]);
    } else if (!strcmp(kind, "grid2d") && argc >= 5) {
        if (argc > 5) rng ^= strtoull(argv[5], 0, 10) * 0x9E3779B97F4A7C15ull;
        int W = atoi(argv[3]), H = atoi(argv[4]);
        n = W * H;
        gen_grid2d(W, H, 1.0);
    } else if (!strcmp(kind, "grid3d") && argc >= 6) {
        if (argc > 6) rng ^= strtoull(argv[6], 0, 10) * 0x9E3779B97F4A7C15ull;
        int X = atoi(argv[3]), Y = atoi(argv[4]), Z = atoi(argv[5]);
        n = X * Y * Z;
        gen_grid3d(X, Y, Z);
    } else if (!strcmp(kind, "rgg") && argc >= 5) {
        if (argc > 5) rng ^= strtoull(argv[5], 0, 10) * 0x9E3779B97F4A7C15ull;
        n = atoi(argv[3]);
        gen_rgg(n, atof(argv[4]));
    } else if (!strcmp(kind, "road") && argc >= 6) {
        if (argc > 6) rng ^= strtoull(argv[6], 0, 10) * 0x9E3779B97F4A7C15ull;
        int W = atoi(argv[3]), H = atoi(argv[4]);
        n = W * H;
        gen_grid2d(W, H, atof(argv[5]));
    } else if (!strcmp(kind, "er") && argc >= 5) {
        if (argc > 5) rng ^= strtoull(argv[5], 0, 10) * 0x9E3779B97F4A7C15ull;
        n = atoi(argv[3]);
        gen_er(n, atof(argv[4]));
    } else if (!strcmp(kind, "bin") && argc >= 4) {
        n = gen_bin(argv[3]);
    } else if (!strcmp(kind, "dot") && argc >= 4) {
        n = gen_dot(argv[3]);
    } else {
        fprintf(stderr, "bad arguments\n");
        return 1;
    }
    write_egr(out, n);
    return 0;
}
