# Dépannage

## La carte redémarre en boucle
- Module à PSRAM **quad** (N8R2, N16R2) flashé avec le profil octal :
  `CONFIG_SPIRAM_MODE_QUAD=y`, `CONFIG_SPIRAM_MODE_OCT=n`.
- Flash déclarée 16 Mo alors que le module en a moins : la table de partitions
  dépasse et le bootloader refuse de démarrer. Vérifier
  `CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y` (profil N16R8) ou adapter
  `CONFIG_PARTITION_TABLE_CUSTOM_FILENAME`.
- `erase-flash` puis reflasher : une NVS corrompue d'un firmware précédent
  bloque le démarrage.

## Aucun son, le DAC ne verrouille pas
1. Vérifier le circuit : 330 Ω en série, 75 Ω vers la masse **après** le 100 nF,
   masse du RCA reliée au GND de la carte.
2. Vérifier que le GPIO choisi sort bien quelque chose (oscilloscope sur le
   GPIO avant le RC : activité à ~5,6 MHz).
3. Essayer une autre entrée du DAC, un autre câble court.
4. Le stream doit être **MP3** : un flux AAC (mont `-hifi.aac` de FIP) ne
   produit aucun son. Regarder `sample_rate` dans `/api/state` : s'il vaut 0,
   rien n'est décodé.

## Coupures fréquentes : par où commencer

L'interface expose deux compteurs qui ne veulent pas dire la même chose :

| Compteur | Sens | Piste |
|---|---|---|
| `coupures` (underruns) | le tampon PCM s'est vidé : le réseau n'a pas fourni assez vite | WiFi, débit, tampon |
| `reconn.` (reconnects) | la connexion TCP a été perdue ou n'a pas répondu | WiFi, routeur, timeouts |

**1. Économie d'énergie WiFi.** Par défaut l'ESP32 fait dormir sa radio entre
les balises du point d'accès (`WIFI_PS_MIN_MODEM`). Sur un flux audio continu,
cela se traduit par des paquets accumulés puis livrés en rafale, des trous de
plusieurs centaines de ms et, à l'occasion, des timeouts TCP. Le firmware force
désormais `esp_wifi_set_ps(WIFI_PS_NONE)` (`main/wifi.c`) : la radio reste
éveillée. C'est le premier réglage à vérifier si vous avez réintroduit de
l'économie d'énergie.

**2. Signal.** `rssi` dans `/api/state` : en dessous de -70 dBm, un flux 128 kb/s
devient fragile. Rapprocher la carte de la box, ou passer en 2,4 GHz sur un
canal peu encombré (le 5 GHz n'existe pas sur l'ESP32-S3).

**3. Tampon.** `CONFIG_WEBRADIO_PCM_BUFFER_KB` : 256 Ko ≈ 1,45 s à 48 kHz
stéréo. Monter à 512 Ko (PSRAM dispo) absorbe des coupures WiFi de 3 s.

**4. Timeout de lecture.** Le client coupe et se reconnecte après 8 s sans
données (`http_stream_open(..., 8000)` dans `player.c`). Le réduire rend la
reprise plus rapide mais crée des coupures sur un réseau qui hoquette.

**5. Débit réel.** Un mont 128 kb/s demande ~16 Ko/s une fois les en-têtes
comptés. Si la carte partage le WiFi avec du streaming vidéo, elle perd.

## Ça joue mais ça coupe toutes les 30 s
- `underruns` qui monte sans `reconnects` : le débit arrive trop lentement.
  Tampon plus gros, signal meilleur, ou mont moins gourmand.
- `reconnects` qui monte : coupures TCP (voir ci-dessus), ou routeur qui coupe
  les connexions longues.

## « connexion impossible »
- L'URL doit être un **mont de flux**, pas une page web.
- `.m3u8` (HLS) n'est pas supporté : prendre l'URL directe.
- HTTPS : `CONFIG_WEBRADIO_HTTP_TLS=y` doit être actif et il faut ~70 Ko de tas
  libre. Si la mémoire manque, préférer un flux `http://`.

## `Image length ... doesn't fit in partition length ...` / `Factory app partition is not bootable`
Le binaire (1,09 Mo) ne rentre pas dans la partition d'application **d'1 Mo**
du tableau de partitions par défaut d'ESP-IDF : le projet n'utilise pas le
tableau fourni (`partitions_16mb.csv`, deux slots OTA de 4 Mo).

Cause : un `sdkconfig` existe déjà sans `CONFIG_PARTITION_TABLE_CUSTOM=y`.
`sdkconfig.defaults` n'est lu qu'à la **création** de `sdkconfig`, donc le
tableau par défaut est resté en place.

```
grep -E "PARTITION_TABLE|ESPTOOLPY_FLASHSIZE" sdkconfig
# attendu : CONFIG_PARTITION_TABLE_CUSTOM=y
#           CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions_16mb.csv"
#           CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y
```

Correctif (le plus sûr, à faire après chaque changement de branche/target) :

```sh
rm sdkconfig
idf.py set-target esp32s3
idf.py build
```

Ou, à la main : `idf.py menuconfig` → *Partition Table* → *Custom partition
table CSV* → `partitions_16mb.csv`, puis *Serial flasher config* → *Flash size*
→ 16 MB.

Après un changement de tableau, flasher avec `idf.py -p PORT erase-flash` une
première fois : les offsets (NVS, otadata) ont bougé.

## `max_open_sockets is too large` / `ESP_ERR_INVALID_ARG` au démarrage
`esp_http_server` réserve **3 sockets internes** (écoute TCP + 2 messages de
contrôle UDP) et refuse de démarrer si
`max_open_sockets + 3 > CONFIG_LWIP_MAX_SOCKETS`. Le réglage livré est
`max_open_sockets = 6` (dans `web_server.c`) et `CONFIG_LWIP_MAX_SOCKETS = 16`,
ce qui laisse la place au flux radio, au DNS et à mDNS.
Si vous baissez `CONFIG_LWIP_MAX_SOCKETS`, baissez aussi `max_open_sockets`
(maximum utile : `LWIP_MAX_SOCKETS - 3`).

## L'interface web ne répond pas
- Mode AP : se connecter à `WebRadio-Setup`, aller sur <http://192.168.4.1>.
- Après 10 échecs de connexion WiFi, la carte bascule d'elle-même en mode AP.
- `POST /api/wifi/reset` efface les identifiants (puis redémarrer).

## Le son est trop faible / saturé
Le volume est appliqué en numérique sur du 16 bits. À 100 %, aucun gain n'est
appliqué (0 dB) : si c'est encore faible, c'est le niveau de la station.
À moins de 20 %, la résolution se dégrade : préférer baisser le volume sur
l'ampli.
