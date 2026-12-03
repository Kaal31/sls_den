# 014: Existing runtime settings and reversible compatibility audit
Base branch: windows-preview-test
## Goal
Map the remaining ordinary per-game settings work onto existing native PlayDen interfaces.
## Details
Review runtime/game_settings, settings_storage, settings_publication, runtime_host and existing game settings tests. Identify existing support for local window/audio settings, environment variables, ordinary launch arguments, safe configuration paths, settings backup and reset. Map gaps and propose minimal interfaces, with no runtime modifications. Exclude executable patches, bypasses, untrusted scripts or changes to entitlement decisions.
## Acceptance
Docs-only PR with concrete file/function mapping and prioritized tests, distinguish existing from missing. No duplication of the native settings pipeline or private Unchained access.
