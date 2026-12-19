/*
 * Hubs whose neighbourhood is split into a known number of groups, for the
 * hub analysis of K-best (docs/paper on the branch mst-evaluation, Section "analysis"):
 *
 *   bin/gen_mst_hubs out.bin n group deg_in hubs gamma link [weights] [seed]
 *
 * n ordinary vertices in groups of `group` vertices, each a random graph of
 * average degree deg_in, plus one random edge per vertex to any other
 * vertex, so that the groups are linked by heavy bridges. `hubs` hubs each
 * get `gamma` groups of their own (no group has two hubs, so hubs * gamma
 * groups are needed) and connect to every vertex of them: a hub has degree
 * d = gamma * group, and its neighbourhood is gamma groups that nothing
 * lighter than the hub edges links together.
 * With link > 0 the groups of a hub are chained by `link` random edges
 * between consecutive groups: the neighbourhood becomes one connected
 * piece, through edges lighter than those of the hub.
 *
 * The hubs get the ids 0 .. hubs - 1, so with u < v the whole neighbourhood
 * of a hub is in its star; the other ids are shuffled.
 *
 * weights: j (default) Jaccard distance, as in the rest of the benchmark;
 *          u uniform in (0, 1], independent of the structure.
 */
#include "../bench/jaccard.h"
#include <math.h>

static uint64_t rng;

static uint64_t rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return rng;
}

static int rnd_int(int n)
{
    return (int)(rnd() % (uint64_t)n);
}

static double rnd_unit(void)
{
    return (double)((rnd() >> 11) + 1) * (1.0 / 9007199254740992.0);
}

int main(int argc, char** argv)
{
    if (argc < 8)
    {
        fprintf(stderr, "usage: %s out.bin n group deg_in hubs gamma link [j|u] [seed]\n", argv[0]);
        return 2;
    }
    const char*  out     = argv[1];
    const int    n_base  = atoi(argv[2]);
    const int    group   = atoi(argv[3]);
    const double deg_in  = atof(argv[4]);
    const int    hubs    = atoi(argv[5]);
    const int    gamma   = atoi(argv[6]);
    const int    link    = atoi(argv[7]);
    const char   weights = argc > 8 ? argv[8][0] : 'j';
    rng                  = argc > 9 ? strtoull(argv[9], NULL, 10) : 88172645463325252ULL;
    const int groups     = n_base / group;
    if (n_base < 2 || group < 2 || groups < 1 || hubs < 0 || gamma < 1 || gamma > groups ||
        link < 0 || (weights != 'j' && weights != 'u') || rng == 0 || (long)hubs * gamma > groups)
        return fprintf(stderr, "bad arguments\n"), 2;

    const int    n     = hubs + n_base;
    const size_t m_in  = (size_t)((double)n_base * deg_in / 2);
    const size_t m_cap = m_in + (size_t)n_base + (size_t)hubs * (size_t)gamma * ((size_t)group + (size_t)link) + 1;
    GraphEdge*   raw   = malloc(sizeof(GraphEdge) * m_cap);
    int*         perm  = malloc(sizeof(int) * (size_t)n_base);
    int*         pick  = malloc(sizeof(int) * (size_t)groups);
    if (!raw || !perm || !pick)
        return fprintf(stderr, "out of memory\n"), 1;

    // ordinary vertex i of the generator gets the id hubs + perm[i]: groups are
    // runs of i, not of ids
    for (int i = 0; i < n_base; i++)
        perm[i] = i;
    for (int i = n_base - 1; i > 0; i--)
    {
        int j = rnd_int(i + 1), t = perm[i];
        perm[i] = perm[j], perm[j] = t;
    }
#define ID(i) (hubs + perm[(i)])

    size_t m = 0;
    // inside the groups (the last group takes the remainder)
    for (size_t k = 0; k < m_in; k++)
    {
        int i = rnd_int(groups * group), g = i / group;
        int lo = g * group, hi = g == groups - 1 ? n_base : lo + group;
        int j = lo + rnd_int(hi - lo);
        if (i != j)
            raw[m++] = (GraphEdge){ID(i), ID(j), 1.0};
    }
    // one bridge per vertex, anywhere
    for (int i = 0; i < n_base; i++)
    {
        int j = rnd_int(n_base);
        if (i != j)
            raw[m++] = (GraphEdge){ID(i), ID(j), 1.0};
    }
    // the groups in random order: hub h owns pick[h * gamma .. (h + 1) * gamma)
    for (int g = 0; g < groups; g++)
        pick[g] = g;
    for (int g = groups - 1; g > 0; g--)
    {
        int j = rnd_int(g + 1), t = pick[g];
        pick[g] = pick[j], pick[j] = t;
    }
    // the hubs: every vertex of their groups; then the chain between the groups
    for (int h = 0; h < hubs; h++)
    {
        const int* own = pick + (size_t)h * gamma;
        for (int t = 0; t < gamma; t++)
        {
            int lo = own[t] * group, hi = own[t] == groups - 1 ? n_base : lo + group;
            for (int i = lo; i < hi; i++)
                raw[m++] = (GraphEdge){h, ID(i), 1.0};
        }
        for (int t = 1; t < gamma; t++)
            for (int l = 0; l < link; l++)
            {
                int a = own[t - 1] * group + rnd_int(group), b = own[t] * group + rnd_int(group);
                raw[m++] = (GraphEdge){ID(a), ID(b), 1.0};
            }
    }
    free(perm);
    free(pick);

    size_t     e;
    GraphEdge* w = jaccard_weights(n, raw, m, &e);
    free(raw);
    if (!w)
        return fprintf(stderr, "out of memory\n"), 1;
    if (weights == 'u')
        for (size_t i = 0; i < e; i++)
            w[i].w = rnd_unit();
    if (bin_write(out, n, w, e) != 0)
        return fprintf(stderr, "write failed\n"), 1;
    printf("%s: n = %d, m = %zu, avg degree %.1f, hub degree %d\n", out, n, e, 2.0 * (double)e / n,
           gamma * group);
    free(w);
    return 0;
}
