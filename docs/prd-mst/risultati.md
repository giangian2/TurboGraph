# PRD-MST contro ECL-MST: risultati sperimentali

Tempi in millisecondi, solo calcolo sulla GPU (grafo già in memoria GPU, come misura
ECL-MST stesso), migliore di 5 esecuzioni nello stesso processo. Ogni MST è verificato:
ECL-MST contro il proprio MST sulla CPU ("all good"), PRD-MST contro Kruskal (peso e
numero di archi).

**Formato di input.** Ognuno dei due codici riceve il suo formato naturale, già sulla GPU:
ECL-MST un CSR (formato ECLgraph), PRD-MST la lista di archi con u < v raggruppata per
sorgente (la star edge list: gli stessi dati, ogni arco una volta sola). Il primo kernel di
ECL-MST (`initWL`) converte il CSR nella sua lista di archi e intanto applica la soglia,
quindi quella conversione è dentro il suo tempo e non nel nostro. Le configurazioni `*-csr`
danno a PRD-MST lo stesso CSR di ECL-MST e costruiscono la lista di archi dentro il tempo
misurato: sono il controllo di questa differenza, e vanno sempre riportate accanto al
risultato principale (sezione "Come leggere lo speedup").

## Configurazioni misurate

| colonna | cosa è | comando |
|---|---|---|
| ecl-once | ECL-MST ufficiale, un calcolo per processo (come nel paper SC'23) | `ecl-once G` |
| ecl-rep | ECL-MST ufficiale, 5 calcoli nello stesso processo, migliore tenuto: **il riferimento** | `ecl-rep G` |
| ecl-fix | ecl-rep con 256 campioni per la soglia del filtro invece di 20 | `ecl-fix G` |
| PRD-CC | PRD-MST, parte leggera con le sole componenti connesse | `prd_mst G -c 1.5 -t 0.2 -r 5` |
| PRD-MSF | PRD-MST, parte leggera risolta con il suo MSF (schema GBBS/ECL-MST) | `prd_mst G -m msf -c 1.5 -t 0.2 -r 5` |
| fin-only | solo il Borůvka finale di PRD-MST, nessuna potatura | `prd_mst G -t 2 -r 5` |
| PRD-CC-A | PRD-CC con budget leggero adattivo: ogni round prende il doppio degli archi leggeri contati nel round prima, stop sotto il 15% potato | `prd_mst G -A -r 5` |
| PRD-CC-g2 | PRD-CC con budget che raddoppia a schema fisso (c·2^r·n), stop sotto il 15%: la versione deterministica di -A | `prd_mst G -c 1.5 -g 2 -t 0.15 -r 5` |
| *-csr | la stessa configurazione con il CSR di ECL-MST come input, lista di archi costruita nel tempo misurato (controllo del formato) | `prd_mst G ... -csr` |
| prd-auto | **non è un'esecuzione**: per ogni grafo il tempo della configurazione scelta da una regola fissata a priori su m/n (fin-only se m/n ≤ 5, altrimenti PRD-CC-A) | `tools/prd_bench_summary.py` |

In CC gli archi leggeri restano attivi: con un budget costante (c = 1.5 a ogni round) il
secondo round ritrova quasi lo stesso pivot e ricontrolla lo stesso sottografo leggero,
quindi pota poco oltre il primo. -A e -g 2 fanno crescere il budget a ogni round proprio per
questo.

ECL-MST: sorgente ufficiale github.com/burtscher/ECL-MST (`source/ECL-MST_10.cu`, commit
`db9000a`, dicembre 2023), compilato con gli stessi flag di PRD (`nvcc -O3 -arch=sm_XX`).
Modifiche, tutte fuori dall'algoritmo (fatte da `tools/ec2_prd_bench.sh`):
- `ULONG_MAX` → `ULLONG_MAX` (su Windows `unsigned long` è a 32 bit e il calcolo non termina; su Linux non cambia nulla);
- su CUDA 13 la stampa delle frequenze (`clockRate`, `memoryClockRate`, rimossi da `cudaDeviceProp`) è sostituita da 0;
- ecl-rep: il calcolo ripetuto 5 volte nel `main`;
- ecl-fix: 256 campioni invece di 20 per la soglia (`sorted_weights[256]`, indice `min(num_samples - 1, 3n*num_samples/edges)`).

Pesi: grafi sintetici con pesi interi casuali uniformi in [1, 2^30); grafi reali con la
distanza di Jaccard dei vicinati (`bench/jaccard.h`), mappata in modo monotono su interi
in [1, 2^30) da `tools/gen_egr.c` (`bin`). Generatori e conversioni in `tools/gen_egr.c`,
`tools/snap_to_bin.c`.

## Grafi

| grafo | tipo | n | m (non orientati) | m/n |
|---|---|---|---|---|
| grid2d-2k | griglia 2000x2000 | 4 000 000 | 7 996 000 | 2.0 |
| rgg-4m-d8 | geometrico casuale, grado 8 | 4 000 000 | 15 985 533 | 4.0 |
| rgg-1m-d32 | geometrico casuale, grado 32 | 1 000 000 | 15 963 029 | 16.0 |
| rgg-250k-d128 | geometrico casuale, grado 128 | 250 000 | 15 819 800 | 63.3 |
| er-1m-d32 | casuale uniforme, grado 32 | 1 000 000 | 15 999 747 | 16.0 |
| er-250k-d128 | casuale uniforme, grado 128 | 250 000 | 15 995 809 | 64.0 |
| real-pokec | SNAP soc-pokec | 1 632 803 | 22 301 964 | 13.7 |
| real-wiki-topcats | SNAP wiki-topcats | 1 791 489 | 25 444 207 | 14.2 |
| real-gplus | SNAP ego-Gplus (gplus_combined) | 107 614 | 12 238 285 | 113.7 |
| real-orkut | SNAP com-Orkut | 3 072 441 | 117 185 083 | 38.1 |
| grid2d-8k | griglia 8000x8000 | 64 000 000 | 127 984 000 | 2.0 |
| rgg-16m-d8 | geometrico casuale, grado 8 | 16 000 000 | 63 979 125 | 4.0 |
| rgg-4m-d32 | geometrico casuale, grado 32 | 4 000 000 | 63 899 221 | 16.0 |
| rgg-1m-d128 | geometrico casuale, grado 128 | 1 000 000 | 63 669 280 | 63.7 |
| er-4m-d32 | casuale uniforme, grado 32 | 4 000 000 | 63 999 582 | 16.0 |
| er-1m-d128 | casuale uniforme, grado 128 | 1 000 000 | 63 995 819 | 64.0 |
| rmat-s22 | R-MAT Graph500 (.57/.19/.19), scala 22, 16 archi per vertice | 4 194 304 | 64 154 088 | 15.3 |
| rmat-s23 | R-MAT Graph500, scala 23 | 8 388 608 | 129 332 034 | 15.4 |
| real-lj | SNAP com-LiveJournal | 3 997 962 | 34 681 189 | 8.7 |
| real-hollywood | SuiteSparse LAW hollywood-2009 | 1 139 905 | 56 375 711 | 49.5 |

Gradi dei grafi profilati (`gen_egr G stats`):

| grafo | grado medio | massimo | p99 | quota dell'1% più connesso | vertici con grado > 1024 | > 32768 |
|---|---|---|---|---|---|---|
| real-wiki-topcats | 28.4 | 238 342 | 257 | 28.4% | 2 403 | 21 |
| real-pokec | 27.3 | 14 854 | 177 | 9.2% | 32 | 0 |
| real-orkut | 76.3 | 33 313 | 537 | 11.9% | 4 093 | 1 |

Set aggiunti il 6 dicembre (`tools/prd_graphs_ecl.sh`):
- **ecl-\***: i 17 grafi della Tabella 2 del paper ECL-MST (SC'23), presi come `.egr` dalla pagina
  ECLgraph. Otto hanno già i pesi del paper e li teniamo (2d-2e20, internet, kron_g500-logn21,
  r4-2e23, rmat16, rmat22, USA-road-d.NY, USA-road-d.USA): su questi i due codici vedono esattamente
  gli input del paper. Gli altri nove hanno pesi casuali uniformi, come nel paper, che però non ha
  pubblicato i suoi. Otto non sono connessi (MSF). La Tabella 2 del paper conta gli archi del CSR,
  cioè il doppio di quelli non orientati.
- **hub-\*-rw**: grafi reali con hub estremi e pesi casuali: mawi (una stella con gran parte degli
  archi), wiki-Talk (hub di grado 100 029, il 59% degli estremi nell'1% dei vertici), eu-2005, wb-edu,
  e coPapersCiteseer (denso, m/n ≈ 37).

## Come leggere lo speedup: tre livelli

Lo speedup su ECL-MST mescola tre effetti distinti. Vanno riportati separati, dal più favorevole
al più prudente (media geometrica; run 3 su 21 grafi, run 4 su 37):

| confronto | cosa include | PRD-CC, run 3 | PRD-CC, run 4 | prd-auto, run 4 |
|---|---|---|---|---|
| lista di archi contro ecl-rep | tutto: formato di input, soglia di ECL, algoritmo e implementazione | 1.58x (17/21) | 1.71x (34/37) | **1.84x (34/37)** |
| CSR contro ecl-rep | stesso input; resta la soglia di ECL a 20 campioni | 1.19x (9/21) | 1.30x (22/37) | - |
| lista di archi contro ecl-fix | soglia di ECL corretta da noi; resta il formato | 1.33x (16/21) | 1.53x (34/37) | 1.66x (33/37) |
| CSR contro ecl-fix | stesso input e soglia corretta: solo algoritmo e implementazione | 1.00x (9/21) | 1.17x (21/37) | - |

Il livello più prudente sale da 1.00x a 1.17x con i grafi del paper ECL-MST: su quei 16 grafi,
che ECL-MST ha scelto per il proprio paper, PRD-CC con lo stesso CSR è 1.33x più veloce di
ecl-fix e vince su 11. Sui 21 grafi della run 3, misurati di nuovo nella run 4, lo stesso
confronto dà 1.06x.

(prd-auto non ha una versione CSR perché fin-only non ce l'ha.)

Cosa dice:
- Con lo stesso CSR in input lo speedup di PRD-CC scende da 1.58x a 1.19x: è il peso del formato,
  cioè della conversione CSR → lista di archi che ECL-MST fa dentro il suo tempo. La nostra conversione (`-csr`) è un passo
  separato e non ottimizzato (dal 9% al 77% del tempo di PRD), quindi questo controllo è pessimista
  per PRD.
- Un'altra parte è la soglia di ECL-MST: 20 campioni sbagliano molto il quantile sui grafi densi con
  pesi casuali (er-1m-d128: 52.8 ms ecl-rep contro 18.9 ms ecl-fix). ecl-fix però è una modifica
  nostra, non il codice pubblicato.
- Al livello più prudente (stesso CSR, soglia corretta) la media è pari, ma non è uniforme
  (miglior configurazione CSR di PRD contro ecl-fix):
  - **PRD vince** dove l'idea conta: wiki-topcats 3.97x, rmat-s22 1.71x, er-1m-d128 1.68x, gplus
    1.56x, rmat-s23 1.39x, orkut 1.36x, hollywood 1.26x, lj 1.16x, grid2d-2k 1.34x;
  - **PRD perde** sui geometrici densi (rgg-1m-d128 0.58x, rgg-250k-d128 0.60x, rgg-4m-d32 0.69x),
    su usa-road (0.55x) e su pokec (0.77x).
- Il vantaggio che resta anche a parità di input e di soglia viene dagli hub. `initWL` di ECL-MST
  assegna un warp a ogni vertice, e un hub di grado Δ costa Δ/32 iterazioni in sequenza su un solo
  warp. La conversione di PRD (`-csr`) assegna un thread a ogni elemento delle liste di adiacenza,
  quindi resta bilanciata.

Formulazione per il paper: "per l'MST basta la lista di archi; se l'input è un CSR, la conversione
va fatta bilanciata sugli archi e non per vertice". Il titolo resta il confronto con la lista di
archi, ma accanto vanno sempre le righe CSR ed ecl-fix. I numeri sopra sono quelli della run 3;
la run 4 (sotto) li conferma e allarga i grafi dove PRD vince anche con lo stesso CSR
(as-skitter 6.7x, in-2004 4.2x, amazon0601 2.0x).

## Scelta della configurazione: regola fissata a priori

Le righe "migliore PRD a posteriori" (1.79x) scelgono la configurazione dopo aver visto i tempi,
quindi non si possono riportare come risultato. Sui 21 grafi della run 3 una regola che usa solo
m/n fa quasi altrettanto bene:

- **m/n ≤ 5 → fin-only, altrimenti PRD-CC-A**: 1.69x su ecl-rep, 18/21 grafi vinti, in media a
  1.06x dalla configurazione migliore a posteriori, nel caso peggiore a 1.27x;
- la stessa regola con PRD-CC al posto di PRD-CC-A dà 1.67x (19/21), con PRD-MSF 1.55x;
- la soglia sta tra 4 (rgg-d8) e 8.7 (lj): nessun grafo della run 3 cade in mezzo. Sotto m/n ≈ 4 la
  potatura costa più di quello che toglie, come per ECL-MST, che filtra solo con m/n ≥ 2.

CC contro MSF invece non dipende da m/n: MSF vince sui grafi reali con pesi Jaccard (pokec, lj),
CC su quelli con pesi casuali. Come configurazione unica per i grafi densi MSF perde, quindi
resta un'ablazione.

La regola è stata fissata il 6 dicembre 2026, prima di misurare i set ecl-\* e hub-\*: quei 22
grafi servono da test indipendente (molti hanno m/n tra 4 e 9, proprio la zona senza dati).
Costanti in `tools/prd_bench_summary.py` e `tools/prd_plots.py` (`AUTO_*`).

## Run 3: RTX PRO 4000 Blackwell, 4 dicembre 2026, 3 ripetizioni

Script `tools/prd_bench_all.sh` al commit `b08a3f3`: 21 grafi, REPS=3, RUNS=5, tutte le verifiche
della prima ripetizione riuscite. GPU RTX PRO 4000 Blackwell 24 GB (sm_120), driver 595.91.07,
`nvcc` 13.2; CPU AMD EPYC 7B13. Dati in
`results/server-pro4000-bench/results/bench-NVIDIA_RTX_PRO_4000_Blackwell-20261204-1557/`
(`raw.csv`, `summary.md`, `trace-A.csv`).

Speedup su ecl-rep, media geometrica sui 21 grafi:

| configurazione | input PRD | media geom. | min | max | grafi vinti | contro ecl-fix |
|---|---|---|---|---|---|---|
| **prd-auto (regola a priori)** | lista di archi | **1.69x** | 0.77x | 8.28x | 18/21 | 1.42x |
| PRD-CC | lista di archi | 1.58x | 0.58x | 8.16x | 17/21 | 1.33x |
| PRD-CC-A | lista di archi | 1.54x | 0.48x | 8.28x | 15/21 | 1.29x |
| PRD-MSF | lista di archi | 1.52x | 0.60x | 5.38x | 17/21 | 1.27x |
| fin-only | lista di archi | 0.94x | 0.25x | 2.91x | 11/21 | 0.79x |
| PRD-CC | CSR (controllo) | 1.19x | 0.53x | 4.66x | 9/21 | 1.00x |
| PRD-CC-A | CSR (controllo) | 1.16x | 0.45x | 4.69x | 10/21 | 0.97x |
| PRD-MSF | CSR (controllo) | 1.17x | 0.47x | 4.16x | 12/21 | 0.98x |

Osservazioni:
- Le sconfitte della regola sono pokec (0.88x), rgg-4m-d32 (0.89x) e usa-road (0.77x). usa-road
  (m/n 1.2) è l'unico grafo sparso dove ECL-MST batte anche il nostro finisher.
- -A rispetto a PRD-CC: media 0.98x, ma da 0.81x a 1.38x. Guadagna sui grafi reali dove PRD-CC si
  fermava presto (orkut 56.4 → 41.0 ms, gplus 1.25x, wiki-topcats 1.20x, pokec 1.11x). Perde sui
  grafi sparsi, dove fa round in più che non rendono (la regola lì usa fin-only), e su alcuni densi
  con pesi casuali (er-4m-d32 0.81x, rgg-4m-d32 0.87x, rmat-s23 0.92x), dove invece la regola lo usa.
- Hollywood (m/n 49.5) è l'unico grafo denso dove vince fin-only (20.3 ms contro 25.8 di PRD-CC):
  PRD-CC si ferma dopo un round. La regola sceglie PRD-CC-A e lì perde il 27%.
- Grafici: `tools/prd_plots.py --bench <cartella>` scrive `speedup_lista_archi.png` e
  `riepilogo_geomedia.png` (solo lista di archi, cerchio sulla scelta della regola),
  `controllo_formato.png`, `controllo_ecl_fix.png` e `ablazione_cc_msf.png`.

## Run 4: RTX PRO 4000 Blackwell, 6 dicembre 2026, 3 ripetizioni

Stessa macchina della run 3, `tools/prd_bench_all.sh` al commit `bdcb85a`, REPS=3, RUNS=5.
38 grafi: i 21 della run 3, 16 dei 17 grafi del paper ECL-MST (manca USA-road-d.USA, non ancora
scaricato all'avvio) e hub-mawi-rw. Dieci configurazioni, PRD-CC-g2 compresa. Dati in
`results/server-pro4000-run4/results/bench-NVIDIA_RTX_PRO_4000_Blackwell-20261206-1258/`
(`raw.csv`, `summary.md`, `trace-A.csv`, `plots/`; riepilogo e grafici rigenerati con gli script
del commit `7e87de4`).

**hub-mawi-rw è fallito per tutte le configurazioni, ECL-MST compreso** (tempo -1 in tutte e
tre le ripetizioni). Il log non è nell'archivio. Ipotesi: il file `.egr` era ancora in
scrittura quando il benchmark l'ha letto, perché `prd_graphs_ecl.sh` girava insieme al
benchmark (gli altri grafi hub infatti mancano). Va rimisurato. Tutte le altre 1110 righe sono
valide e le verifiche della prima ripetizione sono riuscite.

Speedup su ecl-rep, media geometrica sui 37 grafi validi:

| configurazione | input PRD | media geom. | min | max | grafi vinti | contro ecl-fix |
|---|---|---|---|---|---|---|
| **prd-auto (regola a priori)** | lista di archi | **1.84x** | 0.93x | 9.11x | 34/37 | 1.66x |
| PRD-CC | lista di archi | 1.71x | 0.71x | 9.52x | 34/37 | 1.53x |
| PRD-CC-A | lista di archi | 1.72x | 0.71x | 9.11x | 33/37 | 1.55x |
| PRD-CC-g2 | lista di archi | 1.71x | 0.71x | 9.13x | 33/37 | 1.54x |
| PRD-MSF | lista di archi | 1.64x | 0.69x | 8.46x | 32/37 | 1.47x |
| fin-only | lista di archi | 1.23x | 0.25x | 5.75x | 24/37 | 1.10x |
| PRD-CC | CSR (controllo) | 1.30x | 0.58x | 6.73x | 22/37 | 1.17x |
| PRD-CC-A | CSR (controllo) | 1.32x | 0.56x | 6.56x | 22/37 | 1.19x |
| PRD-MSF | CSR (controllo) | 1.28x | 0.48x | 6.22x | 25/37 | 1.15x |
| migliore a posteriori | lista di archi | 1.99x | 0.98x | 9.52x | 36/37 | - |

### La regola a priori sui grafi che non aveva visto

La regola (fin-only se m/n ≤ 5, altrimenti PRD-CC-A) era stata fissata sui 21 grafi della run 3.
I 16 grafi ECL sono il test:

| insieme | prd-auto su ecl-rep | su ecl-fix | min | vinti | distanza media dalla migliore a posteriori |
|---|---|---|---|---|---|
| 21 grafi della run 3 (rimisurati) | 1.88x | 1.58x | 0.93x | 19/21 | 1.05x |
| **16 grafi del paper ECL-MST (test)** | **1.79x** | **1.77x** | 0.98x | 15/16 | 1.12x |

La regola tiene sui grafi nuovi: 1.79x contro 1.88x sui grafi su cui era stata fissata, e l'unica
sconfitta è europe_osm (0.98x, m/n 1.1). Su questi grafi ecl-fix non cambia quasi niente (1.77x
contro 1.79x): la soglia a 20 campioni di ECL-MST sbaglia soprattutto sui grafi densi con pesi
casuali, che nel suo set mancano.

Dove la regola sceglie male (oltre 1.2x dalla configurazione migliore):
- **kron_g500-logn21** (m/n 43): la regola sceglie PRD-CC-A (24.1 ms), ma fin-only fa 13.3 ms
  (1.81x meglio). È l'unico grafo denso dove il solo finisher batte tutte le varianti con potatura
  (PRD-CC 25.6, PRD-MSF 21.2). Secondo il paper ECL-MST ha 553 159 componenti connesse e un grado massimo di 213 904. Il
  motivo va capito dalla traccia dei round (`trace-A.csv`).
- **r4-2e23** (m/n 4.0) e **cit-Patents** (m/n 4.4): la regola sceglie fin-only, ma la potatura
  rende 1.7x e 1.37x. Invece su rgg-4m-d8 e rgg-16m-d8 (m/n 4.0) vince fin-only: attorno a m/n ≈ 4
  la topologia decide, non m/n.
- **rmat16** (1.43x, grafo minuscolo, 0.3 ms), **lj** e **hollywood** (1.28x).

Le sconfitte contro ECL-MST sono tre, tutte di poco: pokec 0.93x, rgg-1m-d128 0.97x,
europe_osm 0.98x.

### Grafi del paper ECL-MST

Tempi medi in ms. "fix / CSR" è ecl-fix contro la miglior configurazione di PRD con lo stesso CSR.

| grafo | m/n | ecl-rep | ecl-fix | prd-auto (scelta) | su ecl-rep | fix / CSR |
|---|---|---|---|---|---|---|
| as-skitter | 6.5 | 22.59 | 22.53 | 2.48 (CC-A) | **9.11x** | 6.71x |
| in-2004 | 9.8 | 14.32 | 14.52 | 2.37 (CC-A) | **6.05x** | 4.21x |
| amazon0601 | 6.1 | 1.66 | 1.64 | 0.63 (CC-A) | 2.61x | 1.95x |
| 2d-2e20 | 2.0 | 1.74 | 1.74 | 0.86 (fin) | 2.03x | 1.43x |
| kron_g500-logn21 | 43.4 | 40.67 | 40.62 | 24.07 (CC-A) | 1.69x | 1.42x |
| soc-LiveJournal1 | 8.8 | 19.59 | 14.75 | 11.74 (CC-A) | 1.67x | 0.96x |
| citationCiteseer | 4.3 | 0.66 | 0.67 | 0.40 (fin) | 1.63x | 1.15x |
| internet | 1.6 | 0.20 | 0.20 | 0.13 (fin) | 1.56x | 0.96x |
| USA-road-d.NY | 1.4 | 0.35 | 0.35 | 0.23 (fin) | 1.56x | 0.95x |
| delaunay_n24 | 3.0 | 35.88 | 36.70 | 23.70 (fin) | 1.51x | 1.23x |
| rmat22 | 7.8 | 14.70 | 14.00 | 9.97 (CC-A) | 1.47x | 1.10x |
| coPapersDBLP | 28.2 | 2.77 | 2.83 | 2.05 (CC-A) | 1.35x | 0.85x |
| rmat16 | 7.4 | 0.35 | 0.36 | 0.32 (CC-A) | 1.09x | 1.10x |
| r4-2e23 | 4.0 | 35.77 | 35.21 | 33.35 (fin) | 1.07x | 1.55x |
| cit-Patents | 4.4 | 8.43 | 8.64 | 8.29 (fin) | 1.02x | 1.16x |
| europe_osm | 1.1 | 47.55 | 47.54 | 48.45 (fin) | 0.98x | 0.70x |

- I due grafi con hub forti e m/n basso (as-skitter, grado massimo 35 455; in-2004, 21 869) sono le
  vittorie più grandi di tutto il benchmark, e restano 6.7x e 4.2x anche con lo stesso CSR e
  contro ecl-fix. È lo stesso meccanismo di wiki-topcats: `initWL` processa ogni hub con un warp.
- Sulle reti stradali e sui grafi geometrici sparsi vince il nostro finisher (fin-only), non la
  potatura: 1.5–2x su 2d-2e20, delaunay, USA-road-d.NY. Con lo stesso CSR il vantaggio scende a
  circa 1x o sotto (europe_osm 0.70x): sui grafi sparsi la conversione pesa quanto il calcolo.

### Varianti del budget

- PRD-CC-A rispetto a PRD-CC: media 1.01x, da 0.90x a 1.45x.
- PRD-CC-g2 rispetto a PRD-CC-A: media 0.99x, da 0.88x a 1.05x. Lo schema fisso non porta niente in
  più del budget adattivo.

## Run 2: RTX 4090 (vast.ai), 3 dicembre 2026, 5 ripetizioni

Stessa macchina della run 1. Dati dell'ambiente da `env.txt`:
- driver 595.91.07, `nvcc` 13.2 (V13.2.86), sm_89, frequenze massime 3105 MHz (SM) e 10501 MHz (memoria);
- AMD EPYC 7443; l'host ha 251 GB di RAM, il container ne vede 42.9;
- TurboGraph al commit `070d832`, ECL-MST `db9000a`.

Script `tools/prd_bench_reps.sh`, con `REPS=5` e `RUNS=5`:
- ogni ripetizione lancia un processo nuovo per configurazione, con le configurazioni alternate;
- in ogni processo si tiene il migliore di 5 calcoli;
- la prima ripetizione verifica tutti gli MST: 80 verifiche su 80 riuscite su 20 grafi;
- le ripetizioni successive non verificano.

I dati grezzi sono in `results/server-4090-run2/` (`raw.csv`, `summary.txt`, log).

Media ± deviazione standard sulle 5 ripetizioni, in ms:

| grafo | m/n | ecl-rep | ecl-fix | PRD-CC | PRD-MSF | fin-only | miglior PRD | vs ecl-rep | vs ecl-fix |
|---|---|---|---|---|---|---|---|---|---|
| grid2d-2k | 2.0 | 6.13 ± 0.17 | 6.21 ± 0.20 | 4.27 ± 0.01 | 3.95 ± 0.11 | **3.65 ± 0.09** | fin-only | 1.68x | 1.70x |
| rgg-4m-d8 | 4.0 | 5.47 ± 0.16 | 5.25 ± 0.01 | 4.72 ± 0.10 | **4.49 ± 0.12** | 4.60 ± 0.09 | MSF | 1.22x | 1.17x |
| rgg-1m-d32 | 16.0 | 2.70 ± 0.02 | **2.09 ± 0.04** | 2.14 ± 0.05 | 2.24 ± 0.06 | 3.58 ± 0.05 | CC | 1.26x | 0.98x |
| rgg-250k-d128 | 63.3 | 2.60 ± 0.09 | 1.38 ± 0.01 | **1.29 ± 0.03** | 1.52 ± 0.03 | 3.91 ± 0.03 | CC | 2.02x | 1.07x |
| er-1m-d32 | 16.0 | 3.09 ± 0.09 | 3.01 ± 0.01 | **2.41 ± 0.06** | 3.10 ± 0.10 | 6.59 ± 0.06 | CC | 1.28x | 1.25x |
| er-250k-d128 | 64.0 | 11.32 ± 0.27 | 2.28 ± 0.01 | **1.43 ± 0.04** | 1.97 ± 0.06 | 5.70 ± 0.03 | CC | 7.93x | 1.59x |
| real-pokec | 13.7 | 5.87 ± 0.01 | 5.82 ± 0.01 | 6.16 ± 0.37 | **4.97 ± 0.13** | 7.16 ± 0.06 | MSF | 1.18x | 1.17x |
| real-wiki-topcats | 14.2 | 25.23 ± 0.14 | 24.90 ± 0.38 | 5.16 ± 0.15 | **4.87 ± 0.13** | 8.52 ± 0.06 | MSF | 5.18x | 5.11x |
| real-gplus | 113.7 | 7.81 ± 0.20 | 4.65 ± 0.13 | 2.26 ± 0.22 | **2.20 ± 0.06** | 2.73 ± 0.02 | MSF | 3.56x | 2.12x |
| real-orkut | 38.1 | 49.70 ± 0.04 | 55.97 ± 0.12 | 34.28 ± 0.01 | **23.46 ± 0.34** | 32.67 ± 0.01 | MSF | 2.12x | 2.39x |
| grid2d-8k | 2.0 | 97.17 ± 0.02 | 97.18 ± 0.03 | 92.69 ± 0.08 | 80.91 ± 0.20 | **70.22 ± 0.28** | fin-only | 1.38x | 1.38x |
| rgg-16m-d8 | 4.0 | 22.27 ± 0.01 | 21.08 ± 0.01 | 21.51 ± 0.30 | 19.34 ± 0.46 | **18.32 ± 0.14** | fin-only | 1.22x | 1.15x |
| rgg-4m-d32 | 16.0 | 8.49 ± 0.01 | **7.88 ± 0.01** | 8.22 ± 0.28 | 8.46 ± 0.01 | 14.17 ± 0.10 | CC | 1.03x | 0.96x |
| rgg-1m-d128 | 63.7 | 4.41 ± 0.00 | 4.51 ± 0.01 | **4.18 ± 0.04** | 5.65 ± 0.17 | 15.78 ± 0.00 | CC | 1.06x | 1.08x |
| er-4m-d32 | 16.0 | 12.58 ± 0.02 | 13.27 ± 0.01 | **9.46 ± 0.77** | 11.79 ± 0.01 | 26.29 ± 0.01 | CC | 1.33x | 1.40x |
| er-1m-d128 | 64.0 | 45.75 ± 0.13 | 15.18 ± 0.04 | **4.65 ± 0.03** | 7.55 ± 0.21 | 24.73 ± 0.01 | CC | 9.83x | 3.26x |
| rmat-s22 | 15.3 | 22.28 ± 0.06 | 21.50 ± 0.03 | **7.59 ± 0.21** | 9.23 ± 0.30 | 20.72 ± 0.01 | CC | 2.94x | 2.83x |
| rmat-s23 | 15.4 | 34.97 ± 0.17 | 35.01 ± 0.21 | **15.51 ± 0.30** | 18.75 ± 0.48 | 39.51 ± 0.02 | CC | 2.25x | 2.26x |
| real-lj | 8.7 | 15.21 ± 0.01 | 15.26 ± 0.02 | 11.41 ± 0.10 | **9.14 ± 0.21** | 10.06 ± 0.11 | MSF | 1.66x | 1.67x |
| real-hollywood | 49.5 | 30.23 ± 0.02 | 30.30 ± 0.02 | 16.31 ± 0.06 | 17.22 ± 0.05 | **12.90 ± 0.00** | fin-only | 2.34x | 2.35x |

Note sulla run:
- il grafo stradale USA non è stato misurato: le distanze DIMACS non sono più scaricabili (404),
  e lo script ha prodotto un grafo vuoto, i cui tempi (0.01 ms) sono stati scartati. Lo script ora usa
  la copia di SuiteSparse con pesi casuali (`real-usa-road-rw`);
- i grafi `HUGE=1` (europe_osm, indochina, uk-2002) non sono stati preparati in questa run.

Osservazioni:
- Contro ecl-rep, una configurazione di PRD-MST è più veloce su tutti i 20 grafi:
  da 1.03x (rgg-4m-d32) a 9.8x (er-1m-d128).
  Contro ecl-fix, che è ECL-MST con la soglia corretta da noi, PRD-MST perde di poco su due geometrici
  con m/n = 16: 0.98x su rgg-1m-d32 e 0.96x su rgg-4m-d32.
- La deviazione standard è sotto il 3% quasi ovunque. Le eccezioni più grandi sono PRD-CC su er-4m-d32
  (8%) e su Pokec (6%): gli speedup sopra 1.1x non sono rumore.
- Sui grafi a legge di potenza vince la versione con potatura: R-MAT (2.3-2.9x, PRD-CC),
  Wikipedia (5.2x), Google+ (3.6x), Orkut (2.1x), LiveJournal (1.7x, PRD-MSF). Su questi grafi
  fin-only, cioè senza potatura, è invece vicino a ECL o più lento: su R-MAT 20.7 ms contro 22.3
  e 39.5 contro 35.0.
- Sui grafi sparsi e regolari (griglie, rgg con grado 8) e su Hollywood vince fin-only. Il vantaggio
  su ECL lì viene dall'implementazione del Borůvka, non dalla potatura.
- Sui grafi più grandi il vantaggio non scompare: grid2d-8k (128M archi) 1.38x, rmat-s23 (129M) 2.25x.
  Sugli rgg e sugli er con m/n = 16 diminuisce passando da 16M a 64M archi
  (rgg-1m-d32 1.26x → rgg-4m-d32 1.03x).

### Profilo (nsys) di ECL-MST e PRD-MSF

Su vast.ai i contatori della GPU sono disabilitati per il container (`ERR_NVGPUCTRPERM`), quindi
ncu non ha misurato niente. `tools/prd_profile_ecl.sh` è passato a `nsys`, che dà il tempo di ogni
kernel ma non i cicli per SM. I report sono in `results/server-4090-run2/results/profile-*/`.

Tempo totale dei kernel per una singola esecuzione, in ms:

| kernel ECL-MST | wiki-topcats | Pokec | Orkut |
|---|---|---|---|
| initWL\<true\> (filtro, archi leggeri) | **19.05** | 2.16 | 7.27 |
| initWL\<false\> (archi pesanti rimasti) | 3.75 | 0.66 | 2.48 |
| kernel1 + kernel2 + kernel3 (round di Borůvka) | 2.75 | 3.19 | 42.98 |
| totale | 25.6 | 6.0 | 52.7 |

| kernel PRD-MSF | wiki-topcats | Pokec | Orkut |
|---|---|---|---|
| k_split + k_filter (potatura) | 2.80 | 2.76 | 20.73 |
| finisher (k_fin_*) | 1.97 | 2.07 | 4.42 |
| totale (con k_roots e k_pivot) | 4.9 | 5.0 | 25.4 |

Cosa si vede:
- **Wikipedia.** Il primo `initWL` da solo prende 19 ms dei 25.6 totali (74%). Pokec ha quasi lo stesso
  numero di archi, ma lo stesso kernel ci mette 2.2 ms. I round di Borůvka di ECL sono invece rapidi
  su entrambi (2.8 e 3.2 ms).
- `initWL` assegna un vertice a ogni thread. I vertici con grado ≥ 4 li scorre un warp intero,
  32 archi per iterazione, uno alla volta all'interno del warp; ogni arco accettato fa un
  `atomicAdd` sullo stesso contatore globale (`ECL-MST_10.cu`, righe 166-215). Il vertice
  di grado 238 342 di Wikipedia richiede quindi circa 7 450 iterazioni in sequenza in un solo
  warp, e il kernel non finisce prima di quel warp. Su Pokec il grado massimo è 14 854, circa 460
  iterazioni.
- Questo è coerente con l'ipotesi dello sbilanciamento (Wikipedia ha 21 vertici con grado > 32 768,
  Pokec nessuno), ma senza ncu la misura per SM manca. Va confermata su una macchina con i
  contatori abilitati, con `sm__cycles_active.max` contro `.avg`.
- **Orkut.** Qui il costo di ECL sono i round di Borůvka sulla lista di lavoro: 43 ms su 52.7.
  Il filtro di ECL lascia troppi archi ai round. PRD-MSF spende 20.7 ms nella potatura e
  solo 4.4 ms nel finisher.
- PRD-MST è centrato sugli archi: ogni thread prende un arco della lista. Il grado massimo quindi
  non pesa: i tempi su Wikipedia e Pokec sono uguali (4.9 e 5.0 ms).

### cuGraph (parziale)

`tools/prd_cugraph.sh` al commit `bc43384`, stessa macchina della run 2:
- cuGraph 26.10 (pacchetti cu13, RAFT 26.10), Python 3.12;
- `cugraph.minimum_spanning_tree`, che usa il Borůvka di RAFT, non ECL-MST;
- pesi passati come float64;
- 5 processi, in ciascuno la migliore di 5 chiamate;
- il tempo misurato è la sola chiamata MST, senza la costruzione del grafo cuGraph;
- tutte le verifiche della prima ripetizione sono riuscite (peso e numero di archi uguali a quelli di Kruskal).

La run era ancora in corso quando abbiamo salvato. I valori sono la migliore delle ripetizioni
viste, in ms; ECL-MST e PRD-MST sono le medie della run 2.

| grafo | cuGraph MST | costruzione Graph | ecl-rep | miglior PRD | cuGraph / PRD |
|---|---|---|---|---|---|
| grid2d-2k | 156.5 | 111 | 6.13 | 3.65 | 43x |
| rgg-4m-d8 | 172.0 | 194 | 5.47 | 4.49 | 38x |
| rgg-1m-d32 | 77.6 | 191 | 2.70 | 2.14 | 36x |
| rgg-250k-d128 | 57.6 | 187 | 2.60 | 1.29 | 45x |
| er-1m-d32 | 80.5 | 192 | 3.09 | 2.41 | 33x |
| er-250k-d128 | 62.2 | 192 | 11.32 | 1.43 | 43x |
| real-pokec | 113.4 | 254 | 5.87 | 4.97 | 23x |
| real-wiki-topcats | 189.5 | 282 | 25.23 | 4.87 | 39x |
| real-gplus | 49.7 | 150 | 7.81 | 2.20 | 23x |
| real-orkut | 294.8 | 1134 | 49.70 | 23.46 | 13x |
| grid2d-8k (3 ripetizioni) | 2010.1 | 1298 | 97.17 | 70.22 | 29x |

Da verificare prima di usarli: il tempo della chiamata Python può includere conversioni interne,
la rinumerazione dei vertici e la costruzione del grafo di uscita, oltre ai kernel dell'MST.
Serve un profilo nsys della chiamata, per esempio su Orkut, per riportare anche il tempo dei soli
kernel. Mancano i grafi da 64M archi in poi, LiveJournal e Hollywood.

## Run 1: NVIDIA GeForce RTX 4090 (vast.ai), 3-4 dicembre 2026

Macchina: istanza vast.ai, 1x RTX 4090 24 GB (Ada, sm_89), immagine
`nvidia/cuda` devel. Script: `tools/ec2_prd_bench.sh` al commit `49488d1` del branch
`prd-mst`, `RUNS=5`.

- GPU: RTX 4090, 24 GB, banda memoria misurata da vast.ai 879.5 GB/s, PCIe 4.0 x8 (13 GB/s)
- driver 595.91.07 (fino a CUDA 13.2); `nvcc` 13.2 (V13.2.86, da `env.txt` della run 2)
- CPU host: AMD EPYC 7443 (24 core), 8 vCPU assegnate su 48; RAM 42.9 GB
- la CPU conta solo per le verifiche e le conversioni: i tempi in tabella sono sulla GPU

| grafo | m/n | ecl-once | ecl-rep | ecl-fix | PRD-CC | PRD-MSF | fin-only | verifiche |
|---|---|---|---|---|---|---|---|---|
| grid2d-2k | 2.0 | 6.7 | 6.5 | 6.1 | 4.3 | 4.2 | **3.8** | 3/3 ecl, 2/2 prd |
| rgg-4m-d8 | 4.0 | 5.9 | 5.3 | 5.6 | 4.9 | 4.7 | **4.6** | 3/3 ecl, 2/2 prd |
| rgg-1m-d32 | 16.0 | 3.0 | 2.7 | **2.1** | 2.2 | 2.4 | 3.7 | 3/3 ecl, 2/2 prd |
| rgg-250k-d128 | 63.3 | 3.0 | 2.7 | **1.4** | **1.4** | 1.6 | 4.0 | 3/3 ecl, 2/2 prd |
| er-1m-d32 | 16.0 | 3.6 | 3.0 | 3.0 | **2.5** | 3.3 | 6.7 | 3/3 ecl, 2/2 prd |
| er-250k-d128 | 64.0 | 12.2 | 11.9 | 2.4 | **1.5** | 2.1 | 5.8 | 3/3 ecl, 2/2 prd |
| real-pokec | 13.7 | 6.6 | 5.9 | 5.8 | 5.9 | **5.2** | 7.3 | 3/3 ecl, 2/2 prd |
| real-wiki-topcats | 14.2 | 25.6 | 25.0 | 24.7 | 5.9 | **5.1** | 8.5 | 3/3 ecl, 2/2 prd |
| real-gplus | 113.7 | 8.4 | 7.6 | 4.7 | **2.2** | 2.3 | 2.8 | 3/3 ecl, 2/2 prd |
| real-orkut | 38.1 | 53.9 | 49.7 | 55.8 | 34.3 | **24.2** | 32.7 | 3/3 ecl, 2/2 prd |

Speedup del miglior PRD su ecl-rep (e su ecl-fix):

| grafo | miglior PRD | vs ecl-rep | vs ecl-fix |
|---|---|---|---|
| grid2d-2k | fin-only | 1.71x | 1.61x |
| rgg-4m-d8 | fin-only | 1.15x | 1.22x |
| rgg-1m-d32 | CC | 1.23x | 0.95x |
| rgg-250k-d128 | CC | 1.93x | 1.00x |
| er-1m-d32 | CC | 1.20x | 1.20x |
| er-250k-d128 | CC | 7.93x | 1.60x |
| real-pokec | MSF | 1.13x | 1.12x |
| real-wiki-topcats | MSF | 4.90x | 4.84x |
| real-gplus | CC | 3.45x | 2.14x |
| real-orkut | MSF | 2.05x | 2.31x |

Osservazioni:
- PRD-MST batte ECL-MST (ecl-rep) su tutti i 10 grafi, da 1.13x (Pokec) a 7.9x.
- Sul grafo più grande (Orkut, 117M archi, tempi più lunghi e quindi meno rumorosi) il vantaggio è 2.05x.
- Su wiki-topcats ECL-MST impiega 25 ms contro i ~6 di Pokec, di dimensioni simili; sulla GTX 750
  i due tempi erano uguali (~177 ms). Ipotesi da verificare con un profilo: sbilanciamento del
  carico nella scansione del CSR per vertice sui nodi con grado altissimo, assente nella lista
  di archi di PRD.
- La correzione della soglia (ecl-fix) chiude il distacco sui geometrici densi, non sui grafi reali.
- PRD-CC (solo componenti) batte PRD-MSF su 5 grafi su 10 (i densi sintetici e Google+);
  PRD-MSF vince su Pokec, Wikipedia e Orkut.
- Molti tempi sono di 1.5-6 ms: differenze di pochi decimi sono vicine al rumore e ai costi
  fissi di lancio. Servono ripetizioni della run e grafi più grandi.

## Run 0: NVIDIA GeForce GTX 750 (locale), 2-3 dicembre 2026

Windows 10, CUDA 11.4, sm_52, 4 SM, 2 GB. Stesse configurazioni, ECL-MST compilato per
sm_52 (ecl-rep); dettagli e altre tabelle in `cuda/README.md`.

| grafo | ecl-rep | ecl-fix | PRD-CC | PRD-MSF | fin-only |
|---|---|---|---|---|---|
| grid2d-2k | 93.5 | 94.0 | 63.8 | 52.7 | **44.4** |
| rgg-4m-d8 | 156.8 | 135.9 | 71.1 | 60.4 | **53.0** |
| rgg-1m-d32 | 76.9 | 70.4 | **34.7** | 38.1 | 53.7 |
| rgg-250k-d128 | 62.1 | 37.0 | **17.7** | 26.4 | 58.8 |
| er-1m-d32 | 111.1 | 109.4 | **67.6** | 82.7 | 187.0 |
| er-250k-d128 | 209.2 | 51.4 | **22.9** | 36.6 | 115.4 |
| real-pokec | 177.0 | 176.1 | 177.0 | **118.4** | 194.8 |
| real-wiki-topcats | 177.5 | 175.9 | 131.0 | **96.9** | 181.5 |
| real-gplus (parziale: 64 485 vertici, 8.3M archi) | 46.2 | 48.2 | 24.7 | **21.5** | 26.3 |

I tempi di PRD-CC della run 0 sono precedenti all'hooking con coda per warp (`afb44cd`),
tranne Pokec e Wikipedia; con quel commit PRD-CC migliora del 3-16%.

## Da fare per il paper

- rimisurare hub-mawi-rw (fallito nella run 4) e misurare USA-road-d.USA e gli altri grafi hub;
- capire perché su kron_g500-logn21 la potatura non rende (fin-only 1.81x meglio di PRD-CC-A), e se
  la regola può accorgersene senza misurare (vertici isolati, numero di componenti, hub);
- la zona m/n ≈ 4: r4-2e23 e cit-Patents vogliono la potatura, rgg-d8 no;
- conversione CSR → lista di archi fusa con il primo round (pivot e divisione leggeri/pesanti nella
  stessa passata, come `initWL` fa con la soglia): oggi `-csr` è un passo a parte;
- pesi: stesse topologie con pesi Jaccard e casuali; sugli 8 grafi ECL pesati, pesi originali
  contro casuali (`gen_egr out egr IN random`); un grafo con molti pesi uguali;
- tempo totale con le copie host ↔ GPU, come la colonna "ECL-MST memcpy" del paper ECL;
- profilo ncu (cicli per SM) di `initWL` di ECL-MST su una macchina con i contatori abilitati
  (EC2 o una GPU propria): il profilo nsys della run 2 indica lo sbilanciamento, ma non lo misura;
- grafi reali molto grandi (`HUGE=1`: europe_osm, indochina-2004, uk-2002) e la rete stradale USA;
- cuGraph: completare la run (`tools/prd_cugraph.sh`) e separare con nsys il tempo dei kernel da quello della libreria;
- un'altra GPU (A100 o L4) e un confronto con GBBS (CPU);
- PRD-MSF è lo schema di GBBS (MSF dei leggeri, filtro dei pesanti, più round) sulla GPU: il contributo
  da presentare come nuovo è PRD-CC (solo componenti connesse dei leggeri, potatura ripetuta dei pesanti);
  la sua novità va verificata nella letteratura;
- ricerca bibliografica da completare: tesi di Zhou (KIT 2017), lavori MST su GPU 2024-2026 (vedi il report in questa cartella).
