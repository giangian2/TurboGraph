# PRD-MST contro ECL-MST: risultati sperimentali

Tempi in millisecondi, solo calcolo sulla GPU (grafo già in memoria GPU, come misura
ECL-MST stesso), migliore di 5 esecuzioni nello stesso processo. Ogni MST è verificato:
ECL-MST contro il proprio MST sulla CPU ("all good"), PRD-MST contro Kruskal (peso e
numero di archi).

## Configurazioni misurate

| colonna | cosa è | comando |
|---|---|---|
| ecl-once | ECL-MST ufficiale, un calcolo per processo (come nel paper SC'23) | `ecl-once G` |
| ecl-rep | ECL-MST ufficiale, 5 calcoli nello stesso processo, migliore tenuto: **il riferimento** | `ecl-rep G` |
| ecl-fix | ecl-rep con 256 campioni per la soglia del filtro invece di 20 | `ecl-fix G` |
| PRD-CC | PRD-MST, parte leggera con le sole componenti connesse | `prd_mst G -c 1.5 -t 0.2 -r 5` |
| PRD-MSF | PRD-MST, parte leggera risolta con il suo MSF (schema GBBS/ECL-MST) | `prd_mst G -m msf -c 1.5 -t 0.2 -r 5` |
| fin-only | solo il Borůvka finale di PRD-MST, nessuna potatura | `prd_mst G -t 2 -r 5` |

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

- profilo ncu (cicli per SM) di `initWL` di ECL-MST su una macchina con i contatori abilitati
  (EC2 o una GPU propria): il profilo nsys della run 2 indica lo sbilanciamento, ma non lo misura;
- grafi reali molto grandi (`HUGE=1`: europe_osm, indochina-2004, uk-2002) e la rete stradale USA;
- cuGraph: completare la run (`tools/prd_cugraph.sh`) e separare con nsys il tempo dei kernel da quello della libreria;
- un'altra GPU (A100 o L4) e un confronto con GBBS (CPU);
- PRD-MSF è lo schema di GBBS (MSF dei leggeri, filtro dei pesanti, più round) sulla GPU: il contributo
  da presentare come nuovo è PRD-CC (solo componenti connesse dei leggeri, potatura ripetuta dei pesanti);
  la sua novità va verificata nella letteratura;
- ricerca bibliografica da completare: tesi di Zhou (KIT 2017), lavori MST su GPU 2024-2026 (vedi il report in questa cartella).
