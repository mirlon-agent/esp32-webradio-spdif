# Architecture

```mermaid
flowchart LR
  subgraph net[net task · prio 5]
    H[esp_http_client<br/>HTTP + ICY] --> D[libhelix MP3]
  end
  D -->|PCM 16 bit stéréo| R[(ring buffer<br/>décodé · 64–256 KiB)]
  subgraph out[spdif task · prio 9]
    R --> E[codeur biphase-mark<br/>IEC 60958]
    E --> I[I2S TX · 128 × fs]
  end
  I --> P[GPIO 4] -->|coax| DAC[DAC / ampli]

  W[web server :80] -->|commandes| C[état player]
  C --> net
  B[boutons] --> C
```

## Modules

| Fichier | Rôle |
|---|---|
| `app_main.c` | séquence de démarrage |
| `settings.c` | wrapper NVS (clé/valeur + blobs) |
| `stations.c` | liste des stations, presets FIP, persistance |
| `wifi.c` | station mode, point d'accès de secours, reconnexion, scan |
| `http_stream.c` | client HTTP streaming : redirections, ICY, résolution `.m3u`/`.pls` |
| `mp3_dec.c` | encapsulation de libhelix-mp3 (recherche de sync, ID3, resynchronisation) |
| `player.c` | machine à états, tampon circulaire PCM, deux tâches |
| `spdif_bmc.c` | **codeur biphase-mark pur C, testé hors cible** |
| `spdif_out.c` | configuration I2S au bon débit, écriture DMA, silence |
| `web_server.c` | UI embarquée + API REST |
| `buttons.c` | 3 boutons avec anti-rebond |

## La partie délicate : sortir du S/PDIF par I2S

Un flux IEC 60958 (S/PDIF « consumer ») est une suite de **cellules** :

- 1 trame audio = 2 sous-trames (gauche, droite) = 64 temps de bit ;
- chaque temps de bit = **2 cellules** (codage biphase-mark : une transition au
  début du bit, plus une au milieu si le bit vaut 1) ;
- donc 128 cellules par trame, soit **128 × fs cellules par seconde**
  → 5,6448 MHz à 44,1 kHz.

L'astuce : configurer l'I2S en maître, **deux slots de 32 bits**, à la fréquence
`2 × fs`. Le pilote calcule alors

```
bclk = sample_rate × total_slot × slot_bit_width = (2 × fs) × 2 × 32 = 128 × fs
```

c'est-à-dire exactement le débit des cellules. Une paire de slots de 32 bits
transporte 64 cellules, donc **4 mots de 32 bits = 128 cellules = une trame
complète** : `spdif_bmc_frame()` produit directement `uint32_t out[4]`.

Aucune broche BCLK ni WS n'est nécessaire : `I2S_GPIO_UNUSED` est accepté pour
les deux, seul `dout` compte. Le périphérique I2S sert ici de simple
« sérialiseur cadencé à 5,6 MHz ».

### Contenu d'une sous-trame

| Champ | Bits | Valeur utilisée |
|---|---|---|
| préambule | 4 temps de bit | X (gauche), Y (droite), Z (début de bloc, toutes les 192 trames) |
| audio | 24 | échantillon 16 bits justifié à gauche |
| V | 1 | 0 (valide implicite) |
| U | 1 | 0 |
| C | 1 | bit *n* du bloc de 192 bits de *channel status* |
| P | 1 | parité paire sur les 28 bits précédents |

Le *channel status* est un consommateur standard : audio PCM, deux canaux,
sans préaccentuation, copie autorisée, et surtout **le code de fréquence
d'échantillonnage** aux bits 20–23 (0 = 44,1 kHz, 2 = 48 kHz…). Certains DAC
refusent de verrouiller sans ce champ correct : il est donc généré pour de vrai,
et le codeur est réinitialisé quand la fréquence change.

### Horloge

Ni le S3 ni le C3 n'ont d'APLL. Le débit est obtenu par division fractionnaire
de la PLL 160 MHz (ou 240 MHz sur S3), ce qui donne la bonne fréquence moyenne
avec un jitter de quelques ns, très en dessous de ce qu'un récepteur tolère
(0,25 UI = ~44 ns).

## Flux et latence

- `http_stream_read()` ne rend que de l'audio : le reader extrait les blocs de
  métadonnées ICY (`icy-metaint`) et en tire le titre en cours.
- Le décodeur MP3 travaille sur un tampon interne de 8 Ko : il cherche le mot de
  synchronisation, saute les tags ID3v2, et se resynchronise en jetant un octet
  quand une erreur persiste.
- Le PCM décodé est poussé dans un anneau lock-free (un producteur, un
  consommateur). La lecture démarre quand 20 % du tampon sont remplis : environ
  0,3 s de latence au démarrage, puis 1,5 s de tolérance aux coupures WiFi avec
  256 Ko.
- En cas de manque de données, la tâche de sortie **écrit du silence** : le
  DAC reste verrouillé, pas de clic. Les coupures sont comptées et affichées.
- Coupure réseau : reconnexion automatique après 2 s (`reconnects` dans l'UI).

## Tâches

| Tâche | Prio | Pile | Rôle |
|---|---|---|---|
| `player` | 5 | 8 Ko | HTTP → décodeur → anneau |
| `spdif_out` | 9 | 4 Ko | anneau → I2S, silence sur underrun |
| `httpd` | 5 | 6 Ko | UI + API |
| `buttons` | 3 | 3 Ko | anti-rebond 30 ms, scrutation 10 ms |
