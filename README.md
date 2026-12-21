# GTA 6 — Sous-titres FR du Cop Scanner (Radio Police)

Mod autonome pour **GTA 6 (`1.0.2.1`)** sur **VODKA + VISE `0.9.0`** qui affiche en français les communications de l'application **Cop Scanner** (radio police installée sur le téléphone après la mission *Unwanted Attention*) directement dans la **barre de sous-titres native en bas de l'écran**.

## Prérequis

- **VODKA** avec **VISE `0.9.0`** (`C:\Users\kaoth\AppData\Local\VODKA`).
- **MSVC 2022 Build Tools** (x64) + Windows SDK 10 pour compiler le plugin `.asi`.

## Compilation et installation

```powershell
# Compiler les tests unitaires, les lancer et compiler le plugin .asi
.\build.ps1

# Compiler, tester et installer dans C:\Users\kaoth\AppData\Local\VODKA\plugins\
.\build.ps1 -Install

# Forcer aussi le remplacement de cop-scanner-subtitles.ini si déjà présent
.\build.ps1 -Install -ForceConfig
```

## Fichiers installés dans `VODKA\plugins\`

- `cop-scanner-subtitles.asi` — Plugin natif C++20 (hooks MinHook sur `audScannerSentence` + affichage via `ViceHook::hudSubtitle`).
- `cop-scanner-subtitles.ini` — Configuration (activation, préfixes `[Dispatch]` / `[Police]` / `[Hélico]`, durées, logs).
- `cop-scanner-fr.json` — Dictionnaire UTF-8 des voix, fragments et phrases traduites en français.
- `cop-scanner-subtitles.log` — Journal créé automatiquement quand `debug_log = true`.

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
| `debug_log` | `true` | Journalise les phrases et hashes capturés dans `cop-scanner-subtitles.log` |
| `debug_show_unmapped` | `false` | Affiche aussi les hashes non traduits en jeu (diagnostic uniquement) |

## Vérification du Jalon 1 (en jeu)

1. Lance GTA 6 via VODKA (avec le *Cop Scanner* débloqué sur le téléphone).
2. Déclenche un indice de recherche (ou écoute une annonce police).
3. Vérifie dans `C:\Users\kaoth\AppData\Local\VODKA\plugins\cop-scanner-subtitles.log` :
   - Les 3 hooks installés avec leurs RVAs (`ResolvePhrase`, `StartPlayback`, `CancelAllReports`).
   - Les entrées `PLAY` listant les hashes `voice=0x...`, `ctx=0x...`, `cat=0x...`, `f4c=0x...` des phrases réellement jouées.
4. Partage ce log pour valider la correspondance exacte avant de passer au **Jalon 2** (extraction depuis `audio.rpf`, transcription EN et traduction FR complète de `cop-scanner-fr.json`).

## Priorité aux dialogues de mission

Le plugin vérifie `AUDIO::_IS_ANY_SCRIPTED_CONVERSATION_PLAYING` et `hudSubtitleCount()`. Il n'écrase jamais un sous-titre officiel et efface immédiatement le sien si un dialogue de mission démarre.
