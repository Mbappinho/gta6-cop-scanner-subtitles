<div align="center">

# GTA 6 — Sous-titres du Cop Scanner (Radio Police)

**Sous-titres en temps réel de la radio police (*Cop Scanner*) intégrés directement dans la barre de sous-titres native en bas de l'écran de GTA 6.**

[🇬🇧 English](README.md) | 🇫🇷 **Français** | [🌍 Traduire dans votre langue](TRANSLATING.md)

[![Release](https://img.shields.io/github/v/release/Mbappinho/gta6-cop-scanner-subtitles?style=flat-square)](https://github.com/Mbappinho/gta6-cop-scanner-subtitles/releases/latest)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg?style=flat-square)](LICENSE)
[![Platform](https://img.shields.io/badge/GTA%206-1.0.2.1%20%7C%20VODKA%20%2B%20VISE%200.9.0-orange.svg?style=flat-square)](https://github.com/Mbappinho/gta6-cop-scanner-subtitles/releases/latest)

</div>

---

## Pourquoi ce mod ?

Après la mission *Unwanted Attention*, GTA 6 débloque l'application **Cop Scanner** sur le téléphone : une radio police en direct (interventions, descriptions des suspects, véhicules recherchés, poursuites en hélicoptère). Le jeu de base n'affiche **aucun sous-titre** pour ces communications.

**Cop Scanner Subtitles** lit les transcriptions exactes directement dans la RAM du jeu (sans OCR, sans Whisper/STT, sans overlay externe) et les affiche proprement dans la **barre de sous-titres native en bas de l'écran** — disponible en **Français**, en **Anglais** et en **Chinois simplifié** (communautaire), avec des outils simples pour ajouter d'autres langues.

## Fonctionnalités

- **Barre de sous-titres native** — passe par `ViceHook.dll` (`hudSubtitle`), parfaitement intégrée à l'interface du jeu.
- **100 % hors ligne & zéro latence** — lit directement le moteur `SpeechScanner` de GTA 6 en mémoire (aucune reconnaissance vocale, aucune connexion réseau).
- **Synchronisation audio exacte** — respecte le pré-délai `delay_ms` de chaque phrase (`audSoundInitParams + 0xF8`) pour afficher le texte au moment précis où la voix commence.
- **Filtre d'audibilité (zéro sous-titre fantôme)** — hook `UpdateScannerEmitter` pour distinguer `ScannerFE` (radio joueur) de `ScannerPos` (radios 3D des patrouilles PNJ lointaines) : fini les sous-titres de dialogues que vous n'entendez pas.
- **Priorité aux dialogues de mission** — s'efface pendant les cinématiques (`ANIMSCENE::_IS_CUTSCENE_PLAYING`) et dès qu'un autre sous-titre HUD est actif (`hudSubtitleCount()`), sans faux positifs liés aux conversations d'ambiance en monde ouvert.
- **Plugin ultra-léger** — un seul fichier `.asi` C++20 autonome (CRT statique `/MT`) qui ne dépend **que de `KERNEL32.dll`**.
- **Prêt pour les traductions communautaires** — dictionnaires JSON UTF-8 externes (`cop-scanner-dict.v2`) avec règles de prépositions personnalisables (`location_rules`) et scripts CLI de création / validation.

---

## Éditions & Téléchargements

Choisissez l'édition correspondant à votre langue sur la page **[Releases](https://github.com/Mbappinho/gta6-cop-scanner-subtitles/releases/latest)** :

| Édition | Archive à télécharger | Dictionnaire | Couverture |
|---------|----------------------|--------------|------------|
| 🇫🇷 **Français (`FR`)** | `cop-scanner-subtitles-v1.0.1-FR.zip` | `cop-scanner-fr.json` | 100 % — Dispatch, Commentary & VCPD Helicopter (`695` exact, `1 742` modèles, `91` groupes / `1 580` valeurs) |
| 🇬🇧 **Anglais (`EN`)** | `cop-scanner-subtitles-v1.0.1-EN.zip` | `cop-scanner-en.json` (`passthrough: true`) | 100 % — affiche directement les transcriptions anglaises exactes en RAM |
| 🇨🇳 **Chinois simplifié (`ZH-CN`)** | `cop-scanner-subtitles-v1.0.1-ZH-CN.zip` | `cop-scanner-zh-cn.json` | 100 % — Traduction communautaire par [@MsorryTang](https://github.com/MsorryTang) (`695` exact, `1 742` modèles, `91` groupes / `1 580` valeurs ; nécessite la langue/police chinoise en jeu) |

> **Toutes les éditions partagent exactement le même `.asi`** — seuls le fichier de config (`cop-scanner-subtitles.ini`) et le dictionnaire JSON changent.

---

## Prérequis

- **GTA 6 (`1.0.2.1`)**
- **VODKA + VISE `0.9.0`**

---

## Installation

1. Téléchargez `cop-scanner-subtitles-v1.0.1-FR.zip`, `-EN.zip` ou `-ZH-CN.zip` depuis la page **[Releases](https://github.com/Mbappinho/gta6-cop-scanner-subtitles/releases/latest)**.
2. Extrayez ces **3 fichiers** dans le dossier plugins de VODKA (en général `%LOCALAPPDATA%\VODKA\plugins\`) :
   - `cop-scanner-subtitles.asi`
   - `cop-scanner-fr.json` *(ou `cop-scanner-en.json` / `cop-scanner-zh-cn.json`)*
   - `cop-scanner-subtitles.ini`
3. Lancez GTA 6 et activez l'application **Cop Scanner** sur votre téléphone.

Pour désinstaller, supprimez simplement ces 3 fichiers de `VODKA\plugins\`.

---

## Configuration (`cop-scanner-subtitles.ini`)

| Clé | Défaut (`FR` / `EN`) | Description |
|-----|----------------------|-------------|
| `enabled` | `true` | Active ou désactive le plugin |
| `show_speaker_prefix` | `true` | Ajoute un préfixe discret avant chaque sous-titre |
| `prefix_dispatch` | `[Dispatch]` | Préfixe pour les voix Dispatch Central |
| `prefix_officer` | `[Police]` | Préfixe pour les unités au sol |
| `prefix_heli` | `[Hélico]` / `[Heli]` | Préfixe pour l'hélicoptère VCPD |
| `prefix_default` | `[Radio Police]` / `[Police Radio]` | Préfixe par défaut pour les voix non classées |
| `dictionary_file` | `cop-scanner-fr.json` / `cop-scanner-en.json` | Nom ou chemin absolu du dictionnaire JSON |
| `min_duration_ms` | `2500` | Durée minimale d'affichage (ms) |
| `max_duration_ms` | `9000` | Durée maximale d'affichage (ms) |
| `ms_per_char` | `65` (`130` pour `zh-cn`) | Temps ajouté par caractère UTF-8 (ms) |
| `only_when_audible` | `true` | N'affiche que lorsque le canal audio joueur (`ScannerFE`) est actif |
| `include_nearby_npc_radio` | `false` | Inclut aussi les radios spatialisées des PNJ / patrouilles proches (`ScannerPos`) |
| `debug_log` | `false` | Écrit les événements et diagnostics dans `cop-scanner-subtitles.log` |
| `debug_show_unmapped` | `false` | Affiche les lignes non traduites en jeu (diagnostic uniquement) |

---

## Traductions communautaires

Vous voulez traduire le mod en **espagnol, allemand, portugais, italien, polonais, russe, japonais** ou une autre langue ?
Aucun dump du jeu ni reverse engineering n'est nécessaire : consultez **[TRANSLATING.md](TRANSLATING.md)** pour le guide complet étape par étape afin de proposer votre langue en **Pull Request** !

| Langue | Code | Statut | Dictionnaire |
|--------|------|--------|--------------|
| Français | `fr` | ✅ Officiel (100 %) | `assets/cop-scanner-fr.json` |
| Anglais | `en` | ✅ Officiel (passthrough) | `assets/cop-scanner-en.json` |
| Chinois simplifié | `zh-cn` | ✅ Communautaire (100 %) | `assets/cop-scanner-zh-cn.json` |
| *Votre langue ?* | `xx` | 🤝 PR bienvenue ! | Voir [TRANSLATING.md](TRANSLATING.md) |

> **Note pour les écritures non latines / CJK (ex. `zh-cn`) :** GTA 6 doit tourner dans une langue de jeu correspondante pour charger la police CJK. Avec la police EFIGS par défaut (`gfxfontlib_efigs.gfx`), les idéogrammes s'affichent sous forme de carrés (`□□□`).

---

## Compiler depuis les sources

### Prérequis
- Windows 10/11
- **MSVC 2022 Build Tools** (x64) + Windows SDK 10
- **Python 3.10+** (optionnel, pour les outils de traduction et la régénération du dictionnaire)

### Commandes

```powershell
# Lancer les tests unitaires (15/15) et compiler build\cop-scanner-subtitles.asi
.\build.ps1

# Compiler, tester et installer une édition dans VODKA\plugins\
.\build.ps1 -Install -Lang fr
.\build.ps1 -Install -Lang en
.\build.ps1 -Install -Lang zh-cn

# Écraser aussi un fichier cop-scanner-subtitles.ini déjà existant
.\build.ps1 -Install -Lang fr -ForceConfig

# Compiler et créer les archives de release (EN, FR, ZH-CN) dans dist\
.\build.ps1 -Package
```

### Architecture technique

Le plugin installe **6 hooks x64 via MinHook** dans `game_scarlett_master.exe` (`1.0.2.1`), résolus par scan de signatures uniques (`n=1` dans `.text`) :

| Hook | RVA (`1.0.2.1`) | Rôle |
|------|----------------|------|
| `ResolvePhrase` | `0x366900` | Capture le hash de contexte, la catégorie et le pré-délai de repli |
| `StartPlayback` | `0x364940` | Déclenche strictement sur `prev_state != 5 -> new_state == 5` ; lit `bus_mode` (`+0xB4`) et `channel` (`+0xC0`) |
| `CancelAllReports` | `0x23FC580` | Annule les sous-titres actifs, différés et planifiés |
| `ResolveSpeechContext` | `0x2438570` | Récupère la phrase anglaise exacte en RAM et son `sound_hash` 64 bits |
| `AppendResolvedPhrase` | `0x1A205C0` | Récupère la voix (`Dispatch_Central` / `Dispatch_Heli`) et le pré-délai audio `delay_ms` |
| `UpdateScannerEmitter` | `0xB99F80` | Suit en direct l'activité de `ScannerFE` / `ScannerPos` pour filtrer les radios inaudibles |

Aucun fichier protégé de Rockstar, aucun audio et aucun dump RAM ne sont inclus dans ce dépôt.

---

## Licence

Distribué sous licence [MIT](LICENSE). La dépendance intégrée [MinHook](third_party/minhook/LICENSE.txt) conserve sa licence BSD 2-Clause.
