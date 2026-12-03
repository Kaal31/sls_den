# 014: Existing runtime settings and reversible compatibility audit
Base branch: windows-preview-test
## Goal
Map the remaining ordinary per-game settings work onto existing native PlayDen interfaces.
## Details
Review runtime/game_settings, settings_storage, settings_publication, runtime_host and existing game settings tests. Identify existing support for local window/audio settings, environment variables, ordinary launch arguments, safe configuration paths, settings backup and reset. Map gaps and propose minimal interfaces, with no runtime modifications. Exclude executable patches, bypasses, untrusted scripts or changes to entitlement decisions.
## Acceptance
Docs-only PR with concrete file/function mapping and prioritized tests, distinguish existing from missing. No duplication of the native settings pipeline or private Unchained access.

## Result
PR: https://github.com/Kaal31/sls_den/pull/11

Docs-only PR from `task/014-local-runtime-settings-audit` into `windows-preview-test` (base `f409262`). Adds `docs/local-runtime-settings-audit.md`. No runtime, CMake, or workflow changes. Nothing merged.

Summary:
- Mapped local window/audio settings, environment variables, ordinary launch arguments, safe configuration paths, and settings backup/reset onto the existing native pipeline (`GameSettingsRecord` → `BuildEffectiveSettings` → `BuildSettingsLaunchPlan` → `RuntimeHost::PublishSavedSettings` / journaled publication).
- Distinguished existing support (catalogue rows, path helpers, sheet reset, registry/publication backups, `config_fix` sidecars) from gaps (no game-local INI catalogue rows, reset helpers are Simulation-local, no settings-record undo, volume/environment still gated on unreleased kit capabilities).
- Proposed a small `ResetGameSettingsRecord` helper and prioritized tests. Did not implement them.
- Recorded the boundary with the `config_fix` engine (PR #3) and the task 008 `EditIniValue` helper so those are not duplicated. Game-local INI window/audio keys should go through `EditIniValue` then `ApplyConfigFix`, not new Game settings rows.

Questions:
1. Should a follow-up extract `ResetGameSettingsRecord` into `game_settings.h`, or keep the reset rules Simulation-local?
2. Is it intended that sheet “Reset all to preset” waits for the next launch, while Maintenance > Reset settings can publish immediately when the game is already prepared?
3. Is undo after a settings reset wanted? If not, no record backup should be added.
4. Please confirm that game-local INI window and audio keys stay on `config_fix` (and task 008 once merged), and will not be added as Game settings catalogue rows.
