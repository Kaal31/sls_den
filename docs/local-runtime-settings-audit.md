# Local runtime settings and reversible compatibility audit

This is the docs-only deliverable for board task 014. It maps remaining ordinary
per-game settings work onto interfaces that already exist in PlayDen. It does
not change runtime code.

Reviewed against `windows-preview-test` at `f409262` ("Expose non-secret local
account expiry status in Settings and host previews"). Sources: `game_settings`,
`settings_storage`, `settings_publication` (plus journal/owner/backup helpers),
`runtime_host`, the Game settings sheet in `simulation`, and the existing game
settings tests. Adjacent engines that this work must not duplicate are also
named: the reversible configuration engine from PR #3 (`config_fix`) and the
in-progress task 008 INI helper on `task/008-local-ini-edit-model`.

## Scope and exclusions

In scope: local window and audio settings, environment variables, ordinary
launch arguments, safe configuration paths, and settings backup and reset.

Out of scope, and not proposed here: executable patches, launch or DRM
bypasses, untrusted or remote scripts, entitlement or license changes, a second
settings or fix engine, and any use of the private Unchained repository. Game
settings already resolve through the native catalogue, record, launch plan and
publication path described below; later work should call those functions rather
than rebuild them.

## The native settings pipeline (do not duplicate)

Per-game values already have one owner and one apply path.

1. The Game settings sheet in `src/homebrew/simulation.cpp` edits a
   `playden::runtime::GameSettingsRecord` (`preset_id`, `overrides`,
   `revision`, optional `steam_app_id` / `steam_launch`). File-local helpers
   such as `set_game_setting`, `value-reset`, `reset-settings` and
   `maintenance-reset` mutate that record and call `save_profile()`.
2. `PrepareGameSettingsStorage` (`src/runtime/settings_storage.cpp`) selects an
   absolute, normalized app-state root, creates a private
   `game-settings-private/` child, optionally migrates the legacy public
   `game-settings.json` once, and only then enables writes.
   `LoadGameSettingsFile` / `SaveGameSettingsFile` (`game_settings.h`) persist
   `{"version":1,"games":{...}}` atomically, keyed by Steam app ID or
   `local-<uuid>`.
3. `BuildEffectiveSettings` applies the documented order: Playden default,
   recipe default, preset, player override, with recipe locks until
   `unlock.<id>` is set. `ValidateSettingValue` rejects illegal text before a
   value is applied.
4. `BuildSettingsLaunchPlan` is pure aside from reading input preset files. It
   produces a `SettingsLaunchPlan`: profile bytes, `dxvk_config`, registry
   values, the owned `LaunchEntry` snapshot, and the record revision.
   `RenderProsperoProfile`, `RenderDxvkConfig`, `RenderRegistryValues` and
   `RenderBottleEnvironment` fill those fields.
5. Production apply is `RuntimeHost::PublishSavedSettings` /
   `RepublishSettings` (`src/homebrew/runtime_host.cpp`). Those capture a
   journaled `SettingsPublicationOperation`
   (`CaptureSettingsPublicationOperation` in `settings_publication.h`) and
   commit it with `PublishSettingsOperation`. Live file effects are
   `ApplyPendingPublicationDxvk` and `ApplyPendingPublicationRegistry`. The
   profile is published through the same journal, not written ad hoc.
6. Two older helpers still exist and are tested, but they are not a second
   pipeline: `ApplySettingsFiles` writes `dxvk.conf` in the launch working
   folder and `user.reg` in the bottle (with rollback of `dxvk.conf` if the
   registry edit fails); `ApplyGameSettings` writes a profile file and
   `dxvk.conf` directly. The host must keep using the journaled publication
   path. Neither helper promises a cross-directory transaction.

`RuntimeHost` reads saved records only through the
`RuntimeHostConfig::settings_record` callback. It does not own the JSON file.

---

## 1. Local window and audio settings

### Existing

These are console and Wine display or audio settings, written into the
prospero profile (and DXVK config). They are not edits of a game's own
`settings.ini`.

| Setting id | Group | Written as | Gate / notes | Functions |
|---|---|---|---|---|
| `resolution` | Display | `[display] desktop` | Always listed; `{resolution}` can also expand in required arguments | `BuildCatalogue`, `RenderProsperoProfile` |
| `refresh` | Display | `[display] refresh` | 120 Hz needs `KitCapabilities::display_120hz` (or waits for a title runtime update) | same |
| `frame_limit` | Display | `[display] frame_rate` on a 120 Hz runtime, otherwise DXVK `maxFrameRate` | Phase 2; some caps require 120 Hz output | same, `SettingChoiceUnavailable` |
| `vsync` | Display | DXVK present interval | Phase 2; `kit.dxvk_present` | `RenderDxvkConfig` |
| `performance_overlay`, `overlay_detail` | Display | `[display] show_fps` and `dxvk.hud` | Overlay detail follows the overlay row | `RenderProsperoProfile`, `RenderDxvkConfig` |
| `scaling` | Display | `[display] scaling` (`fit` / `integer` / `stretch`) | Unavailable for DXVK: "DXVK games always fit the screen and keep their shape." | `Unavailable`, `RenderProsperoProfile` |
| `window_view` | Display | `[display] view` (`window` = game windows, `desktop` = entire desktop) | Default `window`; no kit gate | `RenderProsperoProfile` |
| `volume` | Sound | `[audio] volume` | Phase 4. Unavailable unless `kit.audio_volume` ("Needs a prospero-win update with per-game volume."). The `[audio]` section is omitted when the effective value is `100`. | `Unavailable`, `RenderProsperoProfile` |

`KitCapabilities::audio_volume` is documented in `game_settings.h` as
prospero-win `[audio] volume` (upstream U4, not released). Recipes may also
require `"audio": "ps5"` (`GameRecipe::requirements`, checked as
`UnmetRecipeRequirements`).

Existing tests: catalogue order in `tests/game_settings_test.cpp` includes
`window_view` and `volume`; scaling unavailability and OpenGL `scaling =
integer` are asserted; volume is gated off without the capability and rendered
as `[audio]\nvolume = 50\n` with `audio_volume` set. Default profiles are
checked for `view = window`. A non-default `window_view=desktop` render is not
asserted.

### Missing

- There is no catalogue row, and no runtime API, that edits a game's own local
  configuration file for windowed mode, in-game resolution, audio device, or
  similar keys under the install root or the bottle profile.
- That work must not be added as new Game settings rows. It is ordinary
  user-owned file editing and already has engines: `ApplyConfigFix` /
  `RestoreConfigFix` (PR #3) for reversible disk replacement, and the task 008
  in-memory helper `EditIniValue` for a single INI key. See
  [Relation to config_fix and the task 008 INI helper](#relation-to-config_fix-and-the-task-008-ini-helper).
- No further Wine window modes (for example a separate exclusive-fullscreen
  choice) exist beyond `window_view` and `scaling`. None is proposed here.

---

## 2. Environment variables

### Existing

- Catalogue text row `environment` (Advanced, phase 2): a `NAME=value` list
  separated by `;`. `ValidateSettingValue` accepts at most
  `kProsperoMaxEnvironmentEntries` (8) unique names. Each entry must pass
  `IsProsperoEnvironmentEntry` (`src/runtime/prospero_profile.cpp`: `DXVK_`,
  `MESA_`, `RADV_`, `SDL_`, or `WINE_CPU_TOPOLOGY`; `DXVK_HUD` and
  `SDL_JOYSTICK_RAWINPUT` refused), `IsProsperoDebugEnvEntry` (`PW_`, `DXVK_`,
  `MESA_`, `GALLIUM_`, `ZINK_`, `RADV_`, `VK_` with a short deny list), or
  `IsBottleEnvironmentEntry` (fixed `VKD3D_*` names in `game_settings.cpp`).
  Arbitrary names such as `PATH` or `LD_PRELOAD` are rejected.
- `RenderProsperoProfile` writes `[environment]` when
  `kit.environment` is set, or `[debug] env = NAME=value` lines when the
  runtime only has debug env (`EffectiveSettings::environment_as_debug_env` /
  `debug_env_lines`, used for Zink kits). Wine-prefixed names are not placed
  in `[debug] env`.
- `RenderBottleEnvironment` puts allowed `VKD3D_*` values in
  `HKCU\Environment` so they reach the started process. A display-paced frame
  cap can replace a typed `VKD3D_FRAME_RATE`.
- Related rows that also become environment: `cpu_topology` (`WINE_CPU_TOPOLOGY`,
  needs `kit.environment`), `pixel_shader_waves` (driver variables, same gate
  as `environment` unless Zink), and `logging` (`WINEDEBUG`).
- Availability: `environment` and `pixel_shader_waves` are disabled with
  "Needs a prospero-win update that reads [environment]." unless
  `kit.environment` or `kit.opengl_zink` is set. `kit.environment` is
  documented as the prospero-win `[environment]` section (upstream U1, not
  released).

`tests/game_settings_test.cpp` already covers section placement, merging with
pixel-shader variables, length limits, and the debug-env fallback.

### Missing

- On currently released kits without `[environment]` or Zink, the row cannot
  apply. That is a kit-capability gap, not a missing sls_den interface.
- No separate "launch environment" API is needed. Widening the allowlist to
  arbitrary process variables is out of scope (it would be a bypass surface).

---

## 3. Ordinary launch arguments

### Existing

| Setting / field | Role |
|---|---|
| `LaunchEntry::arguments` | That launch option's own arguments, after the recipe's |
| `arguments` (Advanced) | Required arguments from the recipe; `{resolution}` is replaced from the Resolution row |
| `program_arguments` (Advanced) | The program's own arguments, as Steam lists them |
| `extra_arguments` (Game) | Player text appended after the required and program arguments |
| `EffectiveSettings::arguments` | The full string written to `[application] arguments` |

`BuildEffectiveSettings` composes them in that order, collapses spaces, and
fails `extra_arguments` if the result exceeds `kProsperoMaxArgumentBytes` or
does not split as prospero arguments. `ValidateSettingValue` rejects control
characters, braces (except `{resolution}` in required arguments), unclosed
quotes and over-long text. `LaunchWorkingFolder` / `program_folder` keep the
working directory inside the game folder. `GenerateGameRecipe` builds ordinary
entries from Steam's Windows launch options. The sheet's "Effective command"
modal (`effective-command` in `simulation.cpp`) shows the executable plus
`EffectiveSettings::arguments`.

`tests/game_settings_test.cpp` already checks quoted `extra_arguments` and
catalogue membership.

### Missing

- Nothing structural in the native pipeline. A follow-up test for the full
  composition (`arguments` + `program_arguments` + `extra_arguments`) and the
  length failure would close a coverage gap; it does not need a new API.
- Do not add a parallel argv builder outside `BuildEffectiveSettings`.

---

## 4. Safe configuration paths

Two path policies already exist. They have different roots and must stay
separate.

### Existing — game install and settings store

| Helper | File | Policy |
|---|---|---|
| `steam::RelativeGamePath` | `src/steam/backend/app_info.h` | Normalizes a game-relative Windows path to `/`. Rejects absolute paths, drive colons, control characters, `..`, and the download scratch folder. `allow_root` admits `.`. |
| `LaunchWorkingFolder` | `game_settings.h` | Resolves the launch working directory relative to the install root; `nullopt` if the path would leave the game folder. |
| `OpenLaunchDirectory` | `game_settings.cpp` (internal) | Opens that folder under `install_root` with `DirectoryPolicy::kApprovedTree`, one child at a time, and refuses escape. Used by `ApplySettingsFiles`, `ApplyGameSettings` and `ClearShaderCache`. |
| `ValidateSettingValue` for `program` / `program_folder` | `game_settings.cpp` | Program must be a game-relative `.exe`; folder must be game-relative or empty. |
| `BuildSettingsLaunchPlan` / `ApplySettingsFiles` | `game_settings.h` | Fail with "launch executable is not a game path" or "launch working folder is not a safe directory". `dxvk.conf` is written only in that folder, and a `dxvk.conf` without the Playden header is never replaced or removed. |
| `PrepareGameSettingsStorage` | `settings_storage.h` | Absolute, lexically normal state root only. Private tree via `EnsurePrivateDirectories`. Legacy import requires an owned 0600/0644 source; the private file is 0600; a malformed or public private tree disables saves; symlink roots are refused. The legacy source is preserved. Covered by `tests/runtime_settings_storage_test.cpp`. |
| `ListGamePrograms` | `game_settings.h` | Walks the install root without following symbolic links, skipping redistributable folders. |

`RuntimeHost::PublishSavedSettings` also checks that a player-chosen program
still exists and that its working folder is a directory before a publication
starts.

### Existing — reversible config-file fixes (not the settings sheet)

`ApplyConfigFix` / `InspectConfigFix` / `RestoreConfigFix` in
`src/sls/config_fix.cpp` use a local `SafePath`: the relative path must be
non-empty, not absolute, and contain no `.` or `..` components; the resolved
parent must stay under a verified `game_root` directory; the target and
sidecars must not be symlinks; payloads larger than 1 MiB are `TooLarge`.
PR #3 (`tests/sls_config_fix_test.cpp`) already regresses traversal, absolute
paths, directories, symlink targets, symlink sidecars, and directory-symlink
escapes, plus backup/restore conflicts.

Curated fixes (`src/sls/game_fix_service.h`) still admit only
`FixOperation::ConfigFile` (`ValidCuratedDefinition` rejects `IniEdit` and
every other operation).

### Missing

- There is no shared "safe config path" function used by both pipelines, and
  one should not be invented. The settings path is an install-root launch
  directory; the fix path is a verified game root plus sidecars. Call the
  helper that already matches the write.
- There is no locator for typical bottle locations (Windows `AppData`,
  Documents, and so on). If a later curated INI fix needs a file there, the
  root must already be a verified game or bottle tree, and the relative path
  must still pass `config_fix`'s `SafePath`. That is not a Game settings
  feature.

---

## 5. Settings backup and reset

These are three different backups. They must not be conflated.

### Existing — resetting the Game settings record

There is no function in `game_settings.h` named `ResetGameSettings`. Reset
lives in the sheet, as file-local helpers in `src/homebrew/simulation.cpp`:

- `start_choice` / `has_resettable` / `clear_keeping_start_choices` /
  `forget_program_choices`. A "start choice" is `program`, `architecture`,
  `program_folder`, or `start_check`. A preset change or a full reset keeps
  those, so a game that only starts with a chosen program keeps starting. The
  Program row itself can reset them (`value-reset` on `launch_option` calls
  `forget_program_choices`).
- `value-reset`: erases one override and its `unlock.<id>` entry, bumps
  `revision`, then `save_profile()`.
- `reset-settings` ("Reset all to preset"): `clear_keeping_start_choices`,
  bumps `revision`, saves. The close toast says the change "applies on next
  launch". It does not queue `MaintenanceKind::ApplySettings`.
- `maintenance-reset` ("Reset settings?"): same clear, then if
  `save_profile()` succeeds and the game is already prepared in a live
  session, it queues `ApplySettings` so `RepublishSettings` publishes the
  preset values. Confirmation copy states that the chosen preset and program
  stay and that saves are not touched.

`SaveGameSettingsFile` replaces the JSON atomically. There is no prior-revision
sidecar for the record, so a reset cannot be undone except by entering values
again. `MigrateLegacyGameSettingsFile` is a one-time import that preserves the
legacy source; it is not an undo log.

Sheet coverage already exists in `tests/homebrew_simulation_test.cpp` (T08b
reset-all clears overrides and keeps the preset; T52 `value-reset` /
`reset-settings` enablement, including that start choices remain). Host tests
cover `RuntimeMaintenance::kApplySettings` publication, but not the
maintenance-reset confirmation path that queues it after a record clear.

### Existing — backups that are not the settings record

| Mechanism | What it protects | What it is not |
|---|---|---|
| `ApplyRegistryFileValues` (`game_settings.cpp`) | Copies the hive to `<hive>.playden-backup` (0600) before writing `user.reg` or `system.reg` | Not a Game settings undo |
| `ApplySettingsFiles` | Puts `dxvk.conf` back if the registry edit fails; a failed rollback returns a distinct reconciliation reason | Not a cross-directory transaction; the publisher must journal readiness |
| `CreatePublicationRegistryBackup` / `LoadPublicationRegistryBackup` (`publication_backup.h`) | Immutable registry snapshot bound to a publication transaction, used by the journaled apply | Registry recovery, not `GameSettingsRecord` history (see also open task 010) |
| `RuntimeMaintenance::kBackupSaves` / `SaveBackupRoot` | Copies the bottle's Windows user folders aside (newest three) | Explicitly not game-folder saves, and not settings |
| `config_fix` sidecars (`.lua-den-original`, `.lua-den-created`, `.lua-den-applied`) | Reversible replacement of one user-owned config file under a verified game root | Not the settings sheet and not a second settings store |

### Missing

- The reset rules are implemented only as Simulation-local functions, so
  `game_settings` tests cannot exercise them without the UI. The proposed
  interface below lifts that contract into `game_settings.h` without changing
  behavior.
- There is no settings-record backup for undo after reset. A second sidecar
  scheme would overlap `SaveGameSettingsFile` and the config_fix / publication
  backups. Do not add one unless product wants undo; if so, a single previous
  record kept by the sheet or a one-slot field on the store is enough.
- `reset-settings` and `maintenance-reset` disagree about when publication
  runs (next launch vs immediate apply when prepared). That may be intended;
  it is called out as a question rather than a defect.

---

## Relation to config_fix and the task 008 INI helper

These three pieces already have distinct jobs. Task 014 does not extend any of
them.

| Piece | Job | Writes disk? | Backup / restore | Status on this base |
|---|---|---|---|---|
| Native Game settings pipeline | Catalogue, record, profile, DXVK, bottle registry, publication | Yes, through publication / the apply helpers above | Record is atomically replaced; registry and publication have their own backups | In tree |
| `config_fix` (PR #3, `task/003-reversible-config-regression`) | Replace or create one file under a verified game root, then restore the exact original bytes or delete a created file | Yes: `ApplyConfigFix` / `RestoreConfigFix` / `InspectConfigFix` | `.lua-den-*` sidecars; conflicts if the user edited the applied bytes | In tree on `windows-preview-test`; PR #3 is still open and must not be duplicated |
| Task 008 `EditIniValue` (`src/sls/ini_value_edit.h` on `task/008-local-ini-edit-model`) | In-memory replacement of one existing unique INI key, preserving comments, unrelated keys, and line endings | No. Header states it is not a second fix engine | None; a later caller may pass `Applied` text to `ApplyConfigFix` | In progress, not on this branch or merged. `ValidCuratedDefinition` still rejects `FixOperation::IniEdit` |

Intended later composition, already documented in the task 008 header and
**not implemented here**: read a user-owned file, call `EditIniValue`, and only
if the status is `Applied` pass `result.text` to `ApplyConfigFix`. That is the
path for ordinary game-local window, audio, or accessibility INI keys. It must
not grow a parallel catalogue, a second backup scheme, or a new path checker.

`config_fix` remains the only disk owner for those files. This audit does not
edit `config_fix`, the INI helper, CMake, or workflows.

---

## Proposed minimal interfaces

Docs only; nothing below is added in this PR.

### 1. Lift reset into the runtime record (recommended, small)

Keep the current rules, but give them a header so tests and the sheet share
one implementation:

```cpp
// game_settings.h — proposed, not implemented
bool IsStartChoiceSetting(std::string_view id);  // program, architecture,
                                                 // program_folder, start_check
bool HasResettableOverrides(const std::map<std::string, std::string>& overrides);

// setting_id empty: clear every override that is not a start choice (sheet
// "Reset all to preset" / Maintenance > Reset settings).
// Otherwise: erase that override and unlock.<id>. If setting_id is
// launch_option, also drop program, architecture, program_folder,
// program_arguments and start_check.
// On any change, increment record.revision and return true.
bool ResetGameSettingsRecord(GameSettingsRecord* record,
                             std::string_view setting_id = {});
```

`Simulation` would call this and then `save_profile()` / optionally queue
`ApplySettings`. Do not have the helper write files, publish, or touch saves.

### 2. Do not add

- New catalogue rows that write game INI window or audio keys.
- A second environment or argument builder.
- A unified `SafePath` that replaces `RelativeGamePath` / `OpenLaunchDirectory`
  or `config_fix`'s checker.
- A `game-settings.json` undo log, unless product explicitly wants undo after
  reset.
- Any change to entitlement, launch admission, executable bytes, or curated
  `IniEdit` until a definition is designed (that is a config_fix / 008
  follow-up, not a settings-sheet follow-up).

Existing interfaces to keep calling: `BuildEffectiveSettings`,
`BuildSettingsLaunchPlan`, `PublishSavedSettings` / `RepublishSettings`,
`PrepareGameSettingsStorage`, `ValidateSettingValue`, `LaunchWorkingFolder`,
and, for game-local INI files only, `EditIniValue` (once merged) then
`ApplyConfigFix`.

---

## Prioritized tests

Proposed follow-up tests only; this PR adds none.

### P0 — contract gaps

1. Unit tests for `ResetGameSettingsRecord` (or today's file-local helpers if
   they are tested through a thin extract): full reset keeps start choices and
   the preset; single-row reset removes `unlock.<id>`; `launch_option` forgets
   program choices; no-op when nothing is resettable; `revision` bumps only on
   change.
2. `maintenance-reset` queues `ApplySettings` only when the game is prepared
   and the save succeeded, and never requests `BackupSaves` or recreate.
3. `window_view=desktop` renders `view = desktop` in the profile (the default
   `view = window` is already covered).
4. `LaunchWorkingFolder` / `ValidateSettingValue("program_folder")` reject
   `..`, absolute paths, and drive-prefixed values (complements PR #3's
   `config_fix` path tests, against the install-root helper).

### P1 — composition and gates already implemented

5. Full argument composition: required `{resolution}` + `program_arguments` +
   `extra_arguments`, plus the over-long failure.
6. `environment` allowlist: accept a typical `DXVK_` / `WINE_CPU_TOPOLOGY`
   list; reject `PATH`, duplicates, and more than eight entries (some of this
   is already in `game_settings_test.cpp`; fill any missing deny cases).
7. `volume=100` omits `[audio]`; `volume=50` with `kit.audio_volume` writes
   it (the 50% case already exists).
8. Sheet `reset-settings` saves the record and does not itself queue
   `ApplySettings` (today: applies on next launch). Keep or change this only
   after the question below is answered.

### P2 — later, not this pipeline

9. Once task 008 is merged: a synthetic window or audio INI edited with
   `EditIniValue` and persisted only through `ApplyConfigFix`, including
   restore and a user-edit conflict. That test belongs with the INI / config
   fix follow-up, not with a new settings catalogue test.
10. Settings-record undo, only if product wants it.

Host simulation and publication tests already cover a large part of apply,
storage, environment rendering, extra arguments, volume gating, and sheet
reset. Full `ctest --preset homebrew-host` and PS5 builds were not run for
this docs change (pinned `ps5-homebrew-ui` and related deps are unavailable
in this environment).

---

## Questions

1. Should a follow-up code PR extract `ResetGameSettingsRecord` as proposed, or
   keep the rules Simulation-local?
2. Is it intended that sheet "Reset all to preset" waits for the next launch,
   while Maintenance > Reset settings can publish immediately when the game is
   already prepared?
3. Is undo after a settings reset wanted? If not, no record backup should be
   added.
4. Please confirm that game-local INI window and audio keys stay on
   `config_fix` (and task 008 once merged), and will not be added as Game
   settings catalogue rows.
