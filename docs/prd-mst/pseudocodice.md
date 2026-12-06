# ECL-MST e PRD-MST: pseudocodice a confronto

Questo file spiega lo pseudocodice di ECL-MST (Fallin, Gonzalez, Seo, Burtscher, SC'23,
Algoritmi 1 e 2) riga per riga, aggiunge quello che il paper non mostra ma il sorgente fa
(`ECL-MST_10.cu`), e mette accanto lo pseudocodice di PRD-MST (`cuda/prd_mst.cu`). Lo
pseudocodice delle altre fonti (GBBS, Filter-Kruskal, KKT) e lo studio di complessità sono in
`README-algoritmo.md`; i numeri in `risultati.md`.

Notazione: n vertici, m archi non orientati, w(e) peso, id(e) indice dell'arco. "Chiave" di un
arco = il numero a 64 bit (w(e) << 32) | id(e): due archi non hanno mai la stessa chiave, quindi
tra le chiavi c'è un ordine stretto anche quando i pesi sono uguali.

---

## 1. ECL-MST, come lo descrive il paper

### 1.1 Le strutture dati

- **set(v)**: un union-find sui vertici. All'inizio ogni vertice è un insieme da solo; `find`
  restituisce il rappresentante dell'insieme, `join` (union) fonde due insiemi.
- **minEdge[r]**: per ogni rappresentante r, la chiave dell'arco più leggero visto finora che
  esce dal suo insieme. Si aggiorna con `atomicMin`, che funziona proprio perché la chiave è un
  intero a 64 bit con il peso nei bit alti.
- **MST[e]**: un flag per arco, vero se l'arco è nell'albero.
- **Worklist WL1, WL2**: liste di tuple ⟨v, n, w, id⟩, cioè una lista di archi. Le due liste si
  scambiano a ogni iterazione (doppio buffer).

### 1.2 Algoritmo 1: inizializzazione

```
1-4   per ogni vertice v: minEdge[v] ← ∞, set(v) ← {v}
5-7   per ogni arco e:    MST[e] ← false
```

Niente di particolare: è lo stato iniziale di Borůvka, n componenti di un vertice ciascuna e
nessun arco scelto.

### 1.3 Algoritmo 2: il calcolo

È un Borůvka su una lista di archi, preceduto dalla costruzione della lista a partire dal CSR.

**Righe 1-11: costruzione della worklist (kernel `initWL`).**

```
1    WL1 ← ∅
2    per ogni vertice v:                          // un thread per vertice, o un warp se il grado è alto
3        per ogni vicino n di v nel CSR:
4            se v < n:                            // il CSR ha ogni arco due volte: ne tiene una
6                se w(v, n) rispetta la soglia:   // il filtro, vedi 1.4
7                    WL1 ← WL1 ∪ ⟨v, n, w, id⟩
```

Il grafo arriva come CSR (per ogni vertice, la lista dei vicini), ma tutto il resto
dell'algoritmo lavora su archi. Queste righe sono quindi una **conversione CSR → lista di archi**,
fatta insieme al filtro sul peso. È parallela per vertice: un vertice con grado Δ viene scorso da
un solo thread o da un solo warp, cioè con Δ/32 iterazioni in sequenza. Sui grafi con hub questo
kernel aspetta l'ultimo warp (su wiki-topcats 19 ms su 25.6, `risultati.md`).

**Righe 12-23: trovare l'arco minimo di ogni insieme (kernel 1).**

```
12   finché WL1 ≠ ∅:
13       WL2 ← ∅
14       per ogni ⟨v, n, w, id⟩ in WL1:
15-16        p ← find(v) ; q ← find(n)
17           se p ≠ q:                            // l'arco unisce due insiemi diversi
18               WL2 ← WL2 ∪ ⟨p, q, w, id⟩        // salva i rappresentanti, non i vertici
20-21            atomicMin(minEdge[p], chiave) ; atomicMin(minEdge[q], chiave)
```

- Un arco con p = q ha gli estremi nello stesso insieme: chiuderebbe un ciclo. Non viene copiato
  in WL2 e quindi sparisce per sempre. È così che la worklist si accorcia a ogni iterazione.
- Alla riga 18 l'arco viene riscritto con i rappresentanti al posto dei vertici: è la "implicit
  path compression" del commento. All'iterazione dopo `find(p)` parte da un vertice che era già
  una radice, quindi il cammino da risalire è corto. È lo stesso effetto della nostra
  rietichettatura degli archi alle radici nel finisher.
- Le due `atomicMin` registrano, per ciascuno dei due insiemi, l'arco più leggero che esce.

**Righe 24-33: aggiungere gli archi minimi (kernel 2).**

```
24-25    scambia WL1 e WL2 (WL1 ora contiene solo archi tra insiemi diversi)
26       se WL1 ≠ ∅:
27           per ogni ⟨v, n, w, id⟩ in WL1:       // qui v e n sono rappresentanti
29               se chiave = minEdge[v] oppure chiave = minEdge[n]:
30                   join(set(v), set(n))
31                   MST[id] ← true
```

Ogni insieme sceglie il suo arco minimo e lo aggiunge (regola del taglio: l'arco più leggero che
esce da un insieme sta nell'MST). Due insiemi possono scegliere **lo stesso** arco: in quel caso
`join` fonde una volta sola e il flag viene scritto due volte con lo stesso valore, senza danni.
Non si formano cicli perché l'ordine delle chiavi è stretto: in un ciclo di scelte l'arco più
pesante non potrebbe essere il minimo di nessuno dei due insiemi che collega.

**Righe 34-37: reset (kernel 3).**

```
34   per ogni ⟨v, n, w, id⟩ in WL1:  minEdge[v] ← ∞ ; minEdge[n] ← ∞
```

Il reset passa per gli archi della worklist e non per tutti i vertici, quindi costa O(|WL|) e non
O(n): tocca solo gli insiemi che hanno ancora archi.

**Quante iterazioni.** A ogni giro ogni insieme che ha ancora un arco si fonde con almeno un altro,
quindi gli insiemi vivi almeno si dimezzano: al più ⌈log₂ n⌉ giri. Il paper ne riporta da 4
(kron_g500-logn21) a 15 (delaunay_n24).

### 1.4 Cosa il paper non mostra: il filtro e le due fasi

La riga 6 dice solo "se w rispetta la condizione di soglia". Dal testo del paper e dal sorgente:

```
ECL-MST(G in CSR):
    se grado medio del CSR ≥ 4:                   // cioè m/n ≥ 2 sugli archi non orientati
        S ← 20 pesi presi a caso, ordinati
        τ ← S[min(19, 3n · 20 / archi_CSR)]       // stima del peso dei 3n archi CSR più leggeri,
                                                  // cioè circa 1.5 n archi non orientati
        FASE(leggeri):  righe 1-39 con la condizione w ≤ τ
        FASE(pesanti):  righe 1-39 con la condizione w > τ, e in initWL l'arco entra
                        solo se find(u) ≠ find(v)  // i pesanti interni a un insieme sono già scartati
    altrimenti:
        FASE(tutti): righe 1-39 senza soglia
```

Quindi ECL-MST è: **un MSF completo degli archi leggeri** (fase 1, con Borůvka), **un filtro dei
pesanti** che lascia solo quelli tra insiemi diversi, e **un secondo Borůvka** su quelli rimasti
(fase 2). Il filtro c'è una volta sola. Altri dettagli del sorgente: in `initWL` un vertice con
grado ≥ 4 è scorso da un warp intero; ogni arco accettato fa un `atomicAdd` sullo stesso
contatore globale per trovare la sua posizione nella worklist.

---

## 2. PRD-MST

### 2.1 Il programma principale

```
PRD-MST(G come lista di archi A, ognuno ⟨u, v, w, id⟩ con u < v):
    se m/n ≤ 5:  return FINISHER(A)                 // regola fissata a priori (prd-auto):
                                                    // sui grafi sparsi la potatura non rende
    budget ← 1.5 · n                                // archi leggeri voluti nel primo round
    finché |A| ≥ n:
        q ← budget / |A|, limitato a [0.05, 0.9]
        p ← quantile q di 256 pesi presi a caso da A     // k_pivot: un blocco, bitonic sort
        parent[x] ← x per ogni vertice                    // k_init
        per ogni arco (u, v, w) in A con w ≤ p:           // k_hook_light
            UNITE(u, v)                                   //   solo connettività: nessun arco scelto
        per ogni vertice x: parent[x] ← radice di x       // k_compress
        A' ← ∅ ; leggeri ← 0
        per ogni arco e = (u, v, w) in A:                 // k_prune, append aggregato per warp
            se w > p e parent[u] = parent[v]:  scarta e   //   pesante dentro una componente leggera
            altrimenti:                        A' ← A' ∪ {e}   // i leggeri restano tutti attivi
            se w ≤ p: leggeri ← leggeri + 1
        tolti ← |A| − |A'| ;  A ← A'
        se tolti < 0.15 · (|A| + tolti): esci            // il round non ripaga il suo costo
        budget ← 2 · leggeri                              // -A: il round dopo vede un sottografo
                                                          //     leggero più grande, mai lo stesso
    return FINISHER(A)
```

Con `-c 1.5 -t 0.2` (PRD-CC a budget costante) il budget resta 1.5 n e lo stop è sotto il 20%;
con `-g 2` il budget del round r è 1.5 · 2^r · n, a schema fisso.

**Perché si può scartare un pesante.** Se w(u, v) > p e u, v sono nella stessa componente del
sottografo leggero, c'è un cammino da u a v fatto di archi di peso ≤ p < w(u, v). Quel cammino più
l'arco (u, v) è un ciclo di cui (u, v) è l'arco più pesante, e per la proprietà dei cicli non sta
in nessun MST (con le chiavi strette, nell'unico MST).

**Perché bastano le componenti.** L'MSF del sottografo leggero e le sue componenti connesse
inducono la stessa partizione dei vertici: due vertici sono nello stesso albero dell'MSF se e
solo se sono connessi. Quindi il test `parent[u] = parent[v]` scarta esattamente gli stessi
pesanti che scarterebbe ECL-MST dopo il suo MSF della fase leggera. PRD-MST non spende lavoro a
scegliere gli archi leggeri dell'albero: li lascia attivi e li sceglie il finisher alla fine.

### 2.2 L'union-find dei leggeri

```
UNITE(a, b):                                  // come in ECL-CC; vale sempre parent[x] ≤ x
    ra ← REP(a) ; rb ← REP(b)
    finché ra ≠ rb:
        se ra < rb: scambia ra e rb           // aggancia la radice maggiore alla minore
        old ← CAS(parent[ra], ra, rb)
        se old = ra: fine                     // agganciata
        ra ← old                              // un altro thread l'ha agganciata prima: si riparte da dove punta ora

REP(x): risale con path halving finché parent[cur] < cur (la radice è l'unico x con parent[x] = x)
```

In `k_hook_light` i lane di un warp che hanno letto un arco leggero lo mettono in una coda in
shared memory, e il warp fa le `UNITE` 32 alla volta. Così i lane che hanno letto un pesante non
restano fermi mentre gli altri lavorano.

### 2.3 Il finisher (Borůvka sulla lista di archi)

```
FINISHER(A):
    parent[x] ← x ; best[x] ← ∞ ; R ← tutti i vertici          // R: radici ancora vive
    finché A ≠ ∅:
        per ogni arco i = (u, v, w) in A:                        // k_fin_min
            atomicMin(best[u], chiave_i) ; atomicMin(best[v], chiave_i)
        per ogni radice c in R con best[c] ≠ ∞:                  // k_fin_hook
            e ← arco di best[c] ; o ← l'altro estremo
            se best[o] = best[c] e c < o: salta                  // coppia mutua: c resta radice
            parent[c] ← o ; MST[e] ← true
        per ogni radice c in R:                                  // k_fin_jump
            parent[c] ← radice di c (pointer jumping)
            tieni c in R' se è ancora radice ; best[c] ← ∞
        per ogni arco (u, v) in A:                               // k_fin_compact
            riscrivi l'arco come (parent[u], parent[v])
            tienilo solo se parent[u] ≠ parent[v]
        A ← archi tenuti ; R ← R'
```

È lo stesso schema delle righe 12-37 di ECL-MST, con tre differenze:

- invece di `join` con CAS, ogni radice si aggancia direttamente all'altro estremo del suo arco
  minimo. Quando due radici scelgono lo stesso arco (coppia mutua) una delle due deve restare
  radice, altrimenti si formerebbe un ciclo di due puntatori: resta quella con l'indice minore;
- dopo ogni giro gli archi vengono riscritti con le radici, quindi al giro dopo non serve nessuna
  `find`: gli estremi sono già i rappresentanti;
- la lista R delle radici vive sostituisce i passaggi su tutti i vertici, quindi un giro costa
  O(archi attivi + radici vive) e non O(n).

### 2.4 Le varianti usate negli esperimenti

```
PRD-MSF (ablazione -m msf): lo schema di ECL-MST e GBBS, ma con più round
    ripeti:
        p ← quantile dal campione
        (L, H) ← dividi A in leggeri e pesanti          // k_split: due liste fisiche
        FINISHER(L)                                     // MSF completo dei leggeri, che poi spariscono
        A ← pesanti con estremi in componenti diverse   // k_filter
    FINISHER(A)

fin-only (-t 2): nessun round, solo FINISHER(A)

-csr (controllo del formato): PRD-MST riceve lo stesso CSR di ECL-MST e costruisce A
    dentro il tempo misurato, in tre kernel:
        k_csr2coo<conta>:  ogni warp prende una fetta uguale dell'array dei vicini (non un vertice),
                           trova con una ricerca binaria il vertice di ogni posizione, conta gli
                           elementi con v > u
        k_scan_excl:       somma prefissa dei conteggi dei warp
        k_csr2coo<scrivi>: rifà lo stesso giro e scrive gli archi alla posizione giusta
    Il lavoro è diviso per elementi del CSR, quindi un hub viene diviso tra molti warp.
```

---

## 3. Confronto passo per passo

| passo | ECL-MST | PRD-MST |
|---|---|---|
| input | CSR (ogni arco due volte) | lista di archi con u < v (ogni arco una volta); con `-csr` lo stesso CSR di ECL |
| costruzione della lista di archi | `initWL`, per vertice: un hub pesa su un solo warp | nessuna; con `-csr` per elementi del CSR, bilanciata |
| posizione nella lista | `atomicAdd` su un contatore globale per ogni arco | un `atomicAdd` per warp (append aggregato) |
| scelta della soglia | 20 pesi campionati, una volta | 256 pesi campionati, a ogni round |
| quanti archi leggeri | circa 1.5 n | 1.5 n al primo round, poi il doppio dei leggeri del round prima (`-A`) |
| trattamento dei leggeri | MSF completo con Borůvka (fase 1), poi tolti | solo componenti connesse (una `UNITE` per arco), restano attivi |
| filtro dei pesanti | una volta, in `initWL` della fase 2 | a ogni round, `parent[u] = parent[v]` dopo `k_compress` |
| quanti round di filtro | 1 | finché un round toglie almeno il 15% degli archi attivi |
| Borůvka | `find` su ogni arco a ogni giro, `join` con CAS | archi riscritti alle radici, aggancio diretto, coppie mutue rotte |
| reset dei minimi | per arco della worklist | per radice viva |
| grafi sparsi | niente filtro se m/n < 2 | solo finisher se m/n ≤ 5 |

---

## 4. Lo stesso grafo con i due algoritmi

Un esempio piccolo, per vedere dove i due fanno lavoro diverso. Grafo con 6 vertici e 9 archi:

```
arco   a     b     c     d     e     f     g     h     i
       0-1   1-2   0-2   2-3   3-4   4-5   3-5   1-4   0-5
peso   1     2     3     4     5     6     7     8     9
```

L'MST è a, b, d, e, f (peso 1 + 2 + 4 + 5 + 6 = 18).

Per confrontarli a parità di soglia, in entrambi i casi supponiamo che il campione dia
p = τ = 5: gli archi leggeri sono a, b, c, d, e.

**ECL-MST**:
- fase 1, `initWL`: la worklist riceve a, b, c, d, e;
- Borůvka, giro 1: i minimi per insieme sono 0 → a, 1 → a, 2 → b, 3 → d, 4 → e (il vertice 5 non
  ha archi leggeri). Vengono aggiunti a, b, d, e, e restano due insiemi: {0, 1, 2, 3, 4} e {5};
- giro 2: tutti gli archi della worklist, c compreso, sono interni; la worklist si svuota e la
  fase 1 finisce;
- fase 2, `initWL` con i pesanti: f (4-5), g (3-5) e i (0-5) uniscono insiemi diversi ed entrano;
  h (1-4) è interno e viene scartato;
- Borůvka: entrambi gli insiemi scelgono f, il minimo tra f, g, i. MST = a, b, d, e, f.
- Totale: due fasi, tre giri di Borůvka, due passate di `initWL` sul CSR.

**PRD-MST**:
- round 0: `UNITE` su a, b, c, d, e. Vengono le componenti {0, 1, 2, 3, 4} e {5}, senza scegliere
  nessun arco: anche c viene unito, perché per la connettività non importa;
- `k_prune`: tra i pesanti, h (1-4) è interno e viene scartato; f, g, i restano. È esattamente
  lo stesso arco scartato da ECL-MST, perché le componenti dei leggeri sono la stessa partizione
  degli alberi del loro MSF;
- il round ha tolto 1 arco su 9 (11%), sotto la soglia del 15%: si passa al finisher con gli 8
  archi rimasti, leggeri compresi;
- finisher, giro 1: i minimi sono 0 → a, 1 → a, 2 → b, 3 → d, 4 → e, 5 → f. 0 e 1 hanno scelto
  lo stesso arco (coppia mutua): 0 resta radice, 1 si aggancia a 0. Gli altri si agganciano
  all'altro estremo del loro arco: 2 → 1, 3 → 2, 4 → 3, 5 → 4. Resta una sola componente e gli
  archi scelti sono a, b, d, e, f;
- giro 2: c, g, i sono interni e spariscono. MST = a, b, d, e, f.
- Totale: un round (una passata di union-find, una di potatura) e due giri di Borůvka.

Su un grafo così piccolo PRD non guadagna niente: m/n = 1.5 e la regola sceglierebbe il solo
finisher. L'esempio mostra la differenza di struttura. ECL-MST sceglie gli archi dell'albero già
nella fase leggera e poi filtra una volta. PRD-MST nei round fa solo connettività e taglia i
pesanti, e lascia tutta la scelta dell'albero al finisher, sugli archi sopravvissuti. La potatura
è la stessa; cambia quanto costa ottenerla. Sui grafi densi i round tolgono il 90% e oltre degli
archi (er-250k-d128: 3 round, il 2.8% rimasto) e il finisher lavora su pochi archi.
