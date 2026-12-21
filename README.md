# GTA 6 — Sous-titres FR du Cop Scanner (Radio Police)

Mod autonome pour **GTA 6 (`1.0.2.1`)** sur **VODKA + VISE `0.9.0`** qui affiche en français les communications de l'application **Cop Scanner** (radio police installée sur le téléphone après la mission *Unwanted Attention*) directement dans la **barre de sous-titres native en bas de l'écran**.

## Prérequis

- **VODKA** avec **VISE `0.9.0`** (`C:\Users\kaoth\AppData\Local\VODKA`).
- **MSVC 2022 Build Tools** (x64) + Windows SDK 10 pour compiler le plugin `.asi`.
- **Python 3.10+** (optionnel, uniquement pour régénérer le dictionnaire avec `tools/`).

## Compilation et installation

```powershell
# Compiler les tests unitaires, les lancer et compiler le plugin .asi
.\build.ps1

# Compiler, tester et installer dans C:\Users\kaoth\AppData\Local\VODKA\plugins\
.\build.ps1 -Install

# Forcer aussi le remplacement de cop-scanner-subtitles.ini si déjà présent
.\build.ps1 -Install -ForceConfig
```

## Architecture (`v0.5.0`)

- **Hooks natifs x64 via MinHook** ([scanner_hooks.cpp](src/scanner_hooks.cpp)) sur les 6 points vérifiés de `game_scarlett_master.exe` (`1.0.2.1`) :
  - `ResolvePhrase` (`0x366900`)
  - `StartPlayback` (`0x364940`) — déclenche uniquement sur la transition stricte `prev_state != 5 -> new_state == 5` (évite les faux départs sur `-> 4` et les doublons `5 -> 5`), lit le routage audio (`bus_mode` à `+0xB4`, `channel` à `+0xC0`)
  - `CancelAllReports` (`0x23FC580`) — annule le sous-titre actif, la file différée (`pending`) et les sous-titres planifiés (`scheduled`)
  - `ResolveSpeechContext` (`0x2438570`) — capture en direct la transcription anglaise exacte en RAM + `sound_hash` 64 bits
  - `AppendResolvedPhrase` (`0x1A205C0`) — capture la voix (`Core.Dispatch.Dispatch_Central`, `Core.Dispatch.Dispatch_Heli`, etc.), le `delay_ms` de pré-délai audio et lie `sound_hash` au texte
  - `UpdateScannerEmitter` (`0xB99F80`) — suit l'état actif en temps réel des récepteurs `ScannerFE` (radio joueur) et `ScannerPos` (radios spatialisées PNJ / véhicules) pour masquer les dialogues inaudibles émis loin du joueur
- **Synchronisation audio & filtre d'audibilité (`SubtitleController`)** ([subtitle_controller.cpp](src/subtitle_controller.cpp)) :
  - Les phrases possédant un `delay_ms > 0` (`audSoundInitParams + 0xF8`) sont planifiées via `submit_delayed()` afin d'apparaître au moment où la voix démarre réellement (au lieu de plusieurs secondes en avance).
  - Avant affichage (immédiat, retardé ou différé après dialogue de mission), le filtre `is_audible` vérifie que le bus audio correspondant (`ScannerFE` par défaut, et optionnellement `ScannerPos`) est réellement actif.
- **Moteur EN → FR (`cop-scanner-dict.v2`)** ([dictionary.cpp](src/dictionary.cpp)) :
  - Correspondances exactes (`exact`, insensibles à la casse).
  - Templates dynamiques (`templates`, triés par spécificité) avec backtracking sur les slots multi-mots adjacents (`{a color} {automobile class}`) et tolérance du point final ajouté au runtime.
  - Validation stricte des slots fermés : un template dont un slot fermé n'est pas reconnu est rejeté au lieu de produire une phrase mixte EN/FR (seul `unit name` reste hybride pour les indicatifs dynamiques comme `7-2-4`).
  - Prépositions françaises automatiques pour les lieux (`in Vice-Dale County` → `dans le Vice-Dale County`, `in Bayside` → `à Bayside`, `on Goose Key` → `sur Goose Key`, `on the Rialto Islands` → `sur les Rialto Islands`, `Downtown` → `en centre-ville`, `at the hospital in Bayside` → `à l'hôpital à Bayside`, `near ... on ...` → `près de ... sur ...`) et contractions (`à le` → `au`, `de le` → `du`, `de un` → `d'un`) sans altérer les pronoms COD (`de le flasher`, `de les flasher`).
- **Pipeline de traduction (`tools/`)** :
  - `python tools/extract_corpus.py` — extrait les phrases, templates et slots depuis les dumps RAM locaux `speech-scanner-dump.json` (Dispatch) et `speech-scanner-dump-heli.json` (VCPD Helicopter), tous deux ignorés par Git.
  - `python tools/build_dictionary.py` — fusionne `tools/translations/*.json` (Dispatch + Hélico), aplatit les slots véhicules composites, vérifie 100 % de couverture et l'intégrité de chaque placeholder `{...}`, puis génère `assets/cop-scanner-fr.json`.

## Fichiers installés dans `VODKA\plugins\`

- `cop-scanner-subtitles.asi` — Plugin natif C++20 (autonome, dépend uniquement de `KERNEL32.dll`).
- `cop-scanner-subtitles.ini` — Configuration (activation, préfixes `[Dispatch]` / `[Police]` / `[Hélico]`, durées, logs).
- `cop-scanner-fr.json` — Dictionnaire FR complet (Dispatch, Commentary & VCPD Helicopter : 695 phrases exactes, 1 742 templates, 91 groupes de vocabulaire / 1 580 valeurs).
- `cop-scanner-subtitles.log` — Journal créé quand `debug_log = true` (peut être passé à `false` une fois satisfait).

## Options principales (`cop-scanner-subtitles.ini`)

| Clé | Défaut | Description |
|-----|--------|-------------|
| `enabled` | `true` | Active/désactive le plugin |
| `show_speaker_prefix` | `true` | Ajoute `[Dispatch]`, `[Police]`, `[Hélico]` devant le sous-titre |
| `prefix_dispatch` | `[Dispatch]` | Préfixe pour les voix dispatch |
| `prefix_officer` | `[Police]` | Préfixe pour les unités au sol |
| `prefix_heli` | `[Hélico]` | Préfixe pour le soutien aérien |
| `prefix_default` | `[Radio Police]` | Préfixe si le rôle de la voix n'est pas encore classé |
| `dictionary_file` | `cop-scanner-fr.json` | Nom ou chemin du dictionnaire JSON |
| `min_duration_ms` | `2500` | Durée minimale d'affichage |
| `max_duration_ms` | `9000` | Durée maximale d'affichage |
| `ms_per_char` | `65` | Temps ajouté par caractère UTF-8 |
| `only_when_audible` | `true` | N'affiche que si le canal audio du joueur (`ScannerFE`) est réellement actif |
| `include_nearby_npc_radio` | `false` | Inclut aussi les radios spatialisées des PNJ / véhicules de police à proximité (`ScannerPos`) |
| `debug_log` | `true` | Journalise les phrases capturées et génère les dumps `speech-scanner-dump*.json` |
| `debug_show_unmapped` | `false` | Affiche aussi les lignes non traduites en jeu (diagnostic uniquement) |

## Priorité aux dialogues de mission

Le plugin vérifie `AUDIO::_IS_ANY_SCRIPTED_CONVERSATION_PLAYING` et `hudSubtitleCount()`. Il n'écrase jamais un sous-titre officiel et efface immédiatement le sien si un dialogue de mission démarre.
