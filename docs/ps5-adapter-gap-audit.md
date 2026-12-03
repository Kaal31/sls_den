# PS5 platform adapter readiness audit

Audit of existing PS5 host, title runtime, platform storage and native build
entrypoints on `windows-preview-test` at `f409262` (2026-12-03, Asia/Jerusalem).
This is a documents-only map for a Phase 4 native integration plan. It does not
port the Windows UI, change shared host code or workflows, or implement new
adapters.

**No physical PS5 or PS4 runtime was exercised for this audit.** Host tests,
Windows stubs and a package cross-build (when CI runs one) are not console
acceptance. Related prior notes: [SLS Den integration](sls-den-integration.md),
[Lua Den live verification](lua-den-core-live-verification.md),
[discovery/authentication roadmap](lua-den-discovery-auth-roadmap.md),
[mock-console harness](mock-console-harness.md) and [building](building.md).

## Scope and out of scope

In scope: map interfaces already in this repository for ordinary account
settings, secure local storage, controller input, public catalog browsing,
configuration edits and cloud sync; say what can be reused from host tests; and
list portability dependencies, physical test prerequisites, gaps and questions.

Out of scope — recorded only, not designed or changed here:

- Provider authentication (lua.tools, Hubcap, OAuth, browser-assisted sign-in,
  or a new PS5 credential store).
- Manifest retrieval design, new provider protocols, or live third-party
  endpoints.
- DRM, entitlement or license policy changes.
- Launch-check bypasses, launch-parameter changes, or any change meant to skip
  console or title launch gates.
- Installer authorization, network bypasses, or private-repository references.

## 1. Native build entrypoints

| Entry | Role |
| --- | --- |
| `CMakeLists.txt` option `PLAYDEN_PLATFORM_PS5` | Switches the tree from the desktop/host app to a native title. `PLAYDEN_PS5_TITLE_ID` is required (`FAKE#####`). |
| `scripts/build-homebrew-ps5.sh` | Supported package entry. Sets `prospero-cmake`, `-DPLAYDEN_PLATFORM_PS5=ON`, default title `FAKE77031`, then builds target `playden-homebrew-ps5-package`. Does not discover, upload or launch a console. |
| `scripts/build-lapy-helper.sh` | Builds the title-scoped root helper that the startup grant sends to the payload loader. Required when `PLAYDEN_NATIVE_RUNTIME_ACCESS=ON` (the default). |
| `scripts/build-title-remover.sh`, `scripts/build-self-update-relaunch.sh` | Small ELFs packaged next to the launcher. |
| `scripts/network-deps/prepare-ps5-deps.sh` | Pinned curl / Mbed TLS for the PS5 title. |
| `scripts/fetch-deps.sh` | Pinned toolchain, ps5-opengl SDK and compiler-rt builtins (`dependencies.lock.json`). |
| `cmake/HomebrewPS5.cmake` | `playden_add_homebrew_ps5_title()`: object library `playden_ps5_app`, `prospero-lld` link of `llvm-pie.elf`, host tooling from `cmake/PreparePS5HostTools.cmake`, package assembly via `cmake/PackagePS5.cmake`. |
| `cmake/PackagePS5.cmake` | Writes `dist/FAKE77031` (param.json, `sce_sys`, assets, fonts, version file). |
| `cmake/WriteNativePackageIdentity.cmake` | Durable package identity compared across `/app0` and `/data/homebrew/<title>` mount views. Distinguishes packages; not a file-authentication boundary. |

`playden_ps5_app` compiles `src/homebrew/ps5.cpp`, `src/homebrew/usb_keyboard.cpp`,
`src/platform/ps5/{title_runtime,native_startup,console_services,system_keyboard}.cpp`,
and Hui sources `display_egl.cpp`, `pad.cpp` and `system.cpp` from
`third_party/ps5-homebrew-ui`. When native access is on, it also compiles
`pw_lapy_elevation.c` from pinned `third_party/prospero-win`.

The documented package host is macOS on Apple Silicon with LLVM 18
(`docs/building.md`). The runtime kit is a separate Linux x86-64 build. This
audit did not run `scripts/build-homebrew-ps5.sh` (pinned `ps5-homebrew-ui`,
SDK and curl trees were not present in the work clone).

## 2. PS5 host

`src/homebrew/ps5.cpp` is the native `main`. The desktop twin is
`src/homebrew/host.cpp` (SDL / OpenGL, optional `--simulation` and
`--mock-console`). Both drive the same `Simulation` model and
`homebrew::Controller`. The Windows UI is not the native host; Phase 4 should
keep using this PS5 entry rather than porting `windows-playden`.

Startup order in `main`:

1. Preload `libSceKeyboard` and `SystemKeyboard::Preload()` **before** the
   `/data` grant. After the title credential changes, loading system modules
   can fail with `0x80020063`.
2. `playden::ps5::PrepareNativeStartup(PLAYDEN_PS5_TITLE_ID)`.
3. Open the Hui EGL display. If `runtime_ready` is false (or, in a simulation
   package, `launcher_ready` is false), show the “root access missing” screen
   and exit. The grant is not retried after the display is open; the documented
   retry is to quit and reopen Playden.
4. When runtime is ready, wire live services onto
   `EffectiveUserRoot` / `EffectiveLogRoot` / `EffectiveGamesRoot` and enter
   the pad loop.

Live services constructed here (not a complete list): Steam auth and CM,
`LocalSessionRepository` + `SessionVault`, library / details / install /
cloud runners, `PreferencesStore` and `PersistenceService`,
`SteamCatalogWorker`, Denuvo/ProtonDB cache workers, self-update, install
volumes, local import/copy, and `homebrew::Controller`.

`src/homebrew/runtime_host.cpp` is the per-game bottle and title host. It is
linked into the normal PS5 app (`playden_homebrew_runtime_host` in the
package link graph).

## 3. Native startup, access and storage layout

| Interface | File | What it does |
| --- | --- | --- |
| `NativeAccessOps` / `NativeAccessBootstrap` | `src/platform/ps5/native_access.h` | Portable sequencing around the root-view change: optional UserService, graphics probe, data grant, path/identity checks, `prepare_runtime_root`. Successful preparation is cached; a failed grant can be retried without repeating completed steps or mutating storage. |
| `NativeAccessPosixBackend` | `src/platform/ps5/native_access_posix.h` | Filesystem adapter used by the title and by host tests. |
| `PrepareNativeStartup` | `src/platform/ps5/native_startup.h` | Production wiring: EGL display probe (without `eglInitialize`), Lapy grant (`pw_lapy_elevation_request_at_detailed`), restore of the original effective UID, 0.6 layout migration, drop-folder prep. |
| `NativePaths` | `native_access.h` | Package paths (`/app0` assets, trust store, stub data/logs) and, after a grant, `/data/playden/user`, `/data/playden/logs`, `/data/playden-games`. |

Default roots (`NativeAccessOptions`): sandbox `/app0`, stable homebrew
`/data/homebrew`, managed runtime `/data/playden`. Visible `/data` paths do
not prove the grant ran (ShadowMountPlus 1.7beta4+ can mount `/data` into the
sandbox while private trees stay closed); `require_grant` is set on the live
path.

Host coverage: `tests/native_access_test.cpp`,
`tests/native_access_posix_test.cpp`, `tests/test_native_startup_order.py`,
`tests/test_native_package_identity.py`. These do not perform a real grant.

## 4. Title runtime and console inventory

These adapters already exist. This audit does not propose launch-parameter,
DRM or entitlement changes.

| Interface | File | What it does | Host evidence |
| --- | --- | --- | --- |
| `TitleBackend` / `ResolveTitleApi` | `src/platform/ps5/title_runtime.h` | Injected native boundary. Resolves `sceLncUtilInitialize` + `sceLncUtilLaunchApp`, or falls back to `sceSystemServiceLaunchApp`, then launches a validated `FAKE`/`[A-Z]{4}[0-9]{5}` title id for the foreground user. Portable tests can inject `TitleApi`. | Sequencing tests via the injected API. Live `sce*` handoff is unverified here. |
| `TitleRegistry` | `src/platform/ps5/title_registry.h` | Worker-only ShadowMountPlus JSON API over an injected transport (live: `ShadowMountPost` to `127.0.0.1:10101`, 5 s timeout). Query / register / unregister / remove manual source. ShadowMount inventory alone does not reserve title IDs. | Parser and protocol used by the mock-console harness with an in-memory transport. |
| `ReadTitleDatabase` / `ReadNativeTitleDatabase` | `src/platform/ps5/title_database.h` | Read-only observation of `app.db`. Native path is `/system_data/priv/mms/app.db`. A failed query never means a free title. | Host tests against fixtures; live `app.db` unread here. |
| `ReadTitleActivity` | `src/platform/ps5/title_activity.h` | Read-only process inventory. Decoder is written for the FW 13.60 `kinfo_proc` ABI (PID at +72). Host builds, and the Windows stub, return `kUnknown`. “Unknown never authorizes edits.” The header requires FW 13.60 qualification before production uses this for mutation. | `tests/title_activity_test.cpp` (decoder / injected API). Live `sysctl` unverified here. |
| `Ps5NativeCoordinator` | `src/platform/ps5/native_coordinator.h` | Combines `app.db`, `/data/homebrew` folder observation, ShadowMount and activity into availability / ownership / registration. | `tests/native_coordinator_test.cpp`. |
| `RunTitleRemover` / `SendToPayloadLoader` | `src/platform/ps5/title_remover.h` | Writes a request, sends `title-remover.elf` to `127.0.0.1:9021`, waits for a nonce result. Caller must confirm removal in inventory. | Unit tests with injected send; live elfldr path unverified. |
| `WriteTitleAllowList` / `WithRoot` | `src/platform/ps5/title_allow_list.h` | Root-owned allow list for the any-title kit helper. Process-wide euid raises are serialized. | Policy tests; live root raise unverified. |
| `ConsoleFirmwareVersion` | `src/platform/ps5/console_services.h` | `kern.sdk_version` as `MM.mm`. Diagnostics also include `sceKernelGetSystemSwVersion` (can disagree with the kernel value). | Needs a console. |

Windows preview builds replace several of these with
`windows-playden/ps5_native_services_windows.cpp` and
`windows-playden/native_coordinator_windows.cpp`, which refuse privileged
mutation and never infer that a title is stopped.

## 5. Platform storage

| Interface | File | Contract |
| --- | --- | --- |
| `playden::Storage` | `src/platform/storage.h` | App-owned root, bounded reads, atomic replace, `WriteAtomicPrivate` (owner-only 0600), durable journal writes (`WriteDurable` / `WriteDurableExclusive` / `ReadDurable` / `RemoveDurable`) with ownership, no-symlink and directory-sync rules. |
| Durable helpers | `src/platform/durable_storage.cpp` | Shared by registries and journals. Legacy 0644 files are accepted on read; new files publish 0600. |
| `ManagedDirectory` / file locks | `src/platform/managed_directory.h`, `managed_file_lock.h` | Owned directory and lock helpers used by session reconciliation and publication. |
| `PrepareGameSettingsStorage` | `src/runtime/settings_storage.h` | Private settings child under an existing app-state root; imports a legacy file once. The PS5 host calls this on `EffectiveUserRoot`. |
| `LocalSessionRepository` | `src/steam/local_session_repository.h` | `session.v1` via `WriteAtomicPrivate` under the user root (directory 0700). |
| Layout / private dirs / writable folders | `src/runtime/layout_migration.h`, `private_directories.h`, `writable_folders.h` | 0.6 move of user/logs/games out of the app folder; bottle privacy; chmod of root-owned games folders through `WithRoot`. |

`tests/durable_storage_test.cpp` also has a
`durable_storage_native_policy` variant compiled with `PLAYDEN_PLATFORM_PS5=1`.
Other native-policy tests exist for local scanner, drop-folder access and
writable folders. These are POSIX permission tests on the build host, not
console ACL or jailbreak-grant tests.

On Windows, several of the same headers are satisfied by
`windows-playden/*_windows.cpp` (storage, managed directory, layout, private
directories, session storage). The POSIX `Storage` implementation uses
`open`/`fchmod` and is what the PS5 title links.

## 6. Ordinary account settings

Already implemented and wired on the PS5 host:

- `Preferences` / `PreferencesStore` (`src/app/preferences.h`), persisted as
  `preferences.conf` in the user root: reduce motion, title store suffix,
  `cloud_saves_auto`, `steam_sign_in_password`, `downloads_slow_network`,
  `steam_stay_signed_in` (default on), `beta_updates`, and the optional SLS
  source URL / source list.
- `PersistenceService` applies preference and library-organization changes.
- “Stay signed in” is read **before** the controller restores a Steam session.
  Off: the token stays in the in-memory `SessionVault` and `session.v1` is
  deleted. On: `session.v1` is the durable copy. The same vault is shared by
  the auth, library, details, install and cloud repositories.
- Settings also surface a **non-secret** local account expiry/status preview
  (introduced on this base at `f409262`). No token or account secret is
  supposed to appear in that status.
- Multi-provider source list editing is part of the shared Settings model and
  is persisted in `preferences.conf`. Catalog-added registrations use
  `<user_root>/sls/sources.ini` (`SetSlsSourcePreferencePath` in `ps5.cpp`).

Provider-account status is **not** live on the PS5 path today:

- `src/sls/credential_adapter.h` implements lua.tools / Hubcap key and session
  storage only under `_WIN32` (Windows Credential Manager). The non-Windows
  branch returns `false` / `LocalSessionStatus::Unavailable`.
- In `src/homebrew/ps5.cpp`, `TakeLuatoolsLocalSessionCheck` is answered with
  `Unavailable` and `TakeHubcapAccountCheck` is answered with
  `HubcapStatus::Unavailable`. The catalog worker’s `CheckAccount` is not
  called. The desktop host instead calls `InspectStoredLuatoolsSession()` and
  `SteamCatalogWorker::CheckAccount`.

Designing a PS5 provider-credential adapter is out of scope for this audit.
The gap is that ordinary Settings editors for those provider secrets have no
complete, secure, non-Windows store, and the native host already reports them
unavailable.

Steam sign-in itself (CM / `AuthClient` / entitled library) is wired on the
PS5 host and is separate from catalog discovery. Live entitlement and sign-in
on hardware remain unverified here and are not redesigned in this document.

## 7. Secure local storage

What exists today is **POSIX owner-only files** under the granted Playden user
root, not a console keystore or Windows Credential Manager equivalent:

- `Storage::WriteAtomicPrivate` creates an exclusive 0600 file before writing
  and refuses the publish if the mode is not 0600. Platforms without that
  permission primitive fail closed (“Private session storage is unavailable”).
- Steam `session.v1` uses that path. “Stay signed in” off keeps the token only
  in process memory.
- Game settings use `PrepareGameSettingsStorage` (private child directory).
- Durable journals use 0700 parents and 0600 files.
- Startup explicitly restores the pre-grant effective UID so the Lapy grant
  does not change ownership of the launcher’s private session/settings files.
  Session access is logged (uid/mode/open error only, not file contents) to
  `native-startup.log`.

What is missing or unverified:

- No PS5 secure-storage adapter for provider keys (see §6).
- Hardware verification that 0600/`euid` restore still holds after the grant,
  layout migration, and a reboot.
- Whether other jailbreak payloads or a shared `/data` mount can read those
  files is not established here.
- `WriteAtomicPrivate` is not a Windows Credential Manager equivalent; host
  Windows builds use a different storage port.

## 8. Controller and text input

| Interface | File | Role |
| --- | --- | --- |
| `hui::ps5::Pad` | `third_party/ps5-homebrew-ui/.../pad.cpp` (via `platform/ps5/pad.hpp`) | Native pad read/tick in the PS5 frame loop. `sceUserServiceInitialize` is called first because the pad belongs to a user. Initial and foreground user IDs are logged so a dead pad can be explained. |
| `hui::InputTracker` | Hui `core/input.hpp` | Maps pad samples to `InputFrame` actions (confirm/back/menu, sticks, triggers). |
| `diagnostic_sample` | `src/homebrew/input_adapter.hpp` | Renderer-free controller diagnostics from an `InputFrame`. |
| Desktop twin | `src/homebrew/host.cpp` | SDL_GameController → the same `InputTracker`. |
| `SystemKeyboard` | `src/platform/ps5/system_keyboard.h` | PS5 IME dialog for text fields (including secret/password mode). Preload must happen before the grant. On failure, Playden’s own on-screen keyboard is used. Remote Play, USB and controller type into the system dialog; while it is open the app does not forward pad input. |
| `UsbKeyboard` in `ps5.cpp` + `usb_keyboard.hpp` | Native `libSceKeyboard` (`sceKeyboardInit` / `Open` / `ReadState`) for direct key reports when the system dialog is not open. |

`tests/homebrew_host_input_test.cpp` covers the shared tracker/controller
mapping on the host. System IME, USB keyboard module load, Remote Play typing,
and pad open against a real UserService all need hardware.

## 9. Public catalog browsing

Portable pieces (already used by both hosts and by tests):

- `SteamStoreSearchUrl` / `ParseSteamStoreSearchResponse` in
  `src/sls/steam_catalog_search.h` (default page `start=0`, `count=30`).
- `SteamCatalogWorker` in `src/sls/steam_catalog_worker.h`: background HTTPS
  search, provider discovery, and (on the desktop host) Hubcap account check.
  Constructed on PS5 with `paths.trust_store` as the CA bundle.

PS5 frame loop (`ps5.cpp`): `TakeSteamCatalogSearchRequest` →
`catalog_worker.Search`; `Poll` → `UpdateSteamCatalogResults` or
`FailSteamCatalogSearch`; `TakeAddedGameSourceRequest` →
`catalog_worker.Discover`. The system keyboard is the intended search input
when preload succeeds.

Store search stays independent of Steam entitlements in the existing model: a
catalog hit is not a license, install or PS5 package. Catalog-added
registrations persist under the user root and survive application restarts.

Needs hardware verification: system-keyboard search, real network HTTPS with
the packaged trust store, result/error UI, and restart persistence of added
registrations. Worker/UI “load more” pagination, if still desired, is a
separate integration (the worker API already takes `start`/`count`; the live
loop submits the request the model issues). Designing new manifest-retrieval
behavior is out of scope here.

## 10. Configuration edits

| Layer | Interface | Status |
| --- | --- | --- |
| App preferences | `PreferencesStore` (`preferences.conf`) | Wired on PS5; reversible load/save with migration of older versions is covered by host preference tests. |
| SLS provider list | `src/sls/source_list.h` plus Settings add/toggle/remove | Model exists; persisted in preferences; installer reads it on the worker. Live provider HTTP is unverified and not designed here. |
| Per-game settings | `src/runtime/game_settings.h`, `PrepareGameSettingsStorage` | Catalogue, recipes, presets and overrides that become a prospero profile / `dxvk.conf`. Several `KitCapabilities` flags are still “not released” or “not built yet” (environment section, registry edit, some input/audio). Live: the controller reports the **verified kit’s** capabilities once the runtime starts. |
| Reversible file fix | `src/sls/config_fix.h`, `src/sls/game_fix_service.h` | Narrow on-disk replace/create with backup and Unfix; refuses traversal, absolute paths, symlink targets and files > 1 MiB. Simulation has UI hooks. **Not referenced from `ps5.cpp`.** Not attached to remote provider fix metadata. |

A later INI-preserving editor (board work elsewhere) would sit above
`config_fix` or the game-settings pipeline; this audit does not implement it.

## 11. Cloud sync

| Interface | File | Role |
| --- | --- | --- |
| `CloudService` | `src/steam/cloud_service.h` | On-demand Steam Cloud check/sync, conflicts (`kUseLocal` / `kUseCloud`), unconfirmed-account wait, auto vs manual (`cloud_saves_auto`, default off), quick check and “sync all”. Last result is kept in the game state folder. |
| `SteamCloudRunner` | `src/steam/backend/steam_cloud_runner.h` | Production runner used by both `ps5.cpp` and `host.cpp`. Logs to `cloud.log` (app id, event, message; no save payloads). |
| `CloudLocation` | `cloud_service.h` | Install root, optional Wine bottle (`prefix_root`), and a state folder that outlives uninstall. Uninstalled/check-only locations wait for an explicit Sync. |

`tests/cloud_service_test.cpp` and `tests/steam_cloud_test.cpp` cover the
service and mapping on the host with fixtures. Hardware still has to confirm
bottle path mapping, first-sync overwrite protection, offline/conflict UX,
and CM/HTTP behavior on the console network. This audit does not change Cloud
policy or account confirmation rules.

## Reuse versus hardware verification

| Capability | Reuse from existing host/unit work | Needs hardware verification |
| --- | --- | --- |
| Package CMake / identity / startup *ordering* | Yes (`native_access_*`, package-identity and startup-order tests) | Real Lapy grant, euid restore, 0.6 layout, missing-root screen, retry-by-reopen |
| `Storage` / durable / private writes | Yes, including `PLAYDEN_PLATFORM_PS5` policy tests on a POSIX host | Permissions and readability after grant, migration and reboot |
| Steam `session.v1` + stay-signed-in vault | Yes (repository tests / host preview) | Token not left on disk when off; session still loads when on, after grant |
| Preferences and ordinary Settings model | Yes | Native Settings navigation, persistence across title restart |
| Public Steam catalog parse + worker | Yes (catalog tests, desktop host) | System keyboard, packaged CA bundle, live search/error, added-game restart |
| Provider key / lua.tools / Hubcap status | Windows Credential Manager only | **Blocked** until a later, in-scope secure-storage task; PS5 currently reports Unavailable |
| Pad / InputTracker mapping | Yes (`homebrew_host_input_test`, SDL host) | `hui::ps5::Pad`, UserService, disconnect/reconnect |
| System IME + USB keyboard | API and preload comments only | Preload-before-grant, Remote Play, fallback on-screen keyboard, secret fields |
| ShadowMount registry protocol | Yes (mock-console injected transport) | Live `:10101` API, pending/collision, cache that does not refresh while Playden runs |
| `app.db` observation | Fixture tests | `/system_data/priv/mms/app.db` on device |
| Title activity | Decoder / injected API tests; Windows stub is `kUnknown` | FW 13.60 `sysctl` inventory; qualification before any mutation gate |
| Title launch API sequencing | Injected `TitleApi` tests | Live system-service handoff on a jailbroken console (no launch-gate changes in scope) |
| Title remover / allow list / `WithRoot` | Unit tests with doubles | elfldr `:9021`, root-owned files, helper allow list |
| Game settings + kit capabilities | Settings storage tests; recipes in-tree | Verified kit admission, profile/`dxvk.conf` apply, return to Library |
| `config_fix` | Unit tests | Not wired in the PS5 host; hardware N/A until connected |
| Cloud service state machine | `cloud_service_test`, `steam_cloud_test` | Live Steam Cloud, bottle mapping, conflicts, offline |
| Firmware probe | None | `kern.sdk_version` vs user-facing sw version on the test console |

## Portability dependencies

- **Package host:** macOS Apple Silicon, Xcode CLT, Homebrew cmake/ninja/pkgconf/sdl2-compat/llvm@18/python, no symlinked checkout path (`docs/building.md`).
- **Pinned downloads:** `scripts/fetch-deps.sh` + `dependencies.lock.json` (payload SDK, ps5-opengl, compiler-rt). Hash mismatch must not be “fixed” by editing the hash.
- **Submodules (must be initialized for a package build):** `third_party/ps5-homebrew-ui` (Hui pad/display/system and UI), `third_party/ps5-native-app-boilerplate` (linker script, `sce_module_writer`, param template), `third_party/ps5-opengl`, `third_party/prospero-win` (Lapy client; required unless `PLAYDEN_NATIVE_RUNTIME_ACCESS=OFF`), `third_party/PS5-Lapy-JB-Daemon` (helper ELF), plus other forks named in `docs/building.md`.
- **Network deps:** `scripts/network-deps/prepare-ps5-deps.sh` (curl, Mbed TLS).
- **Runtime kit:** built on Linux x86-64; admitted only when the manifest matches `dependencies.lock.json` / `src/runtime/kit_trust.h`.
- **Title id:** `FAKE77031` is allocated to Playden.
- **Windows preview:** `windows-playden/` stubs keep privileged PS5 operations unavailable; they do not stand in for hardware.
- **Credential adapter:** Win32-only; POSIX/PS5 builds compile the unavailable stubs.
- **Title activity ABI:** explicit FW 13.60 layout; other firmwares are untested.
- **Desktop mock-console:** exercises registry protocol, storage virtualization and launch *preparation* with doubles — not SDK execution, real permissions, or Wine.

## Physical test prerequisites

From `docs/building.md` and the live-verification note, a console pass needs:

1. A jailbroken PS5, preferably firmware **13.60** (other versions untested). Record `ConsoleFirmwareDiagnostics()` (`kern.sdk_version` is authoritative for kit/helper offsets).
2. After each boot, the tested payloads: kstuff-lite 1.11, ShadowMountPlus v1.7-beta5fix1 (v1.7beta2 also called out), elfldr v0.26 (`:9021`), zftpd 1.6.0 (`:2120`), optionally ps5-web-file-manager v1.9.
3. Build host and console on the same network. Deploy with `tools/console_title_deploy.py`; install the pinned kit with `tools/console_kit_upload.py`. Neither was run in this audit.
4. Collect redacted `native-startup.log`, `launch.log`, `runtime.log`, `install.log`, `cloud.log`, `auth.log`, `storage.log` (`tools/collect_logs.py`). Strip tokens, session material and provider secrets.
5. Confirm the grant (`runtime_ready`), layout notice, private `session.v1` mode/ownership, pad and system keyboard, ordinary Settings persistence, public catalog search, and (when in scope for a later test pass) Cloud check/sync and title registration/inventory consistency.

Existing end-to-end routes in `docs/lua-den-core-live-verification.md` remain
the broader product checklist. This audit does not add launch-bypass, DRM or
provider-auth work to those routes.

## Gaps

1. **No hardware evidence** for grant, layout, input, inventory, Cloud, catalog
   HTTPS, or Steam session durability on a PS5.
2. **Provider credentials and account status** have no PS5 store; the native
   host hard-codes Unavailable. This is a completeness gap, not a request to
   design auth here.
3. **`config_fix` / GameFixService** are not connected in `ps5.cpp`.
4. **Kit capability flags** still mark several runtime features as unreleased
   or unbuilt; the live host should keep following the verified kit, not the
   simulation overrides.
5. **Title activity and title launch** have portable sequencing, but live
   kernel/system-service behavior is unqualified except for the stated 13.60
   decoder. Production mutation must not treat `kUnknown` as “stopped.”
6. **ShadowMount cache** does not refresh while Playden (or any title) runs;
   `Inventory()` already prefers `app.db` for that reason. Live confirmation
   of pending/collision/unavailable reasons is still needed.
7. **Package and kit builds** were not reproduced in this environment
   (submodules and pinned deps unavailable).
8. **Firmware range** beyond 13.60 is unspecified; user-facing sw version can
   disagree with `kern.sdk_version`.
9. Host `ctest --preset homebrew-host` and a PS5 package were not run for this
   docs change.

## Questions

1. Should Phase 4 leave lua.tools / Hubcap status as Unavailable on PS5 until
   a later dedicated secure-storage task, or is a non-Windows private-file
   store (same 0600 contract as `session.v1`) already intended? This audit does
   not choose a design.
2. Are firmwares other than 13.60 in scope for Phase 4? If yes, which
   inventory ABI and helper offsets must be re-qualified?
3. Is the existing header rule still binding: no production mutation based on
   `ReadTitleActivity` until FW 13.60 hardware qualification is recorded?
4. For ordinary account settings, is the Phase 4 bar “Steam stay-signed-in,
   preferences and non-secret expiry on console,” or must provider-token
   editors also persist before the phase is considered ready?
5. Should `config_fix` remain disconnected until a separate fixes task, or is
   wiring the already-tested local apply/unfix path part of Phase 4?
6. Is Steam Cloud on hardware blocked only on console verification of the
   existing runner, or is bottle/save mapping still considered incomplete on
   the host?
7. Is quit-and-reopen still the accepted recovery when the `/data` grant
   fails after the display has opened?
