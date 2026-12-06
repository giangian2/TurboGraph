# PRD-MST: le idee algoritmiche, da dove vengono, pseudocodice e complessità

Questo documento raccoglie in un unico posto tutte le idee che compongono PRD-MST
(`cuda/prd_mst.cu`), una per una. Per ciascuna indica il lavoro che l'ha introdotta o
la usa già, dà lo pseudocodice di PRD-MST e degli algoritmi con cui lo confrontiamo
(ECL-MST, GBBS, Filter-Kruskal, KKT, la riduzione di Hegeman et al.) e mette a confronto
le complessità. Le differenze chiave con ECL-MST sono riassunte alla fine.

Le note di ricerca da cui parte sono in `docs/prd-mst/notes/` e in
`docs/prd-mst/Novità di PRD MST su GPU.md`. I risultati sperimentali sono in
`docs/prd-mst/risultati.md`. Qui le fonti sono state ricontrollate e completate
(EPMST, Kershenbaum–Van Slyke, Katriel–Sanders–Träff, ECL-CC, Jayanti–Tarjan).

Convenzioni: **[V]** = verificato sul testo o sul codice della fonte; **[S]** = solo da
fonte secondaria (Wikipedia, citazione in un altro paper, abstract); **[D]** = deduzione
nostra. Notazione: n vertici, m archi non orientati, Δ grado massimo, p pivot,
L = {e : w(e) ≤ p} (archi leggeri), H = {e : w(e) > p} (archi pesanti), α = inversa di Ackermann.

---

## 1. In una frase

PRD-MST elimina in blocco gli archi che non possono stare in nessun MST. A ogni round
sceglie un pivot p da un campione di pesi, calcola **solo le componenti connesse** del
sottografo leggero L e cancella ogni arco pesante con gli estremi nella stessa componente.
Gli archi leggeri **restano attivi**. Quando la potatura non rende più, un Borůvka su lista
di archi (il *finisher*) sceglie l'MST tra i sopravvissuti. Tutto lavora su una lista COO
compattata, senza CSR e senza contrazione del grafo.

Nessuno degli ingredienti presi da solo è nuovo. La combinazione su GPU non l'abbiamo
trovata in letteratura, ma questa è un'assenza di evidenza, non una prova di novità
(sezione 6).

---

## 2. Inventario delle idee e loro origine

| # | Componente di PRD-MST | Dove sta nel codice | Origine / lavori che la usano già |
|---|---|---|---|
| 1 | Regola di eliminazione: un arco pesante dentro una componente leggera chiude un ciclo di cui è il massimo, quindi non è in nessun MST | `k_prune` | Proprietà dei cicli ("red rule", Tarjan 1983 [S]); Reverse-Delete in Kruskal 1956 [S]; filtro di Kershenbaum–Van Slyke 1972 [V, citato in Vasconcellos et al. 2017]; Filter-Kruskal 2009 [V] |
| 2 | Partizione leggeri/pesanti attorno a un pivot, solo logica (nessuna copia) | test `e.z <= p` nei kernel | qKruskal (Brennan 1982) [S]; Camerini 1978 (mediana) [S]; Filter-Kruskal [V]; Filter-Borůvka [V]; GBBS, ECL-MST (con copia o worklist) [V] |
| 3 | Pivot come quantile di un campione casuale (256 pesi, bitonic sort in shared memory) | `k_pivot` | Selezione per campionamento (Floyd–Rivest 1975) [S]; GBBS 2000 campioni [V]; ECL-MST 20 campioni [V]; Filter-Borůvka mediana di un campione [V]; bitonic sort (Batcher 1968) |
| 4 | Dimensione del lato leggero ≈ c·n con c ≈ 1,5 (`-c`) | `qr = c·g^r·n/na` | PBBS 4n/3 [V]; GBBS 3n/2 [V]; ECL-MST ≈ 3n archi CSR ≈ 1,5n non orientati [V codice, D conversione]; argomento percolativo: Erdős–Rényi 1960, Frieze–Krivelevich–Martin 2004 usato da Afforest 2018 [V] |
| 5 | **Solo connettività del lato leggero**, niente MSF | `k_hook_light` + `k_compress` | Teoria MPC/Congested Clique: Hegeman et al. PODC'15, Andoni et al. FOCS'18, Nowicki STOC'21 [V]; Camerini 1978 [S]; Lattanzi et al. SPAA'11 (min-cut) [V]; Chazelle–Rubinfeld–Trevisan 2005 (stima del peso) [V]. Nessun codice pratico trovato |
| 6 | **Archi leggeri lasciati attivi**, risolti dal finisher | `k_prune` tiene ogni arco leggero | KKT 1995: il campione torna nella ricorsione [S]. Nei codici pratici (Filter-Kruskal, PBBS, GBBS, ECL-MST) il lato leggero viene sempre risolto e consumato [V] |
| 7 | Più round ricampionati, budget leggero che cresce (`-g`), stop adattivo (`-t`) | ciclo `for round` | GBBS fino a 5 passi di filtro [V]; Filter-Borůvka ricorsivo [V]; blocchi di n archi in Hegeman et al. [V]; ECL-MST ne fa **uno solo** [V] |
| 8 | Union-find concorrente: hook con CAS dalla radice maggiore alla minore, path halving, invariante `parent[x] ≤ x` | `rep`, `unite` | ECL-CC (Jaiganesh–Burtscher HPDC'18) [V codice]; hooking alla Shiloach–Vishkin 1982 [S]; union-find wait-free di Anderson–Woll 1991 [S]; analisi di Jayanti–Tarjan 2016/2021 [V abstract] |
| 9 | Coda per warp in shared memory: i lane con un arco leggero vengono raggruppati e uniti 32 alla volta | `k_hook_light` | Tecnica di compattazione locale nello stile delle code locali di Merrill et al. (BFS, PPoPP'12) e del warp-centric di Hong et al. (PPoPP'11) [S]. Non l'abbiamo trovata applicata all'hooking di un MST |
| 10 | Compressione totale dei puntatori prima della potatura (un solo load per estremo) | `k_compress` | "flatten" di ECL-CC [V codice]; pointer jumping (Wyllie 1979; Shiloach–Vishkin) [S] |
| 11 | Lista di archi COO `int4 (u,v,w,id)` compattata tra i round con append aggregato per warp; nessun CSR, nessuna contrazione | `warp_append`, `k_prune` | Elaborazione edge-centric (Soman et al. 2010 per le CC su GPU [S]; X-Stream, Roy et al. SOSP'13 [S]); stream compaction (Billeter et al. HPG'09 [S]); warp-aggregated atomics (Adinets, NVIDIA 2014) [S]. ECL-MST si dichiara edge-centric ma legge un CSR [V] |
| 12 | Finisher Borůvka su lista di archi: `atomicMin` su chiave 64 bit (peso, posizione), coppie mutue rotte dalla radice minore, rietichettatura degli archi alle radici, lista compatta delle radici vive | `k_fin_*`, `boruvka()` | Borůvka 1926; parallelo: Chung–Condon 1996, Bader–Cong 2006 [S]; GPU: Vineet et al. 2009 [V abstract]; chiave (peso, id) con atomicMin = reservations deterministiche di PBBS, usate anche da ECL-MST [V]; Borůvka su edge list di Zhou 2017 / GBBS [V] |
| 13 | Ablation `-m msf`: lato leggero risolto con il proprio MSF e rimosso | `k_split`, `k_filter` | È lo schema di GBBS (e, con un solo round, di ECL-MST) [V]. Serve solo per misurare il contributo di 5 e 6 |

### 2.1 Note sulle fonti nuove o ricontrollate

- **Kershenbaum & Van Slyke (ACM Annual Conference 1972)**: Vasconcellos et al. (WAMCA 2017)
  scrivono "We also used a filter idea similar as presented in [12]" citando questo lavoro. È il
  più antico "filtro" pratico per Kruskal che abbiamo trovato. Il testo originale non è stato letto [S].
- **EPMST** (Mamun & Rajasekaran, IEEE ISCC 2016, pp. 1047–1052). Era una lacuna delle note
  precedenti. Vasconcellos et al. 2017 lo descrivono così: "EPMST chooses a subset of edges using
  random sampling. It uses the idea of Kruskal's algorithm on the small subset of edges, and, if
  necessary, Prim's algorithm on a compacted graph" [V, testo di Vasconcellos et al.]. È
  **sequenziale**, risolve con Kruskal il campione e poi contrae. Non calcola la sola connettività
  e non è su GPU. Non minaccia quindi i punti 5, 6 e 11.
- **Vasconcellos, Cáceres, Mongelli, Song (WAMCA 2017)** è il codice "Jucele" del confronto di
  ECL-MST. È un MST su GPU basato su "strut" (simile a Borůvka) con compattazione. Il paper indica
  come lavoro futuro "a pruning approach to reduce the input set of edges" [V]. Non filtra per soglia.
- **Katriel, Sanders, Träff (ESA 2003)**, "A Practical Minimum Spanning Tree Algorithm Using the
  Cycle Property": campionamento alla KKT, MSF del campione e filtro degli archi F-pesanti
  con Jarník–Prim [S, abstract]. Anche qui il campione viene risolto con un MSF.
- **ECL-CC** (Jaiganesh & Burtscher, HPDC 2018): l'hook CAS della radice maggiore sulla minore, la
  `representative` con accorciamento del cammino e il `flatten` finale sono la base diretta di
  `rep`/`unite`/`k_compress` [V sul codice `ECL-CC_11.cpp`]. Va citato esplicitamente.
- **Jayanti & Tarjan** (PODC 2016; Distributed Computing 2021): per l'union-find concorrente con soli
  CAS dimostrano O(log n) passi per operazione con alta probabilità, ma con **linking per indice
  casuale** e path splitting. Notano anche che la prova di Anderson–Woll per linking per rango più
  halving non è corretta [V abstract]. PRD fa linking per indice *non* casuale (id del vertice) con
  halving: il caso peggiore teorico non è coperto da quei risultati [D]. In pratica non è un
  problema sui nostri grafi, ma in un paper va detto.
- **GPU MST dopo ECL-MST (2024–2026)**: le ricerche non hanno trovato lavori su grafi generici che
  filtrino per soglia o battano ECL-MST. Esistono lavori su MST euclideo (ArborX single-tree, 2022)
  e una formulazione algebrica di Awerbuch–Shiloach su CPU (arXiv 2110.04865), fuori ambito.
  Anche questa è un'assenza di evidenza: prima della sottomissione va controllata la lista dei
  lavori che citano ECL-MST (Google Scholar / Semantic Scholar).

---

## 3. Pseudocodice

### 3.1 PRD-MST (modalità PRD-CC, quella che proponiamo)

```
PRD-CC(G = (V, E, w), c, g, t, Rmax):
    A ← E                                   // lista COO attiva, int4 (u, v, w, id)
    r ← 0
    while r < Rmax and |A| ≥ n:
        q ← clamp(c · g^r · n / |A|, 0.05, 0.9)          // quota leggera desiderata
        p ← quantile_q( 256 pesi campionati da A )        // k_pivot: un blocco, bitonic sort
        parent[x] ← x  per ogni x ∈ V                     // k_init
        parallel for e = (u, v, w) ∈ A con w ≤ p:         // k_hook_light (coda per warp)
            UNITE(u, v)
        parallel for x ∈ V: parent[x] ← ROOT(x)           // k_compress (flatten)
        A' ← ∅
        parallel for e = (u, v, w) ∈ A:                   // k_prune + compattazione
            if w > p and parent[u] = parent[v]:  state[e] ← REMOVED
            else                                 append e to A'   // i leggeri restano tutti
        removed ← |A| − |A'| ;  A ← A' ;  r ← r + 1
        if removed = 0 or removed < t · (|A| + removed): break
    return FINISHER(A)

UNITE(a, b):                                 // stile ECL-CC, parent[x] ≤ x sempre
    ra ← REP(a) ; rb ← REP(b)
    while ra ≠ rb:
        if ra < rb: swap(ra, rb)              // aggancia la radice maggiore alla minore
        old ← CAS(parent[ra], ra, rb)
        if old = ra: return
        ra ← old                              // un altro thread ha agganciato ra: prosegui

REP(x): path halving finché parent[cur] < cur
```

### 3.2 Finisher (Borůvka su lista di archi, comune a tutte le modalità)

```
FINISHER(A):                                  // A: archi con estremi già = etichette di componente
    R ← V ;  parent[x] ← x ;  best[x] ← ∞
    while A ≠ ∅:
        parallel for i, e = (u, v, w) ∈ A:                 // k_fin_min
            key ← (w << 32) | i
            atomicMin(best[u], key) ; atomicMin(best[v], key)
        parallel for c ∈ R con best[c] ≠ ∞:                // k_fin_hook
            e ← A[best[c] & 0xffffffff] ; o ← altro estremo
            if best[o] = best[c] and c < o: continue      // coppia mutua: la minore resta radice
            parent[c] ← o ;  state[e] ← IN_MST
        parallel for c ∈ R:                                // k_fin_jump
            parent[c] ← radice di c (pointer jumping)
            tieni c in R' se è ancora radice e aveva un arco
            best[c] ← ∞
        parallel for e = (u, v) ∈ A:                       // k_fin_compact
            e ← (parent[u], parent[v]) ; tieni se parent[u] ≠ parent[v]
        A ← archi tenuti ;  R ← R'
```

L'ordine stretto (peso, posizione) garantisce che le scelte non formino cicli, tranne le coppie
mutue, che vengono rotte. Ogni componente viva si fonde con almeno un'altra, quindi le iterazioni
sono al più ⌈log₂ n⌉.

### 3.3 PRD-MSF (ablation `-m msf`, lo schema GBBS portato su GPU)

```
PRD-MSF(G):
    A ← E ; inizializza il finisher
    repeat (stessi criteri di stop di PRD-CC):
        p ← quantile dal campione
        (L, H) ← split(A, p)                  // k_split: copia fisica in due liste
        FINISHER(L)                           // MSF dei leggeri: archi IN_MST, poi spariscono
        A ← { e ∈ H : ROOT(u) ≠ ROOT(v) }     // k_filter, con rietichettatura alle radici
    FINISHER(A)
```

### 3.4 ECL-MST v1.0 (Fallin et al., SC'23), dal sorgente `ECL-MST_10.cu`

```
ECL-MST(G in CSR):
    if g.edges / n ≥ 4:                        // grado medio CSR ≥ 4, cioè m/n ≥ 2
        S ← 20 pesi casuali ordinati
        τ ← S[min(19, 3n · 20 / g.edges)]     // ≈ 3n archi CSR ≈ 1,5n non orientati [D]
        PHASE(first = true,  τ)               // leggeri
        PHASE(first = false, τ)               // pesanti sopravvissuti
    else PHASE(first = true, ∞)

PHASE(first, τ):
    WL ← ∅
    initWL: parallel per vertice (thread, o warp se grado ≥ 4) su ogni arco CSR (u, v), u < v:
        if (first ? w ≤ τ : w > τ):
            a ← find(u) ; b ← find(v)
            if first or a ≠ b: push (a, b, w, id) in WL     // atomicAdd su un contatore globale
    while WL ≠ ∅:
        kernel1: per ogni (a, b, w, id) in WL: a ← find(a), b ← find(b);
                 se a ≠ b: tieni nella WL successiva e atomicMin(minv[a], (w,id)), atomicMin(minv[b], (w,id))
        kernel2: per ogni arco tenuto: se è il minimo di a o di b → aggiungi all'MST, union(a, b) con CAS
        kernel3: reset di minv
```

### 3.5 GBBS MSF (Dhulipala, Blelloch, Shun, SPAA'18 / TOPC)

```
GBBS-MSF(G):
    for round = 0 .. 4 (n_filter_steps = 5):
        τ ← splitter da un campione di 2000 archi per k = 3n/2
        L ← archi con w ≤ τ, estratti e rimossi dal grafo
        Boruvka(L) → aggiunge archi all'MSF, aggiorna parents[]
        rimuovi dal grafo ogni arco con parents[src] = parents[ngh]
    Boruvka(tutti gli archi rimasti)
```

### 3.6 Filter-Kruskal (Osipov, Sanders, Singler, ALENEX'09)

```
FK(E, T, P):
    if |E| ≤ kruskalThreshold(n, |E|, |T|) = O(n): Kruskal(E, T, P)
    else:
        p ← pivot in E ;  E≤, E> ← partizione
        FK(E≤, T, P)                          // MSF dei leggeri, union-find P aggiornato
        E> ← { (u,v) ∈ E> : find(u) ≠ find(v) }
        FK(E>, T, P)
```

### 3.7 KKT (Karger, Klein, Tarjan, JACM 1995)

```
KKT(G):
    2 passi di Borůvka (contrazione)
    H ← ogni arco con probabilità 1/2
    F ← KKT(H)                                // MSF del campione
    rimuovi gli archi F-pesanti (verifica dei massimi sui cammini, tempo lineare)
    return F_contratti ∪ KKT(archi rimasti)
```

### 3.8 Riduzione MST → connettività (Hegeman et al. PODC'15, come esposta da Nowicki STOC'21)

```
e ∈ MST  ⇔  gli estremi di e stanno in componenti diverse del sottografo degli archi più leggeri di e
Ordina E e dividi in blocchi E_1, E_2, … di n archi
per ogni i (in parallelo): CC(E_1 ∪ … ∪ E_{i−1}), poi Kruskal su E_i contratto
(prima una sparsificazione KKT a O(√(mn)) archi)
```

### 3.9 Perché "solo CC" basta per potare [D]

Sia F = MSF(L). Per ogni arco pesante e = (u, v) con w(e) > p:

- se u e v sono connessi in L, il cammino in F tra u e v ha tutti gli archi di peso ≤ p < w(e),
  quindi e è F-pesante nel senso di KKT ed è il massimo di un ciclo;
- se non sono connessi, non c'è nessun cammino in F, quindi e non è F-pesante.

Per un campione a soglia, dunque, il test KKT si riduce a un test di connettività, e
CC(L) e MSF(L) inducono la **stessa partizione**. PRD-CC e PRD-MSF cancellano esattamente gli
stessi archi pesanti a ogni round. Quello che cambia è solo il costo del round e cosa
resta da fare dopo. È la stessa osservazione su cui si basa la riduzione di Hegeman et al.:
la si deve citare come tale.

---

## 4. Studio di complessità

### 4.1 Modello

Usiamo lavoro W (operazioni totali) e profondità D (cammino critico), come nel modello
work–depth/PRAM CRCW con CAS. Sulla GPU il tempo è circa max(W / throughput, D · latenza),
più i lanci dei kernel. Per la memoria contiamo i byte letti, perché tutti i kernel di
PRD-MST e di ECL-MST sono limitati dalla banda.

Il costo di un `UNITE`/`find` concorrente lo indichiamo con φ. Con linking per indice
(non casuale) e halving, sequenzialmente è O(log_{1+m/n} n) ammortizzato (Tarjan–van Leeuwen
1984). In concorrenza non c'è un limite dimostrato per questa variante esatta: Jayanti–Tarjan
danno O(log n) per operazione con alta probabilità solo con indici casuali (sezione 2.1). In
pratica φ è una piccola costante.

### 4.2 Un round di PRD-CC

Sia m_r = |A| all'inizio del round r, ℓ_r = |L| ≈ c·g^r·n.

| fase | lavoro | profondità | byte letti |
|---|---|---|---|
| `k_pivot` | O(S log² S), S = 256 | O(log² S) | trascurabili |
| `k_init` | O(n) | O(1) | 4n |
| `k_hook_light` | O(m_r + ℓ_r·φ) | O(φ) per arco, più la contesa sulle radici | 16·m_r |
| `k_compress` | O(n · h), h = altezza degli alberi | O(h) | ≈ 4n·h |
| `k_prune` + compattazione | O(m_r) | O(1) + atomic per warp | 16·m_r + 8n (due `parent`) + scrittura 16·m_{r+1} |
| **totale round** | **O(m_r + n·h + ℓ_r·φ)** | **O(φ + h + log² S)** | **≈ 32·m_r + O(n)** |

Ogni round è una passata e mezza sulla lista attiva, con 5 lanci di kernel e una
sincronizzazione host (il contatore di `k_prune`).

### 4.3 Quanto pota un round: modello percolativo [D]

Ipotesi: pesi i.i.d. indipendenti dalla struttura, e grafo "abbastanza casuale" (vale per gli er,
non per griglie, rgg e reti stradali). Con ℓ = c·n archi leggeri, L si comporta come un
Erdős–Rényi G(n, d/n) con grado medio d = 2c. La componente gigante ha frazione β tale che
β = 1 − e^{−dβ}. Un arco pesante con estremi indipendenti cade dentro la gigante con
probabilità ≈ β² e quindi sopravvive con probabilità ≈ 1 − β² (le componenti piccole
contribuiscono un termine trascurabile). Il numero di componenti di L, che per Chazelle et al.
è 1 + il numero di archi MST più pesanti di p, è ≈ n·(μ − μ²/2)/d con μ = d(1 − β).

Valori calcolati:

| c | grado medio di L | β (gigante) | pesanti sopravvissuti ≈ 1 − β² | componenti di L / n ≈ archi MST mancanti / n |
|---|---|---|---|---|
| 0,5 | 1 | 0 (soglia critica) | 100% | 0,50 |
| 1 | 2 | 0,797 | 36,5% | 0,162 |
| **1,5** | **3** | **0,941** | **11,5%** | **0,054** |
| 2 | 4 | 0,980 | 3,9% | 0,019 |
| 3 | 6 | 0,998 | 0,5% | 0,0025 |
| 6 | 12 | ≈ 1 | ≈ 0 | ≈ 0 |

Conseguenze:

1. **Primo round** con c = 1,5: m_1 ≈ 1,5n + 0,115·(m − 1,5n). Su er-1m-d128 (m = 64n) restano
   ≈ 8,7n archi su 64n. La stessa quantità vale per GBBS, ECL-MST e PRD-MSF, che hanno la
   stessa partizione (3.9).
2. **Secondo round con g = 1**: la quota q = c·n/m_1 sceglie di nuovo circa gli stessi 1,5n archi
   più leggeri, perché sono ancora tutti attivi. La partizione è la stessa e il round non pota
   quasi niente: è un round di verifica che costa ≈ 32·m_1 byte. È per questo che è stato
   aggiunto `-g`: con g = 2 il secondo round usa 3n archi leggeri, i pesanti sopravvivono allo
   0,5%, e restano ≈ 3n + 0,005·m_1 archi.
3. **Componenti mancanti**: con c = 1,5 all'MST mancano ancora ≈ 0,054·n archi pesanti. Con
   c = 3 ne mancano ≈ 0,0025·n. Il finisher li trova tra i sopravvissuti.
4. **Sotto c ≈ 0,5** il lato leggero è sotto la soglia di percolazione e la potatura crolla.
   È la motivazione di c ≈ 1,5: grado medio 3, ben sopra la soglia critica di 1. Su pesi correlati
   (grafi geometrici, strade) il modello non vale e va misurato.

Con budget geometrico ℓ_r = c·g^r·n e g > 1, i pesanti sopravvissuti calano almeno
geometricamente finché ℓ_r < m_r. Il numero di round utili è O(log_g(m/n)), e in pratica 2–3.
Il lavoro totale di potatura è O(m + Σ_r m_r) = O(m) se m_r decresce geometricamente [D, sotto
l'ipotesi percolativa].

### 4.4 Finisher

Iterazione i con a_i archi e r_i radici vive: lavoro O(a_i + r_i), profondità O(log n) per il
pointer jumping. Le iterazioni sono al più ⌈log₂ n⌉; quante siano in pratica va letto dalle righe `fin` di `-trace`. Caso peggiore
O(m_R log n) con m_R = archi dopo la potatura. In pratica a_i cala molto in fretta, perché la
compattazione elimina gli archi interni.

In **PRD-CC** il finisher riceve ≈ ℓ_R + pesanti sopravvissuti, cioè rielabora tutti i leggeri.
In **PRD-MSF** riceve solo i pesanti sopravvissuti, ma ogni round ha già pagato un Borůvka
completo su ℓ_r archi.

### 4.5 Confronto tra algoritmi

| algoritmo | lavoro | profondità | lato leggero | round di filtro | struttura dati |
|---|---|---|---|---|---|
| Kruskal | O(m log m) | sequenziale | — | — | archi ordinati + UF |
| Borůvka parallelo | O(m log n) | O(log² n) | — | — | contrazione o UF |
| Filter-Kruskal | O(m + n log n · log(m/n)) attesi, pesi casuali [V] | Ω(n) (Kruskal sequenziale nel caso base) | MSF ricorsivo | ricorsivo | UF sequenziale |
| KKT / Cole–Klein–Tarjan | O(m) atteso | O(log n) (CKT, PRAM) | MSF di un campione casuale + verifica path-max | ricorsivo | complesso |
| Hegeman / Nowicki | round MPC / Congested Clique costanti | — | **solo CC** dei prefissi | blocchi di n | modello teorico |
| GBBS MSF | O(m log n) [V]; ogni filtro O(m) | O(log² n) [V] | MSF Borůvka, consumato | ≤ 5, poi Borůvka | CSR compresso, CPU |
| ECL-MST | O(m + Σ_it \|WL_it\|·φ) ≤ O(m log n) [D] | per fase ≥ Δ/32 iterazioni in `initWL` [D dal codice] + O(log n) iterazioni | MSF (Borůvka/Kruskal), consumato | **1** | CSR + 2 worklist int4 |
| cuGraph (RAFT) | O(m log n) | O(log n) iterazioni | — (nessun filtro) | 0 | Borůvka con propagazione di colori |
| **PRD-MSF** | Σ_r [O(m_r) + Borůvka(ℓ_r)] + finisher | O(R·log n + I·log n) | MSF Borůvka, consumato | R adattivo | COO |
| **PRD-CC** | **Σ_r O(m_r + n·h + ℓ_r φ) + O(m_R · I)** | **O(R·(φ + h)) + O(I log n)** | **solo CC, una passata** | R adattivo (2–3) | **COO** |

I = iterazioni del finisher (≤ log₂ n). R = round di potatura.

**Lavoro sul lato leggero, a parità di partizione** [D]:

- ECL-MST e PRD-MSF fanno su ℓ archi un Borůvka completo: I_L iterazioni (poche, ma da misurare con le righe `light_fin` di `-trace`),
  ciascuna con due `atomicMin` a 64 bit per arco, una passata di hook e una di reset o
  compattazione. Sono circa I_L × (lettura di ℓ archi + 2 atomic per arco).
- PRD-CC fa su ℓ archi **una** passata di `UNITE` (CAS solo quando le radici differiscono) più una
  di `k_compress` su n vertici. Sono circa 1 × (lettura di ℓ archi + φ).
- In cambio PRD-CC paga ℓ archi in più nel finisher. Il finisher però li elabora insieme ai
  pesanti sopravvissuti, nelle stesse passate, e già dalla prima iterazione la maggior parte
  diventa interna e viene compattata via.

Il bilancio favorisce PRD-CC quando i pesanti sopravvissuti sono pochi rispetto a ℓ (grafi densi
con pesi poco correlati), e PRD-MSF quando il finisher deve fare molte iterazioni su un insieme
grande (grafi sociali con molti pesanti sopravvissuti). Le misure lo confermano: PRD-CC vince su
er, rgg densi e R-MAT, PRD-MSF su Pokec, Wikipedia, Orkut e LiveJournal (`risultati.md`, run 2).

### 4.6 Memoria

- **PRD-MST**: 3 liste COO `int4` (originale + doppio buffer) = 48·m byte, più m byte di stato
  e O(n) per `parent`, `roots`, `best` (≈ 4 + 8 + 8 byte per vertice). La modalità `-m msf`
  aggiunge altre 2 liste (32·m byte). Si potrebbe evitare la copia originale se l'input può essere
  sovrascritto.
- **ECL-MST**: CSR = 4(n+1) + 8·(2m) = ≈ 16·m byte, più 2 worklist `int4` grandi g.edges/2 = m
  ciascuna, cioè 32·m byte [V dimensionamento, D conto]. In totale ≈ 48·m byte, quindi simile.

---

## 5. Le differenze chiave con ECL-MST

1. **Lato leggero: connettività invece di MSF.** ECL-MST risolve il lato leggero con il suo
   Borůvka completo e consuma gli archi. PRD-CC fa una sola passata di union-find e lascia gli archi
   attivi. La potatura per round è identica (3.9); cambia il costo per round. La misura pulita di
   questo punto è PRD-CC contro PRD-MSF, che hanno stesso codice, stesso pivot e stesso finisher.
2. **Un filtro contro più round.** ECL-MST filtra una volta sola ("we perform only a single
   filtering step" [V]). PRD-MST ripete il round finché toglie almeno la frazione t degli archi
   attivi. Con budget costante il secondo round è quasi solo verifica (4.3, punto 2), perché gli
   archi leggeri restano attivi e il pivot torna quasi uguale; per questo il budget cresce a ogni
   round, a schema fisso (`-g 2`) o dagli archi leggeri contati nel round prima (`-A`). Sulla
   RTX PRO 4000 -A vale da 0.81x a 1.38x rispetto al budget costante: guadagna sui grafi reali
   (orkut 1.38x) e perde sugli sparsi.
3. **Soglia più precisa.** ECL-MST usa 20 campioni, PRD-MST 256. L'effetto è isolabile con
   `ecl-fix` (ECL-MST con 256 campioni): sui grafi er densi la soglia corretta spiega gran parte del
   divario (er-1m-d128: 45,8 → 15,2 ms, PRD-CC 4,65 ms), sui grafi reali quasi niente. Sui 21 grafi
   della RTX PRO 4000 la media di PRD-CC scende da 1.58x (contro ecl-rep) a 1.33x (contro ecl-fix).
4. **Lista di archi invece di CSR, e conversione bilanciata.** ECL-MST riceve un CSR (il formato
   ECLgraph, comune a tutti i codici del suo gruppo, pensato per un grafo già sulla GPU dentro una
   pipeline). I suoi kernel di Borůvka lavorano però su una lista di archi, quindi `initWL` converte:
   scorre il CSR, tiene ogni arco una volta (v < n) e solo se rispetta la soglia, e al secondo
   passaggio aggiunge i pesanti che uniscono componenti diverse. Per ECL-MST la conversione è anche il
   filtro, e il suo paper la stima al 40% del tempo. PRD-MST riceve direttamente la lista di archi
   (la star edge list, gli stessi dati) e non paga questa conversione: è una differenza di formato,
   non di algoritmo, e va misurata a parte (`-csr`, sotto). Il costo nascosto sta in come `initWL`
   la fa: assegna un vertice a
   un thread o un warp. Su un vertice di grado Δ il warp fa Δ/32 iterazioni in sequenza (≈ 7 450
   su wiki-topcats), e il kernel non finisce prima. Il profilo nsys della run 2 mostra 19 ms su
   25,6 in `initWL<true>` su Wikipedia, contro 2,2 ms su Pokec, che ha dimensioni simili. PRD-MST
   assegna un arco a un lane, quindi Δ non conta (4,9 ms contro 5,0 ms). La misura per SM con ncu
   manca ancora. Con `-csr` PRD-MST riceve lo stesso CSR e costruisce la lista di archi nel tempo
   misurato, un thread per ogni elemento delle liste di adiacenza: lo speedup medio di PRD-CC su ECL
   scende da 1.58x a 1.19x, ma su wiki-topcats resta 3.8x. Quindi il formato in sé pesa in media, la
   conversione per vertice pesa sui grafi con hub.
5. **Niente contatore globale per arco.** In `initWL` ogni arco accettato fa un `atomicAdd` sullo
   stesso contatore. PRD-MST fa un `atomicAdd` per warp (`warp_append`).
6. **Hooking dei leggeri raggruppato per warp.** In `k_hook_light` i lane che hanno letto un arco
   pesante non restano fermi mentre gli altri fanno `UNITE`: gli archi leggeri vengono accodati in
   shared memory e uniti 32 alla volta (dal 3% al 16% di guadagno su GTX 750, commit `afb44cd`).
7. **Il finisher.** Entrambi sono Borůvka con `atomicMin` su chiave (peso, id). PRD-MST rietichetta
   gli archi alle radici e lavora su una lista compatta delle radici vive, quindi un'iterazione costa
   O(archi attivi + radici vive), non O(n). ECL-MST usa `find` a ogni passata, con compressione
   implicita. Su griglie e rgg sparsi, dove la potatura non serve, il vantaggio di PRD (fin-only,
   1,2–1,7×) viene solo da qui: è un guadagno di implementazione, non dell'idea.
8. **Configurazione scelta da m/n.** Nessuna configurazione fissa è la migliore ovunque: sotto
   m/n ≈ 4 la potatura costa più di quello che toglie (come per ECL-MST, che filtra solo con
   m/n ≥ 2), sopra conviene. La regola fissata a priori "fin-only se m/n ≤ 5, altrimenti PRD-CC-A"
   dà 1.69x su ECL-MST (18/21 grafi), contro 1.58x della miglior configurazione fissa e 1.79x della
   scelta a posteriori, che non si può riportare. CC contro MSF invece non si decide con m/n (MSF
   vince sui grafi reali con pesi Jaccard), quindi MSF resta un'ablazione. La regola è stata
   fissata prima di misurare i grafi del paper ECL-MST, che fanno da test indipendente: su quei
   16 grafi dà 1.79x e vince su 15 (run 4). Sbaglia di più su kron_g500-logn21, dove il solo
   finisher è 1.81x meglio della potatura, e attorno a m/n ≈ 4, dove decide la topologia.

Riassunto onesto: (1) e (2) sono il contributo algoritmico; (3), (5), (6) e (7) sono di
implementazione; (4) è in parte formato di input e in parte bilanciamento sugli hub; (8) è la
scelta della configurazione. Per il paper vanno separati con le ablation già nel codice: `-m msf` per (1), `-R`/`-g`/`-A`/`-t` per (2),
`ecl-fix` per (3), `-csr` per (4), `-plainhook` per (6) e fin-only per (7).

Misurato sui 21 grafi della RTX PRO 4000 (`risultati.md`, "Come leggere lo speedup"), media
geometrica di PRD-CC su ECL-MST: 1.58x con la lista di archi contro ECL pubblicato; 1.19x con lo
stesso CSR; 1.33x contro ecl-fix; **1.00x con lo stesso CSR e contro ecl-fix**. A quest'ultimo
livello, il più prudente, PRD vince dove ci sono hub o grafi densi con pesi casuali (wiki-topcats
3.97x, rmat 1.4–1.7x, er-1m-d128 1.68x, gplus 1.56x, orkut 1.36x) e perde sui geometrici densi
(0.58–0.69x), su usa-road (0.55x) e su pokec (0.77x). Il risultato principale resta quello con la
lista di archi, ma va sempre riportato con questi controlli accanto.

Run 4 (37 grafi, compresi 16 del paper ECL-MST): 1.71x con la lista di archi, 1.30x con lo stesso
CSR, **1.17x con lo stesso CSR e contro ecl-fix**. Sui grafi ECL quest'ultimo livello vale 1.33x:
as-skitter 6.7x e in-2004 4.2x, cioè grafi con hub, come wiki-topcats.

---

## 6. Cosa possiamo rivendicare, e come dirlo

**Noto, da citare**: la regola di eliminazione (proprietà dei cicli, Filter-Kruskal, PBBS, GBBS,
ECL-MST); il pivot campionato; il lato leggero ≈ 1,5n; pochi passi di filtro seguiti da Borůvka
(GBBS); la connettività dei sottografi a soglia che decide gli archi più pesanti (Hegeman et al.,
Andoni et al., Nowicki; Camerini; Chazelle et al.); il campione lasciato nella ricorsione (KKT);
l'union-find di ECL-CC; l'argomento della componente gigante per campioni lineari (Afforest).

**Senza precedenti trovati** (assenza di evidenza):

- (a) un MSF esatto pratico che sul lato leggero calcola solo le CC e lo lascia attivo;
- (b) più round ricampionati con budget crescente su GPU;
- (c) l'uso della percolazione per fissare c e per prevedere la potatura (tabella 4.3);
- (d) l'implementazione edge-centric sulla lista di archi, senza CSR né contrazione, insensibile al
  grado massimo; se l'input è un CSR, la conversione bilanciata sugli archi conserva il vantaggio
  sui grafi con hub (wiki-topcats 3.97x contro ecl-fix con lo stesso CSR).

Da non rivendicare: che PRD-MST sia più veloce di ECL-MST "in generale". Con lo stesso input e la
soglia di ECL corretta la media è 1.00x sui 21 grafi della run 3 e 1.17x sui 37 della run 4; il
vantaggio è concentrato su hub e grafi densi con pesi casuali, e la regola su m/n serve per non
perdere sui grafi sparsi.

**Formulazione proposta**: "un adattamento pratico su GPU della riduzione MST → connettività dei
prefissi per peso (Hegeman et al.; Nowicki), usata come filtro multi-round alla Filter-Kruskal/GBBS
e calibrata con un argomento percolativo". Non "un nuovo algoritmo MST".

---

## 7. Bibliografia

Classici e sequenziali
- O. Borůvka. O jistém problému minimálním. *Práce Mor. Přírodověd. Spol.* 3, 1926. Traduzione e commento: J. Nešetřil, E. Milková, H. Nešetřilová, *Discrete Math.* 233, 2001.
- J. B. Kruskal. On the shortest spanning subtree of a graph and the traveling salesman problem. *Proc. AMS* 7(1):48–50, 1956.
- R. C. Prim. Shortest connection networks and some generalizations. *Bell Syst. Tech. J.* 36(6), 1957.
- A. Kershenbaum, R. Van Slyke. Computing minimum spanning trees efficiently. *ACM Annual Conference*, 1972, pp. 518–527.
- P. M. Camerini. The min-max spanning tree problem and some extensions. *Inf. Process. Lett.* 7(1):10–14, 1978.
- J. J. Brennan. Minimal spanning trees and partial sorting. *Oper. Res. Lett.* 1(3), 1982.
- R. E. Tarjan. *Data Structures and Network Algorithms*. SIAM, 1983 (regole blu/rossa).
- R. E. Tarjan, J. van Leeuwen. Worst-case analysis of set union algorithms. *JACM* 31(2), 1984.
- R. L. Graham, P. Hell. On the history of the minimum spanning tree problem. *Ann. Hist. Comput.* 7(1), 1985.
- M. Mareš. The saga of minimum spanning trees. *Computer Science Review* 2(3), 2008.
- R. W. Floyd, R. L. Rivest. Expected time bounds for selection. *CACM* 18(3), 1975.
- K. E. Batcher. Sorting networks and their applications. *AFIPS SJCC*, 1968.

Campionamento e filtri
- D. R. Karger, P. N. Klein, R. E. Tarjan. A randomized linear-time algorithm to find minimum spanning trees. *JACM* 42(2), 1995.
- R. Cole, P. N. Klein, R. E. Tarjan. Finding minimum spanning forests in logarithmic time and linear work using random sampling. *SPAA* 1996.
- I. Katriel, P. Sanders, J. L. Träff. A practical minimum spanning tree algorithm using the cycle property. *ESA* 2003.
- V. Osipov, P. Sanders, J. Singler. The Filter-Kruskal minimum spanning tree algorithm. *ALENEX* 2009, pp. 52–61. (Ripreso nella tesi di Osipov, KIT 2014, cap. 8.)
- A. Mamun, S. Rajasekaran. An efficient minimum spanning tree algorithm (EPMST). *IEEE ISCC* 2016, pp. 1047–1052.
- P. Sanders, M. Schimek. Engineering massively parallel MST algorithms (Filter-Borůvka). *IPDPS* 2023, arXiv 2302.12199.

Paralleli su CPU
- Y. Shiloach, U. Vishkin. An O(log n) parallel connectivity algorithm. *J. Algorithms* 3(1), 1982.
- R. J. Anderson, H. Woll. Wait-free parallel algorithms for the union-find problem. *STOC* 1991.
- S. Chung, A. Condon. Parallel implementation of Borůvka's minimum spanning tree algorithm. *IPPS* 1996.
- D. A. Bader, G. Cong. Fast shared-memory algorithms for computing the minimum spanning forest of sparse graphs. *JPDC* 66(11), 2006.
- G. E. Blelloch, J. T. Fineman, P. B. Gibbons, J. Shun. Internally deterministic parallel algorithms can be fast (PBBS). *PPoPP* 2012.
- W. Zhou. A practical scalable shared-memory parallel algorithm for computing minimum spanning trees. Tesi di master, KIT, 2017.
- L. Dhulipala, G. E. Blelloch, J. Shun. Theoretically efficient parallel graph algorithms can be fast and scalable (GBBS). *SPAA* 2018; *TOPC* 2021; arXiv 1805.05208.
- S. V. Jayanti, R. E. Tarjan. A randomized concurrent algorithm for disjoint set union. *PODC* 2016; Concurrent disjoint set union. *Distributed Computing* 34, 2021.

GPU
- V. Vineet, P. Harish, S. Patidar, P. J. Narayanan. Fast minimum spanning tree for large graphs on the GPU. *HPG* 2009.
- M. Billeter, O. Olsson, U. Assarsson. Efficient stream compaction on wide SIMD many-core architectures. *HPG* 2009.
- J. Soman, K. Kishore, P. J. Narayanan. A fast GPU algorithm for graph connectivity. *IPDPS Workshops* 2010.
- S. Hong, S. K. Kim, T. Oguntebi, K. Olukotun. Accelerating CUDA graph algorithms at maximum warp. *PPoPP* 2011.
- S. Rostrup, S. Srivastava, K. Singhal. Fast and memory-efficient minimum spanning tree on the GPU. *IJCSE* 8(1), 2013.
- S. Nobari, T.-T. Cao, P. Karras, S. Bressan. Scalable parallel minimum spanning forest computation (PMA). *PPoPP* 2012.
- D. Merrill, M. Garland, A. Grimshaw. Scalable GPU graph traversal. *PPoPP* 2012.
- R. Nasre, M. Burtscher, K. Pingali. Morph algorithms on GPUs. *PPoPP* 2013.
- A. Adinets. CUDA Pro Tip: Optimized filtering with warp-aggregated atomics. NVIDIA Developer Blog, 2014.
- J. F. de Alencar Vasconcellos, E. N. Cáceres, H. Mongelli, S. W. Song. A parallel algorithm for minimum spanning tree on GPU. *WAMCA* 2017.
- J. Jaiganesh, M. Burtscher. A high-performance connected components implementation for GPUs (ECL-CC). *HPDC* 2018.
- M. Sutton, T. Ben-Nun, A. Barak. Optimizing parallel graph connectivity computation via subgraph sampling (Afforest). *IPDPS* 2018.
- A. Fallin, A. Gonzalez, J. Seo, M. Burtscher. A high-performance MST implementation for GPUs (ECL-MST). *SC* 2023. Codice: github.com/burtscher/ECL-MST.
- RAPIDS cuGraph / RAFT, `minimum_spanning_tree` (Borůvka con propagazione di colori).

Teoria: connettività di sottografi a soglia, MPC
- B. Chazelle, R. Rubinfeld, L. Trevisan. Approximating the minimum spanning tree weight in sublinear time. *SIAM J. Comput.* 34(6), 2005.
- K. J. Ahn, S. Guha, A. McGregor. Analyzing graph structure via linear measurements. *SODA* 2012.
- S. Lattanzi, B. Moseley, S. Suri, S. Vassilvitskii. Filtering: a method for solving graph problems in MapReduce. *SPAA* 2011.
- J. W. Hegeman, G. Pandurangan, S. V. Pemmaraju, V. B. Sardeshmukh, M. Scquizzato. Toward optimal bounds in the congested clique: graph connectivity and MST. *PODC* 2015.
- A. Andoni, Z. Song, C. Stein, Z. Wang, P. Zhong. Parallel graph connectivity in log diameter rounds. *FOCS* 2018, arXiv 1805.03055.
- K. Nowicki. A deterministic algorithm for the MST problem in constant rounds of congested clique. *STOC* 2021, arXiv 1912.04239.

Grafi casuali e percolazione
- P. Erdős, A. Rényi. On the evolution of random graphs. *Publ. Math. Inst. Hung. Acad. Sci.* 5, 1960.
- A. M. Frieze. On the value of a random minimum spanning tree problem. *Discrete Appl. Math.* 10:47–56, 1985 (limite ζ(3)).
- S. Janson, D. E. Knuth, T. Łuczak, B. Pittel. The birth of the giant component. *Random Struct. Algorithms* 4(3), 1993.
- A. Frieze, M. Krivelevich, R. Martin. The emergence of a giant component in random subgraphs of pseudo-random graphs. *Random Struct. Algorithms* 24(1), 2004.

Lacune ancora aperte: il testo completo di Rostrup et al. 2013, di Kershenbaum–Van Slyke 1972, di
EPMST e di Camerini 1978 non è stato letto; la tesi di Zhou è nota solo tramite GBBS; i lavori che
citano ECL-MST vanno controllati uno per uno prima della sottomissione.
