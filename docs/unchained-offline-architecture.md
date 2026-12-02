# Unchained reference architecture — offline Windows scope

Reference revision: Kaal31/Unchained, 55a06e289228aaca6351ffee55b9ff3fe213b857.
Reference tree: https://github.com/Kaal31/Unchained/tree/55a06e289228aaca6351ffee55b9ff3fe213b857/app/src/main/java/app/gamenative

The following is a source mapping and implementation contract, not a claim of full parity.
The reference describes Android services, Room persistence and coroutine state. The Windows
simulation uses portable C++ and deterministic fixtures. Keep the existing renderer and
native platform boundaries; do not create an additional live installer.

| Reference | Observed responsibility | Offline adaptation and status |
| --- | --- | --- |
| service/SteamService.kt | Service-owned account login/logout, connection lifecycle, refreshOwnedGamesFromServer, active downloads, partial-download discovery | Injectable synthetic session/acquisition service. First slice: fixture session Save/Clear behavior and logout regression in existing native runner test. |
| data/SteamApp.kt; data/SteamLicense.kt; db/dao/SteamAppDao.kt; db/dao/SteamLicenseDao.kt | Distinct app and license records and persistence interfaces | Keep synthetic account grants distinct from catalogue metadata and discovered entries. Existing fixtures; parity audit pending. |
| ui/model/LibraryViewModel.kt | Search, filtering, refresh, pagination, derived library state | Project deterministic catalogue and library snapshots into existing UI. Behavior audit pending. |
| data/DownloadingAppInfo.kt; db/dao/DownloadingAppInfoDao.kt | Persist selected app, DLC list and branch independently of transient worker state | Map to existing queue/job persistence; resume and cancellation fixtures required. |
| data/DownloadInfo.kt | Byte progress, weighted fallback progress, cancellation, persisted progress snapshot, active/status state and ETA | Map onto existing queue and journal; verify state transitions and recovery rather than import Android coroutine code. |
| service/DownloadService.kt | Storage path discovery, cached directory scanning, size on disk | Adapt to fixture volumes and filesystem sandbox; distinguish partial folders from completed installs. |
| luatools/ManifestSource.kt | Provider definition and source list | Independent provider metadata fixture. Credentials and source success never create a real Steam license. |

## Deferred review — Steam authorization

Account, licence, depot and manifest decisions are independently testable boundaries.
Use positive, negative, expired and unavailable synthetic responses exclusively in the
offline fixture suite. Do not substitute fixture grants for production entitlement checks,
inject external depot keys, or use real Steam content in the simulation. The fixture
repository lives in tests, and is not a production authorization implementation.

## Acceptance sequence

1. Session lifecycle: sign in, save, restore, sign out, stale-session rejection.
2. Library snapshots: fixture licenses, app records, refresh, public catalogue separation.
3. Provider selection: offline response, error, timeout, fallback and sanitized diagnostics.
4. Download lifecycle: selected DLC/branch, partial progress, cancellation, restart,
   resume and completion against generated harmless fixture files.
5. Existing Windows integration and full application regression; no PS5 promotion until
   applicable platform and authorization tests pass.

Live Hubcap account-status authentication passed on run 46953870920 (HTTP 200 valid,
401 invalid). That does not validate the production authenticated manifest transport.
No live manifest/download transport is introduced by this fixture-only change.
