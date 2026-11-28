# esp32-webradio-spdif

[![build](https://github.com/mirlon-agent/esp32-webradio-spdif/actions/workflows/build.yml/badge.svg)](https://github.com/mirlon-agent/esp32-webradio-spdif/actions/workflows/build.yml)

Lecteur de webradios réseau : un **ESP32-S3** se connecte au WiFi, télécharge un
flux MP3 (Icecast/Shoutcast), le décode et le renvoie **sur une seule broche, au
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

### Carte visée

**ESP32-S3-WROOM-1-N16R8** — 16 Mo de flash et 8 Mo de PSRAM *octale*. C'est le
module de la plupart des cartes de dev « ESP32-S3 N16R8 » (DevKitC-1, YD-ESP32-S3,
etc.).

- 8 Mo de PSRAM : les tampons audio (256 Ko) et la pile TLS y sont placés, ce qui
  laisse la SRAM interne au WiFi et au décodeur.
- 16 Mo de flash : deux partitions OTA de 4 Mo plus 1 Mo de réserve.
- Cible unique du projet : `esp32s3`. Le C3 n'est pas supporté (pas de PSRAM,
  aucun intérêt ici).

Pour un module à PSRAM *quad* (N8R2, N16R2…), passer `CONFIG_SPIRAM_MODE_QUAD=y`
et `CONFIG_SPIRAM_MODE_OCT=n`, sinon la carte redémarre en boucle.

### Broches par défaut

| Fonction | GPIO | Remarque |
|---|---|---|
| Sortie S/PDIF | **GPIO 4** | une seule broche, 5,6 MHz |
| Bouton précédent | GPIO 5 | vers GND, actif bas |
| Bouton lecture/pause | GPIO 6 | vers GND, actif bas |
| Bouton suivant | GPIO 7 | vers GND, actif bas |

Tout est modifiable dans `idf.py menuconfig` → *WebRadio S/PDIF*. Les boutons se
désactivent (`CONFIG_WEBRADIO_BUTTONS`). Sur une carte nue, les entrées ont un
pull-up interne : rien ne flotte, aucun bouton n'est « appuyé ».

À éviter sur S3 : 19/20 (USB), 26–32 (flash/PSRAM octale), 0/3/45/46 (strapping).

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

Détails, variante optique TOSLINK et liste de courses : [docs/hardware.md](docs/hardware.md).

---

## 2. Compiler et flasher

Prérequis : **ESP-IDF v5.2 ou plus récent** (validé avec v5.5.6) et une carte
ESP32-S3 en USB. Le projet cible `esp32s3` uniquement.

### 2.1 En ligne de commande

```sh
. $IDF_PATH/export.sh          # Windows : %IDF_PATH%\export.bat

idf.py set-target esp32s3      # à faire une seule fois
idf.py menuconfig              # broches, WiFi, taille des tampons (optionnel)
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

Sur macOS le port est `/dev/cu.usbserial-*`, sur Windows `COM3`, etc.
`Ctrl+]` quitte le moniteur.

`sdkconfig.defaults` contient le profil N16R8 (flash 16 Mo, PSRAM octale,
**tableau de partitions `partitions_16mb.csv`**, tampon PCM de 256 Ko) et il est
appliqué automatiquement — mais **seulement quand `sdkconfig` est créé**.

⚠️ Si un `sdkconfig` existe déjà (build précédent, autre cible, extension VS Code
configurée avant), les réglages du profil sont ignorés et vous tomberez sur les
erreurs classiques : `Failed to resolve component 'json'`, `max_open_sockets is
too large`, ou `Image length 1142576 doesn't fit in partition length 1048576`.
Le remède est toujours le même :

```sh
rm sdkconfig && idf.py set-target esp32s3
```

Vérification en trois lignes :

```sh
grep -E "PARTITION_TABLE|ESPTOOLPY_FLASHSIZE|LWIP_MAX_SOCKETS" sdkconfig
```

Tests unitaires du codeur S/PDIF (sur l'ordinateur, sans ESP-IDF ni carte) :

```sh
./test/run_host_tests.sh
```

### 2.2 Depuis VS Code

1. **Installer l'extension** `ESP-IDF` (éditeur : Espressif Systems) dans VS Code.
2. **Configurer l'environnement** : `Ctrl+Shift+P` → **ESP-IDF: Configure ESP-IDF
   extension**.
   - *Express* : l'extension télécharge ESP-IDF et les outils (le plus simple).
   - *Use existing setup* : si ESP-IDF est déjà installé, indiquer le dossier
     ESP-IDF (ex. `~/esp/esp-idf`), le dossier d'outils (`~/.espressif`) et
     l'interpréteur Python du venv ESP-IDF.
   - Sur Windows, l'installeur ESP-IDF fourni par Espressif fait la même chose.
3. **Ouvrir le projet** : `File > Open Folder…` sur le dossier du dépôt.
4. **Choisir la cible** : dans la barre d'état en bas, cliquer sur l'icône de puce
   (ou `Ctrl+Shift+P` → **ESP-IDF: Set Espressif Device Target**) et choisir
   `esp32s3`. Équivalent terminal : `idf.py set-target esp32s3`.
5. **Régler les options** (facultatif) : `Ctrl+Shift+P` → **ESP-IDF: SDK
   Configuration Editor (menuconfig)** → section *WebRadio S/PDIF*.
6. **Compiler** : icône engrenage dans la barre d'état, ou `Ctrl+Shift+P` →
   **ESP-IDF: Build your project** (`Ctrl+E B`).
7. **Choisir le port série** : barre d'état, à côté de l'icône de prise (sur
   Linux, ajouter l'utilisateur au groupe `dialout` et se reconnecter).
8. **Flasher puis surveiller** : `Ctrl+Shift+P` → **ESP-IDF: Build, Flash and
   Start a Monitor on your device** — ou séparément ⚡ *Flash* puis 📺 *Monitor*.
   Débit 460800 bauds pour le flash, 115200 pour le moniteur.

À savoir :

- L'extension écrit `sdkconfig`, `compile_commands.json` et un dossier `.vscode/`
  à la première compilation ; ils sont déjà dans `.gitignore`.
- Si vous aviez déjà compilé pour une autre cible, `ESP-IDF: Full Clean` puis
  re-sélection de `esp32s3` évite les erreurs de cache.
- Les commandes `idf.py` restent disponibles dans le terminal intégré après
  configuration de l'extension.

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

Pour repartir de zéro : `idf.py -p PORT erase-flash` puis reflasher.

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

Un petit client en ligne de commande est fourni :

```sh
./tools/ctl.sh http://webradio.local list
./tools/ctl.sh http://webradio.local play 2
./tools/ctl.sh http://webradio.local add "Radio Nova" http://…
```

---

## 4. Comment ça marche

Voir [docs/architecture.md](docs/architecture.md) pour le détail, et
[docs/troubleshooting.md](docs/troubleshooting.md) en cas de problème. En résumé :

- **Sortie S/PDIF** : l'I2S est configuré avec deux slots de 32 bits à
  `2 × fs`, soit une horloge de bits de `128 × fs` — exactement le débit des
  cellules d'un flux IEC 60958. La fréquence suit celle du flux, pas une valeur
  figée : les monts MP3 de FIP sont en **48 kHz** (128 kb/s, MPEG1 layer III),
  ce qui donne 6,144 MHz ; un flux 44,1 kHz donnerait 5,6448 MHz. Le bit de
  *channel status* qui annonce la fréquence (bits 20-23) est mis à jour à chaque
  changement, sinon certains DAC refusent de verrouiller. Chaque échantillon est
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

- ✅ **Compile et lie** pour `esp32s3` (ESP-IDF v5.5.6), en local et dans
  GitHub Actions, avec le profil de partitions fourni (1,10 Mo sur 4 Mo).
- ✅ **Codeur S/PDIF testé sur l'ordinateur** (`test/run_host_tests.sh`) :
  convention biphase recoupée avec une implémentation de référence connue,
  aller-retour encodage → décodage indépendant (échantillons, parité,
  préambules, bloc de 192 trames, bits de fréquence d'échantillonnage), plus les
  parseurs de playlists et de métadonnées ICY.
- ⚠️ **Pas encore validé sur une carte réelle** au moment de l'écriture. Les
  points à surveiller au premier essai : la broche S/PDIF choisie (libre, non
  strapping), le circuit RC d'atténuation, et le verrouillage du DAC à 44,1 kHz.
- ⚠️ **Horloge** : l'ESP32-S3 n'a pas d'APLL ; les 5,6448 MHz sont obtenus par
  division fractionnaire de la PLL 160 MHz. Le jitter qui en résulte est très
  inférieur à la tolérance IEC 60958, mais c'est le premier suspect si un DAC
  particulier refuse de verrouiller — dans ce cas, tester avec un autre
  convertisseur avant de soupçonner le code.

## 6. Pistes

- Décodeur AAC (flux « hifi » 192 kb/s de FIP).
- Sortie I2S directe (PCM5102) en option de compilation.
- Enregistrement sur carte SD, écran OLED, télécommande IR.
- OTA depuis la page web (`app_update` est déjà dans les dépendances).

## Licence

MIT — voir [LICENSE](LICENSE).
