# esp32-webradio-spdif

[![build](https://github.com/mirlon-agent/esp32-webradio-spdif/actions/workflows/build.yml/badge.svg)](https://github.com/mirlon-agent/esp32-webradio-spdif/actions/workflows/build.yml)

Lecteur de webradios réseau : un ESP32 se connecte au WiFi, télécharge un flux
MP3 (Icecast/Shoutcast), le décode et le renvoie **sur une seule broche, au
format S/PDIF coaxial (IEC 60958)**, directement dans un DAC, un ampli HC ou une
entrée numérique de chaîne hi-fi.

Tout se pilote depuis une page web embarquée : liste de stations enregistrée en
flash, ajout/suppression/réordonnancement, volume, titre du morceau en cours
(métadonnées ICY), état du tampon, changement de réseau WiFi.

Les 13 webradios FIP (dont **FIP Culte**) sont préchargées au premier démarrage.

```
   WiFi ──► HTTP/ICY ──► décodeur MP3 ──► tampon PCM ──► codeur biphase-mark
                                                         ──► I2S ──► GPIO ──► coax
```

---

## 1. Matériel

### Le point important : C3 ou S3 ?

La demande initiale parlait d'un **ESP32-C3 avec 16 Mo de RAM et 8 Mo de PSRAM**.
Cette combinaison n'existe pas : l'ESP32-C3 n'a **aucune interface PSRAM** et
seulement **400 Ko de SRAM** interne. Un module « 16 Mo de flash + 8 Mo de
PSRAM » est un **ESP32-S3-WROOM-1-N16R8**.

Le firmware est écrit pour les deux cibles :

| | ESP32-S3 (recommandé) | ESP32-C3 |
|---|---|---|
| RAM utile | 512 Ko interne + 8 Mo PSRAM | 400 Ko interne, pas de PSRAM |
| Tampon anti-coupure | 256 Ko (≈1,5 s) | 64 Ko (≈0,37 s) |
| Horloge I2S | PLL 160/240 MHz, diviseur fractionnaire | idem |
| Verdict | confortable | fonctionne, mais peu de marge |

Ce qui coûte de la mémoire : la pile TLS (~70 Ko par connexion HTTPS) et le
décodeur MP3 (~20 Ko). En HTTP simple et MP3, un C3 suffit ; en HTTPS, la marge
devient mince. **Le S3 est donc la cible par défaut.**

Flash : 4 Mo minimum (deux partitions OTA de 1,875 Mo). 16 Mo laissent de la
place pour plus tard.

### Broches par défaut

| Fonction | GPIO (S3 et C3) | Remarque |
|---|---|---|
| Sortie S/PDIF | **GPIO 4** | une seule broche, 5,6 MHz |
| Bouton précédent | GPIO 5 | vers GND, actif bas |
| Bouton lecture/pause | GPIO 6 | vers GND, actif bas |
| Bouton suivant | GPIO 7 | vers GND, actif bas |

Tout est modifiable dans `idf.py menuconfig` → *WebRadio S/PDIF*. Les boutons se
désactivent (`CONFIG_WEBRADIO_BUTTONS`). Sur une carte nue, les entrées ont un
pull-up interne : rien ne flotte, aucun bouton n'est « appuyé ».

### Câblage de la sortie coaxiale

Un GPIO 3,3 V ne se branche pas tel quel sur une entrée S/PDIF : il faut
atténuer à ~0,5 V crête-à-crête et supprimer la composante continue du signal
biphase (qui, lui, n'est pas centré sur 0 V).

```
                       330 Ω            100 nF
  GPIO 4 ───────────────/\/\/\──────────┬──||──┬───────────────  pointe du RCA
                                        │      │
                                       GND    75 Ω
                                               │
                                              GND ─────────────  tresse du RCA
```

- 330 Ω + 75 Ω forment un diviseur : 3,3 V → ~0,6 Vpp, proche de la norme.
- Le 100 nF recentre le signal autour de 0 V (obligatoire : le récepteur attend
  un signal alternatif).
- Câble court (< 1 m) : l'impédance n'est pas vraiment 75 Ω, mais tous les DAC
  du marché verrouillent sans problème. Pour une vraie sortie, ajouter un
  transformateur d'isolement 1:1 (type SC944-05) en série : cela met aussi fin
  aux boucles de masse.
- Variante optique : la même broche attaque un émetteur TOSLINK (PLT133/T8) à
  la place du réseau RC — isolation galvanique gratuite.

Brancher la sortie sur une entrée coaxiale d'ampli ou de DAC, pas sur une entrée
analogique.

---

## 2. Compiler et flasher

Prérequis : ESP-IDF **v5.2 ou plus récent** (testé avec v5.5.6).

```sh
. $IDF_PATH/export.sh

idf.py set-target esp32s3          # ou esp32c3
idf.py menuconfig                  # broches, WiFi, taille des tampons
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

Les réglages par défaut sont répartis en trois fichiers, appliqués
automatiquement par `idf.py set-target` :

- `sdkconfig.defaults` : commun (FreeRTOS 1 kHz, tas, TLS, HTTP) ;
- `sdkconfig.defaults.esp32s3` : S3-N16R8, flash 16 Mo, PSRAM octale, tampon
  256 Ko ;
- `sdkconfig.defaults.esp32c3` : C3, flash 4 Mo, tampon 64 Ko.

Pour un module à PSRAM *quad* (N8R2, N16R2…), passer `CONFIG_SPIRAM_MODE_QUAD=y`
et `CONFIG_SPIRAM_MODE_OCT=n`, sinon la carte redémarre en boucle.

Tests unitaires du codeur S/PDIF (sur l'ordinateur, sans ESP-IDF) :

```sh
./test/run_host_tests.sh
```

---

## 3. Utilisation

### Premier démarrage

Sans identifiants WiFi enregistrés, la carte démarre en **point d'accès de
configuration** :

1. se connecter au réseau `WebRadio-Setup` (mot de passe vide par défaut) ;
2. ouvrir <http://192.168.4.1> ;
3. *Réseau WiFi* → choisir le réseau (bouton « Voir les réseaux »), saisir le
   mot de passe, « Enregistrer ».

La carte redémarre sa connexion. Ensuite l'interface est sur
`http://webradio.local` (mDNS) ou sur l'IP affichée dans le moniteur série.

Alternative sans interface : `idf.py menuconfig` ne stocke pas le WiFi, mais on
peut passer par l'API (voir plus bas) ou `idf.py -p … erase-flash` pour
repartir de zéro.

### Écouter

- ▶ / ⏸, ⏮ / ⏭ sur la page, ou les trois boutons physiques.
- La liste des stations se réordonne avec ↑ / ↓ et se modifie en un clic.
- Le champ « URL du flux » accepte une URL directe (`http://…/flux.mp3`) ou une
  playlist `.m3u` / `.pls`, résolue automatiquement. Les manifestes HLS `.m3u8`
  ne sont **pas** gérés (il faut l'URL du *mount* MP3).

Exemples d'URL acceptées :

```
http://icecast.radiofrance.fr/fipcultes-midfi.mp3?id=radiofrance
http://icecast.radiofrance.fr/fip-midfi.mp3?id=radiofrance
https://icecast.radiofrance.fr/fip-hifi.aac?id=radiofrance   (AAC : non décodé)
```

Le décodeur embarqué est **MP3** (helix). Les flux AAC/HE-AAC/Ogg ne sont pas
lus : utiliser le *mount* MP3 de la station.

### API REST (port 80)

| Méthode | Route | Corps |
|---|---|---|
| GET | `/api/state` | – |
| GET | `/api/stations` | – |
| POST | `/api/stations` | `{"name":"…","url":"…"}` |
| POST | `/api/stations/update` | `{"id":3,"name":"…","url":"…"}` |
| POST | `/api/stations/delete` | `{"id":3}` |
| POST | `/api/stations/move` | `{"id":3,"delta":-1}` |
| POST | `/api/play` | `{"id":3}` |
| POST | `/api/stop` | – |
| POST | `/api/next` | `{"delta":1}` |
| POST | `/api/volume` | `{"volume":0..100}` |
| POST | `/api/wifi` | `{"ssid":"…","password":"…"}` |
| POST | `/api/wifi/reset` | – |
| GET | `/api/scan` | – |

```sh
curl -X POST http://webradio.local/api/play -d '{"id":1}'
curl http://webradio.local/api/state
```

---

## 4. Comment ça marche

Voir [docs/architecture.md](docs/architecture.md) pour le détail, et
[docs/troubleshooting.md](docs/troubleshooting.md) en cas de problème. En résumé :

- **Sortie S/PDIF** : l'I2S est configuré avec deux slots de 32 bits à
  `2 × fs`, soit une horloge de bits de `128 × fs` (5,6448 MHz à 44,1 kHz) —
  exactement le débit des cellules d'un flux IEC 60958. Chaque échantillon est
  transformé en 4 mots de 32 bits (code biphase-mark, préambules X/Y/Z, bit de
  parité, bloc de *channel status* de 192 trames) et poussé dans le DMA. Aucune
  broche BCLK/WS n'est nécessaire.
- **Silence numérique** : quand le tampon se vide, la carte continue d'émettre
  des zéros. L'horloge ne s'arrête jamais, donc le DAC ne décroche pas et ne
  clique pas.
- **Découplage réseau/audio** : une tâche réseau (HTTP → décodeur) et une tâche
  de sortie (tampon → I2S) communiquent par un tampon circulaire de PCM. Le
  démarrage attend ~20 % du tampon, d'où ~0,3 s de latence.

---

## 5. Ce qui est vérifié, ce qui ne l'est pas

Honnêtement :

- ✅ **Compile et lie** pour `esp32s3` et `esp32c3` (ESP-IDF v5.5.6), avec les
  tailles de partitions fournies.
- ✅ **Codeur S/PDIF testé sur l'ordinateur** (`test/run_host_tests.sh`) :
  convention biphase recoupée avec une implémentation de référence connue,
  aller-retour encodage → décodage indépendant (échantillons, parité,
  préambules, bloc de 192 trames, bits de fréquence d'échantillonnage).
- ⚠️ **Pas encore validé sur une carte réelle** : le matériel n'était pas
  disponible au moment de l'écriture. Les points à surveiller au premier
  essai : la broche S/PDIF choisie (elle doit être libre, non strapping), le
  circuit RC d'atténuation, et le verrouillage du DAC à 44,1 kHz.
- ⚠️ **Horloge** : ni le S3 ni le C3 n'ont d'APLL ; les 5,6448 MHz sont obtenus
  par division fractionnaire de la PLL 160 MHz. Le jitter qui en résulte est
  très inférieur à la tolérance IEC 60958, mais c'est le premier suspect si un
  DAC particulier refuse de verrouiller — dans ce cas, tester avec un autre
  convertisseur avant de soupçonner le code.

## 6. Pistes

- Décodeur AAC (flux « hifi » 192 kb/s de FIP).
- Sortie I2S directe (PCM5102) en option de compilation.
- Enregistrement sur carte SD, écran OLED, télécommande IR.
- OTA depuis la page web (`app_update` est déjà dans les dépendances).

## Licence

MIT — voir [LICENSE](LICENSE).
