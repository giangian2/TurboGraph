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
| real-orkut | SNAP com-Orkut | ~3.07 M | ~117 M | 38.1 |

(Il conteggio esatto di Orkut è nell'output di conversione della run: da riportare.)

## Run 1: NVIDIA GeForce RTX 4090 (vast.ai), 3-4 dicembre 2026

Macchina: istanza vast.ai, 1x RTX 4090 24 GB (Ada, sm_89), immagine
`nvidia/cuda` devel. Script: `tools/ec2_prd_bench.sh` al commit `49488d1` del branch
`prd-mst`, `RUNS=5`.

- GPU: RTX 4090, 24 GB, banda memoria misurata da vast.ai 879.5 GB/s, PCIe 4.0 x8 (13 GB/s)
- driver: supporta fino a CUDA 13.2; toolkit `nvcc` dell'immagine: 13.x (la build ha richiesto
  la correzione per `clockRate`); versione esatta da `nvcc --version`: _da completare_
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

- profilo di ECL-MST su wiki-topcats (ipotesi dello sbilanciamento);
- grafi più grandi su GPU da 24 GB: Hollywood (57M archi), sintetici 4-8x più grandi;
- 2-3 ripetizioni complete della run, con media e deviazione;
- un'altra GPU (A100 o L4) e un confronto con GBBS (CPU) e cuGraph;
- ricerca bibliografica da completare: tesi di Zhou (KIT 2017), lavori MST su GPU 2024-2026 (vedi il report in questa cartella).
