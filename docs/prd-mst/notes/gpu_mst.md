# GPU MST/MSF algorithms and edge filtering: how new is PRD-MST?

Context: PRD-MST samples 256 active edge weights each round. It picks a pivot p so that about c·n edges (c≈1.5) are light (w<=p). It computes ONLY the connected components (CC) of the light subgraph (atomic hooking plus path compression), deletes every heavy edge whose endpoints share a light CC, and keeps the light edges active. After 2-3 rounds a Borůvka pass finishes on the survivors. Edges are a compacted COO list; there is no CSR and no contraction.

Method note: "VERIFIED" means I read the text myself, either in the paper PDF (extracted locally from the copy at the URL) or in the source code. Snippet-level items come from search-result summaries and are marked as such.

## Q1. ECL-MST (Fallin, Gonzalez, Seo, Burtscher, SC'23): how its edge filtering works

### Takeaway
ECL-MST does one filtering step, and only when the CSR average degree is at least 4 (that is, m/n >= 2 undirected). It samples 20 edge weights and picks a threshold so that about 3·n CSR entries are light. Because CSR stores both directions, that is about 1.5·n undirected edges, the same as PRD-MST's c=1.5 (my deduction). Phase 1 computes the full MSF of the light edges with its Borůvka/Kruskal hybrid. A single filter pass then drops heavy edges whose endpoints share a component. Phase 2 runs the same MSF loop on the surviving heavy edges. There is no resampling, no second filter round, and no connectivity-only step.

### Cited Findings (VERIFIED in paper text and source)
- Paper §3.2: "Since there is still overhead associated with filtering, we perform only a single filtering step. Specifically, we randomly sample 20 edge weights to estimate the largest weight [w] of the k·|V| lightest edges in the graph. Then, we process the edges with a weight under [w] in the first phase, filter the remaining edges, and process the edges that were not filtered out, if any, in the second phase. Values between 2 and 4 seem to work well for k ... We use k=4 in our code, i.e., no filtering occurs for graphs with an average degree below 4." (symbols restored from the garbled PDF extraction) — [ECL-MST paper PDF](https://userweb.cs.txstate.edu/~mb92/papers/sc23b.pdf)
- Paper §5.4: "we sample 20 random edges to compute the filter threshold. We aim for 3 times the number of edges in the final tree." It also says the chosen threshold "rarely chooses an edge weight that yields more than double or less than half as many edges being filtered than we intended". Figure 7 caption: "Relative distance from the target filtering threshold of 3 times the number of vertices in the MST". — [paper](https://userweb.cs.txstate.edu/~mb92/papers/sc23b.pdf)
- Source code `ECL-MST_10.cu` (`main`):
  - `const int avg_deg = g.edges / g.nodes;` and `if (avg_deg >= 4) { // use filtered code if average degree is at least 4`
  - `const int num_samples = std::min(g.edges, 20);` with the sample `sorted_weights[i] = g.eweight[(hash(i) % g.edges)];`, then `std::sort`
  - `// get threshold for 300% of g.nodes` / `const int threshold = sorted_weights[std::min(19, (int)(3.0 * g.nodes * num_samples / g.edges))];`
  - dispatch: `gpuMST<true>(g, threshold)` vs `gpuMST<false>(g, INT_MAX)`
  - [source (GitHub raw)](https://raw.githubusercontent.com/burtscher/ECL-MST/main/source/ECL-MST_10.cu); repo: [github.com/burtscher/ECL-MST](https://github.com/burtscher/ECL-MST)
- Kernel `initWL<first>` keeps edges with `if (first ? (wei <= threshold) : (wei > threshold))`. The push is guarded by `if (first || (arep != brep))`, so in the second (heavy) pass an edge enters the worklist only if its endpoint representatives differ. Worklist entries are `int4{arep, brep, wei, j} // <from node, to node, weight, edge index>`. — [source](https://raw.githubusercontent.com/burtscher/ECL-MST/main/source/ECL-MST_10.cu)
- Host loop, per phase: `while (wlsize > 0)` runs kernel1 (find representatives, keep crossing edges, `atomicMin` of the per-component lightest edge), kernel2 (add the edge to the MST if it is the minimum for an endpoint component, then union), and kernel3 (reset minv). Phase 2 runs `initWL<false>` and then the same loop. — [source](https://raw.githubusercontent.com/burtscher/ECL-MST/main/source/ECL-MST_10.cu)
- Algorithm family (paper §3.1): they parallelized Kruskal and found it "converged to that of Borůvka's algorithm". It uses disjoint sets with no graph contraction, and atomicMin on 64-bit (weight|edgeID) values implements deterministic reservations. The authors say the parallelization "is identical to that of PBBS". Edge sorting is eliminated. — [paper](https://userweb.cs.txstate.edu/~mb92/papers/sc23b.pdf)
- Other design points (paper §3.2): lock-free design, with atomicCAS for union. "Implicit path compression" stores find() results in the worklist; the paper says "we obtained the best performance by not including any explicit path compression". It processes only one direction of each CSR edge pair, assigns a thread per low-degree vertex and a warp per high-degree vertex, and uses double worklists. Input is CSR. — [paper](https://userweb.cs.txstate.edu/~mb92/papers/sc23b.pdf)
- Ablation (§5.3, System 2, MST inputs, geometric mean): removing filtering ("No Filter") "adds 30%" runtime. All optimizations together make ECL-MST "over 8x faster". — [paper](https://userweb.cs.txstate.edu/~mb92/papers/sc23b.pdf)
- Profiling (§5.1): the initialization kernel takes about 40% of total runtime because it reads the CSR graph directly. "The initialization kernel is launched twice if filtering is used". — [paper](https://userweb.cs.txstate.edu/~mb92/papers/sc23b.pdf)
- Headline performance on System 2: geometric mean on MSF inputs is 12.7x faster than cuGraph and 27.1x faster than PBBS; on MST inputs it is 4.5x faster than the fastest GPU code (Jucele) and 44x faster than PBBS. Throughput is a geometric mean of 2.54 billion edges/s, and it is "faster on all tested inputs". Throughput "significantly correlate[s] with the average degree". — [paper](https://userweb.cs.txstate.edu/~mb92/papers/sc23b.pdf); 4.6x (Titan V) and 4.5x (RTX 3080 Ti) over the next fastest code — [SC23 proceedings page](https://sc23.supercomputing.org/proceedings/tech_paper/tech_paper_pages/pap489.html)

### Inferences
- **The light-set size matches PRD-MST's c=1.5.** g.edges counts CSR (directed) entries, which is 2m. The worklists are sized g.edges/2, which supports this. The index 3·n·20/g.edges therefore picks the quantile 3n/(2m), which leaves about 1.5·n undirected light edges. The filter trigger `g.edges/g.nodes >= 4` means m/n >= 2 undirected. My deduction, not stated in the paper. Note that the paper text is inconsistent with itself and with the code: §3.2 says "k=4" (the degree cut-off), while §5.4 and the code use 3 for the threshold.
- **What happens to light and heavy edges differs from PRD-MST.**
  - ECL-MST computes the **full MSF of the light edges** before filtering. Light edges are consumed (each becomes an MST edge or is discarded as a cycle edge) and are never re-examined.
  - Heavy edges are removed only if they fall inside one component of that light MSF. Mathematically, the set of heavy edges deleted is exactly the same as PRD-MST's first round, because the components of MSF(light) equal CC(light).
  - The difference is the work done on the light part: PRD-MST skips selecting MSF edges there and keeps the light edges for later.
  - ECL-MST also has one round only, a 20-edge sample, and CSR input (its CSR init kernel costs about 40% of runtime). PRD-MST does 2-3 resampled rounds over compacted COO.
- PRD-MST's 1.6-9x win on dense graphs (m/n >= 16) is plausibly explained by several factors (unmeasured hypotheses):
  - CC-only light processing (no atomicMin reservations and no minv reset kernels),
  - repeated filtering, which removes more heavy edges before the finisher (ECL deliberately filters "only a single" time because of overhead),
  - avoiding the CSR scan.
  The GTX 750 (Maxwell, sm_50) also differs from ECL's tuning targets (Titan V, RTX 3080 Ti; `-arch=sm_70`), so part of the gap may be architecture-specific.

### Gaps
- I did not read ECL-MST's Algorithms 1 and 2 pseudocode line by line; the PDF math was garbled. Code behaviour was confirmed through the source quotes above.
- I did not check whether a later ECL-MST version (newer than v1.0 / `_10.cu`) changes the filter.

## Q2. Other GPU MST work: family, filtering, data structures, performance

### Takeaway
Every GPU MST I could verify is Borůvka-based, Prim-based (PMA), or Kruskal-based (Rostrup). Among those I could check, ECL-MST is the only one that filters by a weight threshold (Jucele/EPMST, Rostrup and Mariano are unchecked; see Gaps). The threshold-plus-CC-filter idea with a ~1.5n light prefix is well established on the CPU (Filter-Kruskal, PBBS, GBBS), but in all those codes the light prefix gets a full MSF.

### Cited Findings
**Vineet, Harish, Patidar, Narayanan 2009 (HPG)** (snippet-level only; the PDF fetch returned 403)
- Recursive Borůvka built from scan, segmented scan and split primitives, with graph contraction. The search summary says it processes a 5M-vertex, 30M-edge graph in under a second, 30-50x faster than CPU. — [search result PDF link](https://bilbo.iut-bm.univ-fcomte.fr/and/gitweb/these_gilles.git/blob_plain/HEAD:/DOCS/graph-Vibhav09Fast.pdf) (NOT verified in full text)
- Nobari et al. call it "the current state of the art for GPU-based MSF computation" as of 2012. — [Nobari PDF](https://cs.au.dk/~karras/ppo143-nobari.pdf) (VERIFIED)

**Nobari, Cao, Karras, Bressan, PMA (PPoPP 2012)** (VERIFIED in PDF text)
- "a novel Parallel MSF Algorithm (PMA) ... which adapts Prim's algorithm". Each thread grows a subtree up to a maximum size κ, and the subtrees are then unified: "If κ=2, PMA behaves like Vineet, while if κ=|V|, PMA degenerates to Prim's algorithm running sequentially".
- Unification uses distance doubling, "inspired from the merging algorithm of Vineet et al.". After contraction it removes parallel edges, which "significantly improves the performance". There is no weight-threshold filtering.
- On real graphs, "PMA is faster, up to 2 times" than Vineet.
- The paper names the cycle property and Reverse-Delete in its background but does not use them.
- [PDF](https://cs.au.dk/~karras/ppo143-nobari.pdf)

**Rostrup, Srivastava, Singhal (GPUScA 2011 / IJCSE 2013)** (abstract-level only)
- Data-parallel Kruskal on the GPU (sorted edges). It handles graphs "4X larger and up to 10X faster" than the GPU Borůvka of the time, and is compared with multi-core Filter-Kruskal on a CPU. — [Inderscience abstract](https://www.inderscience.com/offer.php?id=52115); reimplementation: [jiachengpan/cudaMST](https://github.com/jiachengpan/cudaMST). I could not verify whether it filters edges; the full text is paywalled.

**Jucele / Vasconcellos et al. (GPU code "Jucele GPU" in ECL-MST)** (VERIFIED via the ECL paper's description)
- "based on Borůvka's algorithm with a modified stopping condition to generate an MST instead of an MSF ... vertex-centric, data-driven ... a kernel to find the lightest edge of a vertex and another kernel to mark it. They then contract the graph and recalculate the connected components." It was the fastest prior GPU MST code; ECL-MST beats it by 4.5x. — [ECL paper](https://userweb.cs.txstate.edu/~mb92/papers/sc23b.pdf)
- A search summary says a Vasconcellos/Dehne paper compares against "EPMST (Edge Pruned MST)", which itself beat Filter-Kruskal. — [Dehne papers 1-78](https://people.scs.carleton.ca/~dehne/papers/1-78.pdf) (NOT verified; I did not read the PDF, so how EPMST prunes edges is unknown)

**Sousa / UMinho GPU (da Silva Sousa, Mariano, Proença et al.)** (VERIFIED via the ECL paper)
- Borůvka, "vertex-centric and data-driven", with mirrored-edge removal and color propagation into supervertices. It "builds a new edge array for the contracted graph". There is no weight filter. Pai and Pingali listed it as the fastest code at the time. — [ECL paper](https://userweb.cs.txstate.edu/~mb92/papers/sc23b.pdf)

**Gunrock MST** (VERIFIED via the ECL paper)
- "vertex-centric topology-driven ... relies on the input having only a single connected component ... cannot generate an MSF". — [ECL paper](https://userweb.cs.txstate.edu/~mb92/papers/sc23b.pdf)

**RAPIDS cuGraph minimum_spanning_tree** (VERIFIED via the ECL paper)
- Uses RAFT; "uses color propagation and supervertices to implement Borůvka's algorithm ... vertex-centric, topology-driven". ECL-MST is 12.7x faster on MSF inputs. — [ECL paper](https://userweb.cs.txstate.edu/~mb92/papers/sc23b.pdf)

**CPU baselines with the same filtering idea** (relevant prior art for the filter itself)
- **Filter-Kruskal (Osipov, Sanders, Singler 2009):** removes cycle-forming edges from unsorted chunks before sorting them. ECL-MST "incorporates this idea". — [ECL paper related work](https://userweb.cs.txstate.edu/~mb92/papers/sc23b.pdf)
- **PBBS MST:** sorts the smallest sampled chunk of edges. "If the MST is not complete, PBBS filters all cyclic edges out of the remaining chunk before processing it." — [ECL paper](https://userweb.cs.txstate.edu/~mb92/papers/sc23b.pdf)
- **GBBS MSF (Dhulipala, Blelloch, Shun):** source quotes:
  - `split_idx = std::min((3 * n) / 2, (size_t)GA.m)` (`// find a prefix of lowest-weight edges`), with an approximate splitter from a 2000-edge sample;
  - the light prefix goes to `Boruvka(...)`, i.e. a **full MSF**;
  - heavy edges with `parents[src] == parents[ngh]` are packed out (`// pack out all edges in the graph that are shortcut by the added edges`);
  - `n_filter_steps = 5`, then all remaining edges go to Borůvka.
  - [GBBS source](https://raw.githubusercontent.com/ParAlg/gbbs/master/benchmarks/MinimumSpanningForest/Boruvka/MinimumSpanningForest.h); paper: [arXiv 1805.05208](https://arxiv.org/pdf/1805.05208). The search summary says most edges are removed after 3-4 filter steps; I did not read that in the paper text.
- **Karger-Klein-Tarjan (theory, randomized):** computes the MSF F of a random sample and discards F-heavy edges with linear-time MST verification, which uses path-maximum and is stronger than same-component. — [KKT paper](https://www.cs.cmu.edu/~guyb/paralg/papers/KargerKleinTarjan95.pdf). I found no GPU implementation.

### Inferences
- PRD-MST's pivot size, 1.5·n light edges, matches GBBS's `(3*n)/2` exactly and ECL-MST's effective ~1.5n. The **threshold choice is not new**.
- The **cycle-property filter "heavy edge inside a light component, so delete it" is not new**. Filter-Kruskal, PBBS, GBBS and ECL-MST all use it.
- What I found no precedent for, on GPU or CPU:
  - (a) Computing **only connectivity** (CC via hooking plus compression) of the light subgraph instead of its MSF, and **keeping the light edges active** so the finisher resolves them later. Every filter-based code I checked commits the light prefix's MSF before filtering.
  - (b) **Multiple resampled filter rounds on the GPU** (ECL-MST does exactly one; GBBS does up to 5, but on CPU and with MSF).
  - (c) COO with no CSR and no contraction.
  I would phrase (a) as a "connectivity-only variant of filter-Borůvka / Filter-Kruskal on GPU", a reverse-delete/cycle-property formulation, not as a new filtering principle.
- Caveat on (a): it is a modest algorithmic twist. Since MSF(light) and CC(light) induce the same partition, the filter's pruning power is identical per round. The gain is only in cost per round, and in allowing several cheap rounds.
- Losing to its own Borůvka finisher on sparse graphs (m/n 1-4) fits ECL-MST's own design choice: it disables filtering below CSR degree 4 (m/n < 2), because with ~1.5n light edges out of ≤4n there is little to prune.

### Gaps
- **Garg et al. LLP-Borůvka GPU:** I only found Garg's sequential companion code ([Boruvka.llp.txt](https://users.ece.utexas.edu/~garg/publicCompanion/code/ch8/Boruvka.llp.txt)) and no GPU LLP MST paper. Unverified.
- **Arefin et al. "Filter-Kruskal on GPU":** not found in searches. No GPU Filter-Kruskal implementation was found at all.
- **Mariano et al.:** not separately located beyond the UMinho code described in the ECL paper.
- **Vineet 2009 full text and Rostrup full text:** not read (403 error and paywall respectively).
- **EPMST pruning rule:** unknown.
- **GPU MST work from 2024-2026** (after ECL-MST): searches surfaced none with threshold filtering, but coverage is not exhaustive. I did not search Euclidean-MST / single-linkage GPU papers (PANDORA, cuSLINK, the arXiv 2207.00514 single-tree EMST), which target geometric MST and were out of scope.
- **The "connectivity-only light subgraph" claim** comes from searches that found nothing. It is absence of evidence, not proof of novelty.
