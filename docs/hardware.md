# Matériel et câblage

## Liste de courses

| Élément | Remarque |
|---|---|
| Module ESP32-S3-WROOM-1 **N16R8** | 16 Mo flash, 8 Mo PSRAM *octale* |
| ou carte de dev ESP32-S3 (DevKitC-1, YD-ESP32-S3…) | vérifier la variante PSRAM |
| 2 × 330 Ω, 1 × 75 Ω, 1 × 100 nF | sortie coax passive |
| 1 × RCA femelle | ou fiche RCA de câble |
| alim 5 V / 500 mA | USB suffit |

Cible unique : `esp32s3`. Une carte C3 ne conviendrait pas (400 Ko de SRAM, pas
de PSRAM, donc aucune marge pour le WiFi + TLS + tampon audio).

## Brochage

```
                 ┌──────────────────────────────┐
   bouton précéd.│ GPIO5                  GPIO4 │── S/PDIF
   bouton play   │ GPIO6                        │
   bouton suivant│ GPIO7                        │
                 │ GND ─── 3V3 ─── 5V (USB)     │
                 └──────────────────────────────┘
```

Les trois boutons relient la broche à **GND** quand on appuie (pull-up interne).
Un côté du bouton sur le GPIO, l'autre sur GND, rien d'autre.

Attention aux broches à éviter sur S3 : 19/20 = USB, 26–32 = flash/PSRAM
octale, 0/3/45/46 = strapping. GPIO 4 à 7 sont libres sur les deux cibles.

## Sortie S/PDIF coaxiale

### Version passive (celle qui marche partout, à faire en premier)

```
                       330 Ω            100 nF
  GPIO 4 ───────────────/\/\/\──────────┬──||──┬───────────────  pointe du RCA
                                        │      │
                                       GND    75 Ω
                                               │
                                              GND ─────────────  tresse du RCA
```

Pourquoi ça fonctionne : le signal biphase-mark n'a pas de composante continue
utile, mais le GPIO, lui, sort entre 0 et 3,3 V. Le couple 330 Ω / 75 Ω divise
l'amplitude à ≈ 0,6 V crête-à-crête, et le condensateur de 100 nF recentre le
signal autour de 0 V, ce qu'attend tout récepteur S/PDIF.

Limites : pas d'adaptation d'impédance réelle, donc garder un câble court
(< 1 m). En pratique tous les DAC grand public verrouillent.

### Version isolée (recommandée pour un vrai montage)

Le même signal traverse un transformateur d'impédance 1:1 (75 Ω, par exemple
Scientific Conversion SC944-05) avant le RCA. Bénéfices : adaptation correcte,
câbles longs possibles, suppression des boucles de masse entre l'ESP32 (alim
USB) et la chaîne hi-fi.

### Variante optique

Remplacer le réseau RC par un émetteur TOSLINK (PLT133/T8, ou un module
Everlight PLT133) alimenté en 3,3 V avec sa résistance de limitation : la
sortie devient optique et **totalement isolée**. La broche GPIO se branche
directement sur l'entrée données de l'émetteur.

## Alimentation

- 5 V par USB ou par un régulateur ; le module a son propre convertisseur 3,3 V.
- Découpler 100 nF + 10 µF au plus près du module si l'alimentation est
  externe : un décrochage d'alim se traduit par un redémarrage aléatoire.
- Le WiFi en émission consomme des pointes de 300 mA : éviter les câbles USB
  fins et les hubs non alimentés.

## À vérifier avec un oscilloscope (si vous en avez un)

Sur la pointe du RCA, sans signal audio (radio arrêtée mais taux configuré) :
- niveau ≈ 0,5–0,6 V crête-à-crête,
- pas de composante continue,
- débit des cellules 5,6448 MHz à 44,1 kHz (2,8224 Mbit/s de données utiles :
  on voit un motif biphase dense, pas une horloge carrée propre).

Si un DAC ne verrouille pas : vérifier d'abord le 100 nF (polarité sans
importance, valeur oui) et la masse du RCA.
