#ifndef UNION_FIND_H
#define UNION_FIND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DEFAULT_UF_TYPE int

#ifndef UF_TYPE
#define UF_TYPE DEFAULT_UF_TYPE
#endif

// Called once per find, before the walk: a counter can hook here
#ifndef UF_ON_FIND
#define UF_ON_FIND() ((void)0)
#endif

#ifndef UF_NULL_VALUE
#define UF_NULL_VALUE ((UF_TYPE) - 1)
#endif
/**
 *	In order to make the algorithm efficient, elements
 *	of the Trees need to be integers and indexed by an
 *	integer. If different types are required from application
 *	domain, use an outstanding mapping to bind your instances
 *	inside the uf (e.g. a hashmap T -> index).
 *
 *	Memory layout (single malloc, shadow header):
 *
 *	  [ uf_header_t | UF_TYPE parent[count] | UF_TYPE rank[count] ]
 *	                  ^-- pointer handed to the user (UF_TYPE*)
 *
 *	parent[i] == UF_NULL_VALUE means i is the root of its tree.
 *
 *	  UF_TYPE *uf = uf_create(n);
 *	  uf_union(uf, 1, 2);
 *	  if (uf_connected(uf, 1, 2)) ...
 *	  uf_free(uf);
 */
typedef struct
{
    size_t count; // number of elements
    size_t sets;  // number of disjoint trees, starts at count
} uf_header_t;

#define uf__hdr(uf) (((uf_header_t*)(void*)(uf)) - 1)
#define uf_create(count) ((UF_TYPE*)uf__create((count)))
#define uf_free(uf) (uf__free(uf__hdr(uf)))
#define uf_count(uf) (uf__hdr(uf)->count)
#define uf_sets(uf) (uf__hdr(uf)->sets)
#define uf_find(uf, u) (uf__find(uf__hdr(uf), (UF_TYPE)(u)))
// Root of u without path compression: only reads, safe while other threads read too
#define uf_root(uf, u) (uf__root(uf__hdr(uf), (UF_TYPE)(u)))
#define uf_is_root(uf, u) (uf__parent(uf__hdr(uf))[(u)] == UF_NULL_VALUE)
// Returns true if u and v were in different trees (i.e. a merge happened)
#define uf_union(uf, u, v) (uf__union(uf__hdr(uf), (UF_TYPE)(u), (UF_TYPE)(v)))
#define uf_connected(uf, u, v) (uf_find(uf, u) == uf_find(uf, v))

#ifndef UNION_FIND_IMPL
#define UNION_FIND_IMPL
#include <stdio.h>
#include <stdlib.h>

// The arrays are found from count, no pointers in the header
static inline UF_TYPE* uf__parent(uf_header_t* uf_header)
{
    return (UF_TYPE*)(uf_header + 1);
}

static inline UF_TYPE* uf__rank(uf_header_t* uf_header)
{
    return (UF_TYPE*)(uf_header + 1) + uf_header->count;
}

static inline void* uf__create(size_t count)
{
    uf_header_t* uf_header =
        (uf_header_t*)malloc(sizeof(uf_header_t) + (count * 2) * sizeof(UF_TYPE));
    if (uf_header == NULL)
    {
        return NULL;
    }
    uf_header->count = count;
    uf_header->sets  = count;

    UF_TYPE* parent = uf__parent(uf_header);
    UF_TYPE* rank   = uf__rank(uf_header);

    for (size_t i = 0; i < count; i++)
    {
        rank[i]   = 1;
        parent[i] = UF_NULL_VALUE;
    }

    return (void*)(uf_header + 1);
}

static inline void uf__free(uf_header_t* uf_head)
{
    // Single malloc with shadow header!
    free(uf_head);
}

// Walks parent[] up to the root of u, writing nothing
static inline UF_TYPE uf__root(uf_header_t* uf_header, UF_TYPE u)
{
    const UF_TYPE* parent = uf__parent(uf_header);

    while (parent[u] != UF_NULL_VALUE)
    {
        u = parent[u];
    }
    return u;
}

/*
 * Root of u, with path halving: one pass, every node visited is hooked to its
 * grandparent. With union by rank it keeps the O(alpha(n)) amortized bound
 * of full path compression (Tarjan, van Leeuwen 1984) without a second walk
 * of the path. When the grandparent is already the root it returns without
 * writing: the common case, the trees stay flat. The bounds check is
 * compiled only with -DDEBUG: it costs a branch on every call.
 */
static inline UF_TYPE uf__find(uf_header_t* uf_header, UF_TYPE u)
{
#ifdef DEBUG
    if ((size_t)u >= uf_header->count)
    {
        printf("Union find index out of range!");
        return UF_NULL_VALUE;
    }
#endif

    UF_ON_FIND();

    UF_TYPE* parent = uf__parent(uf_header);

    while (parent[u] != UF_NULL_VALUE)
    {
        const UF_TYPE up = parent[u];
        const UF_TYPE gp = parent[up];
        if (gp == UF_NULL_VALUE)
        {
            return up;
        }
        parent[u] = gp;
        u         = gp;
    }
    return u;
}

static inline bool uf__union(uf_header_t* uf_header, UF_TYPE u, UF_TYPE v)
{
    UF_TYPE root_u = uf__find(uf_header, u);
    UF_TYPE root_v = uf__find(uf_header, v);

    if (root_u == UF_NULL_VALUE || root_v == UF_NULL_VALUE || root_u == root_v)
    {
        return false;
    }

    UF_TYPE* parent = uf__parent(uf_header);
    UF_TYPE* rank   = uf__rank(uf_header);

    // Union by rank: the shorter tree is attached under the taller one
    if (rank[root_u] < rank[root_v])
    {
        parent[root_u] = root_v;
    }
    else if (rank[root_u] > rank[root_v])
    {
        parent[root_v] = root_u;
    }
    else
    {
        parent[root_v] = root_u;
        rank[root_u]++;
    }

    uf_header->sets--;
    return true;
}

#endif
#endif
