# 015: PS5 platform adapter readiness audit
Base branch: windows-preview-test
## Goal
Prepare the Phase 4 native integration plan without porting the Windows UI.
## Details
Review the existing PS5 host, title runtime, platform storage and native build entrypoints. Identify platform-specific interfaces for ordinary account settings, secure local storage, controller input, public catalog browsing, configuration edits and cloud sync. Document which existing capabilities can be reused and which require hardware verification. No implementation of provider authentication, manifest retrieval, DRM changes, or launch bypasses. Avoid changes to shared host or workflows.
## Acceptance
Docs-only PR mapping existing interfaces, portability dependencies and physical test prerequisites. Report gaps and questions; no private Unchained access.

## Result
PR: https://github.com/Kaal31/sls_den/pull/9 (base `windows-preview-test` at `f409262`; head `8077976`; not merged). Docs only: `docs/ps5-adapter-gap-audit.md`. No code, workflow or host changes. No private Unchained access. Package/host tests not run (docs-only; pinned PS5 deps not available here).

The audit maps existing PS5 host (`src/homebrew/ps5.cpp` / `PrepareNativeStartup`), title runtime (registry, `app.db`, activity, coordinator, remover, `TitleBackend`), platform storage (private 0600 `session.v1`, durable journals, game settings), and native build entrypoints (`scripts/build-homebrew-ps5.sh`, `cmake/HomebrewPS5.cmake`). It also records interfaces for ordinary Settings / stay-signed-in, POSIX owner-only storage, pad / system keyboard / USB keyboard, `SteamCatalogWorker`, preferences / game settings / unwired `config_fix`, and `CloudService` + `SteamCloudRunner`.

Reusable: portable bootstrap, storage contracts, catalog parse/worker, Cloud state machine, preference model, injected title/registry/activity tests. Needs hardware: Lapy grant and 0.6 layout, pad/IME, live ShadowMount/`app.db`/sysctl, Cloud on console, catalog HTTPS + system keyboard, session permissions after grant. Provider lua.tools/Hubcap status is hardcoded Unavailable on PS5 (`credential_adapter.h` is Win32-only); that gap is reported, not designed.

## Questions
- Should Phase 4 leave lua.tools / Hubcap status Unavailable on PS5 until a later secure-storage task, or is a non-Windows private-file store (same 0600 contract as `session.v1`) already intended? No auth design is proposed here.
- Are firmwares other than 13.60 in scope? If yes, which inventory ABI and helper offsets must be re-qualified?
- Is the existing header rule still binding: no production mutation based on `ReadTitleActivity` until FW 13.60 hardware qualification is recorded?
- For ordinary account settings, is the Phase 4 bar “Steam stay-signed-in, preferences and non-secret expiry on console,” or must provider-token editors also persist before the phase is ready?
- Should `config_fix` remain disconnected until a separate fixes task, or is wiring the already-tested local apply/unfix path part of Phase 4?
- Is Steam Cloud on hardware blocked only on console verification of the existing runner, or is bottle/save mapping still considered incomplete on the host?
- Is quit-and-reopen still the accepted recovery when the `/data` grant fails after the display has opened?
