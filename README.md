# SEGMENT

Groovebox à la manette pour la console **R36S** sous **ArkOS** : séquenceur pas à pas de 16 pistes (12 synthés, 4 batteries) et une piste ambient générative AMB-1, effets punch-in, découpe de breaks et samples personnels. Le tout dans un look LCD façon Game & Watch couleur.

SEGMENT s'appelait auparavant SloopBox. Le son vient du firmware [SLOOP](https://github.com/isod89/sloop-fm1) du M-VAVE FM-1, recompilé pour Linux, auquel s'ajoutent des moteurs venus d'autres firmwares du FM-1.

![écrans](docs/ecrans-chop.png)

## Ce qu'il y a dedans

- **16 pistes** sur un seul moteur SLOOP : piano roll avec une durée par note, grille de batterie, p-locks, probabilité, conditions A:B, euclidien, copier/coller, annuler/rétablir.
- **Moteurs** :
  - SLOOP : ANALOG, FM6, PHYS, GRAIN, SLICE…
  - TONITOR : 8 moteurs ;
  - JIANT : ANIMAL ;
  - GR!MM : CHOIR ;
  - HORTATOR : 4 kits de batterie ;
  - AMB-1 : un jardin ambient génératif, sur une piste à part ;
  - MELODEE : PROPHET (Prophet-5, 200 programmes d'usine), CZ-1 (64 sons Casio), SID (Commodore 64) et 5 kits de batterie (909, SID, SID DIGI, CR-78, FM) ;
  - X0X : TB-303 (portage d'Open303) ;
  - FM-106 : JUNO-106 (128 patches d'usine, chorus BBD) ;
  - 960 voix DX7 pour le moteur FM6 (sons d'usine du FM-1 et 26 banques à thème).
- **BEAT & BARDS**, le jeu de Gonzi Audio (version FM-1) intégré : quatre bardes, quatre pistes ; destin, village, biomes avec carte, rencontres au D20, cartes, taverne. En mode « le jeu fait tout », il écrit lui-même les parchemins, les sections (patterns) et la chanson (chaîne). SEGMENT prend le look 1-bit du jeu (FILE > PLAY BEAT & BARDS).
- **Écran FX** : les 27 effets punch-in de SLOOP, façon Pocket Operator.
- **Samples** : tes `.wav` depuis la carte SD, en instruments, en kits ou en breaks à découper (CHOP), avec les coupes détectées automatiquement ou placées à la main. Un break se joue aussi depuis une piste batterie (kits CHOP).
- **Écran AMB-1** inspiré de son écran sur le FM-1, **réglage des boutons** intégré, 8 emplacements de projet et sauvegarde automatique.

Le mode d'emploi complet (en français) est dans [`port/segment/LISEZMOI.txt`](port/segment/LISEZMOI.txt).

## Installer sur la R36S

1. Télécharge le zip de la dernière version dans les **Releases**.
2. Copie son dossier `ports/` dans la partition EASYROMS de la carte SD.
3. SEGMENT apparaît dans la section **Ports**.

## Compiler

Il faut `clang`, les en-têtes SDL2 et Python 3.

```sh
# pour tester sur PC (Linux)
SDLINC=/usr/include/SDL2 ./build.sh native     # -> build/sloopbox

# pour la R36S (aarch64, glibc 2.17+), sans SDL2 ARM : la console fournit la sienne
pip install ziglang
SDLINC=/usr/include/SDL2 ./build.sh r36s       # -> build/aarch64/sloopbox
```

Dans le paquet du port, le binaire ARM s'appelle `segment` (voir `port/`).

Les tests (son des moteurs, samples, chop, punch-in…) sont dans `tests/`. Ce sont de petits programmes C qui se lient aux objets de `build/obj/`.

## Organisation

| Dossier | Contenu |
|---|---|
| `src/` | l'application (`main.c` : interface SDL2), le moteur (`engine.c` + `sb_inst.c`), les ponts vers AMB-1, Tonitor, Hortator, Melodee, FM-106 et la 303 de X0X, le chargeur de samples |
| `third_party/` | les sources des firmwares utilisés, chacune avec sa licence (SLOOP est modifié : voir les commentaires `SLOOPBOX`) |
| `port/` | le lanceur ArkOS (`Segment.sh`), la configuration et le mode d'emploi |
| `tests/` | les tests |
| `tools/` | génération des polices et du moteur ANIMAL |

## Licences et crédits

SEGMENT est sous **GPL-3.0** (voir `LICENSE`).

- **SLOOP** (isod89), basé sur **Felucca** de Leo Kuroshita / Hügelton Instruments : GPL-3.0
- **TONITOR**, **JIANT**, **GR!MM**, **HORTATOR** : GPL-3.0. Le chœur de GR!MM utilise des données de **VocalSet** (CC BY 4.0, Wilkins et al. 2018)
- **AMB-1** de Charles Vestal : MPL-2.0
- **MELODEE** (Kerem Kilic), **X0X** (Charles Vestal), **FM-106** (PatttF) : GPL-3.0. Programmes du Prophet-5 : données de Sequential ; sons du CZ-1 : données de Casio (fournies avec Melodee)
- Banques DX7 : mene311/fm1-banks (MIT), KingParamount/fm1-factory-presets (capture CC0)
- **BEAT & BARDS** : règles, textes et écriture musicale de Beat & Bards pour FM-1 (Gonzi Audio, gonziWeb/beat-and-dungeon-fm1 branche bards, GPL-3.0), ses gravures, polices VT323 et Jacquard 24 (SIL OFL 1.1)
- Polices : **DejaVu Sans Mono** (licence DejaVu), **Silkscreen** (SIL OFL 1.1)

Les licences et crédits détaillés de chaque projet sont dans `third_party/*/`.
