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

## Architecture (`v0.3.0`)

- **Hooks natifs x64 via MinHook** ([scanner_hooks.cpp](src/scanner_hooks.cpp)) sur les 5 points vérifiés de `game_scarlett_master.exe` (`1.0.2.1`) :
  - `ResolvePhrase` (`0x366900`)
  - `StartPlayback` (`0x364940`)
  - `CancelAllReports` (`0x23FC580`)
  - `ResolveSpeechContext` (`0x2438570`) — capture en direct la transcription anglaise exacte en RAM + `sound_hash` 64 bits
  - `AppendResolvedPhrase` (`0x1A205C0`) — capture la voix (`Core.Dispatch.Dispatch_Central`, `Core.Dispatch.Dispatch_Heli`, etc.) et lie `sound_hash` au texte
- **Moteur EN → FR (`cop-scanner-dict.v2`)** ([dictionary.cpp](src/dictionary.cpp)) :
  - Correspondances exactes (`exact`, insensibles à la casse).
  - Templates dynamiques (`templates`, triés par spécificité) avec backtracking sur les slots multi-mots adjacents (`{a color} {automobile class}`).
  - Prépositions françaises automatiques pour les lieux (`in Vice-Dale County` → `dans le Vice-Dale County`, `in Bayside` → `à Bayside`, `near ... on ...` → `près de ... sur ...`) et contractions (`à le` → `au`, `de le` → `du`, `de un` → `d'un`).
- **Pipeline de traduction (`tools/`)** :
  - `python tools/extract_corpus.py` — extrait les phrases, templates et slots depuis le dump RAM local `speech-scanner-dump.json` (ignoré par Git).
  - `python tools/build_dictionary.py` — fusionne `tools/translations/*.json`, vérifie 100 % de couverture et l'intégrité de chaque placeholder `{...}`, puis génère `assets/cop-scanner-fr.json`.

## Fichiers installés dans `VODKA\plugins\`

- `cop-scanner-subtitles.asi` — Plugin natif C++20 (autonome, dépend uniquement de `KERNEL32.dll`).
- `cop-scanner-subtitles.ini` — Configuration (activation, préfixes `[Dispatch]` / `[Police]` / `[Hélico]`, durées, logs).
- `cop-scanner-fr.json` — Dictionnaire FR complet (Dispatch & Commentary : 585 phrases exactes, 1 116 templates, 76 groupes de vocabulaire + lignes hélico observées).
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
| `debug_log` | `true` | Journalise les phrases capturées et génère les dumps `speech-scanner-dump*.json` |
| `debug_show_unmapped` | `false` | Affiche aussi les lignes non traduites en jeu (diagnostic uniquement) |

## Priorité aux dialogues de mission

Le plugin vérifie `AUDIO::_IS_ANY_SCRIPTED_CONVERSATION_PLAYING` et `hudSubtitleCount()`. Il n'écrase jamais un sous-titre officiel et efface immédiatement le sien si un dialogue de mission démarre.
