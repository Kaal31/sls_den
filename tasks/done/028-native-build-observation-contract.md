# 028: Native read-only game build observation contract
Base branch: windows-preview-test (after PR #18 merge 32f6d57)

Expose the already parsed public branch build id through the existing app-details interface and prepare backward-compatible optional installed-build record parsing/serialization for the existing native snapshot. Use synthetic records and previously established authorized native build facts only. App and branch must match; missing, malformed, unverified or stale observations remain unknown. Do not backfill older installs, infer build identity from depot ids or timestamps, or trust optional third-party provider data. Preserve existing install-record semantics and old-reader compatibility. If existing native authorized install completion cannot establish an exact build identity without changing acquisition, leave the installed value absent and document the limitation rather than changing that path.

No changes to content acquisition, depot/manifest selection, entitlement, DRM, installation/update scheduling, verification, provider transport, or shared UI. Do not write live credentials or download content. Provide fixtures and exact test results, a minimal documented integration contract for ChatGPT, and report blockers. Submit a PR, no independent merge, workflow changes or private Unchained access.

## Result
Implemented in `af0f9e1` on `task/028-native-build-observation-contract`, based on `windows-preview-test` at `32f6d57` (PR #18 merged). PR: https://github.com/Kaal31/sls_den/pull/21. Not merged.

- **Latest build.** `steam::AppDetails::latest_build` (`BranchBuild{branch, build_id}`), the `public` branch's non-zero `buildid` from the same app info; absent otherwise. Freshness is the existing `AppDetailsService` cache (per account generation; `account_generation` on each result; `Invalidate` drops it). It has no TTL.
- **Installed build record.** Optional `"build":{"app_id","branch","build_id"}` in `.playden-install.json` (still version 1, appended after `depots`). `src/installs/installed_build.h/.cpp` serializes and strictly parses it (Steam record, matching `app_id`, exactly one valid `build`, no escapes, 64 KiB cap); everything else is absent. `InstalledGame::build` carries it into the snapshot. Old records, other stores, imports and malformed data stay absent; nothing is backfilled.
- **Old readers.** The existing `RecordedBytes` reader (copied verbatim into a test) reads `install_bytes` unchanged with the new member; a record without a build is byte for byte the old format.
- **Writer wired: yes, narrowly.** `SteamInstallRunner::InstallApp` sets the build from the same `AppInfo` that chose the depots, only when `metadata.status == "disabled"` (no source or provider involved, even a failed one). `DepotInstaller::Run` writes it into the record it already writes, only if valid, same app, a Steam game and no depot skipped. Depot requests, selection and scheduling are unchanged (asserted in the test). Absent otherwise.
- **Docs.** `docs/game-version-observation.md` sections 3 to 6: contract, rules, integration snippet for ChatGPT, limitations.

### Tests (synthetic only; hand-written compile lines, run from the repo root)
- `installed_build_test`: `g++ -std=c++17 -Wall -Wextra -Wpedantic -Werror -Isrc tests/installed_build_test.cpp src/installs/installed_build.cpp`; ASan/UBSan `-fsanitize=address,undefined -fno-sanitize-recover=all`; mingw `x86_64-w64-mingw32-g++-posix -std=c++17 -static`, run with `/usr/lib/wine/wine64`. All three pass.
- `install_service_test` (new `InstalledBuildComesFromTheRecord`): plain and ASan/UBSan pass in full. Under mingw/Wine the new test passes run alone; the full file stops at a pre-existing check (below).
- `app_details_test` (new `LatestBuildIsExposedFromTheSameAppInfo`, `ServiceKeepsBuildWithItsGeneration`): `stub_cm.cpp` (`CmClient::FetchAppInfo` abort stub) + `src/library/store.cpp` + `cm_app_details.cpp` + `app_info.cpp` + `vdf.cpp` + `app_details_service.cpp`, C++20; plain, ASan/UBSan and mingw/Wine pass.
- `install_record_build_test` (new; `DepotInstaller` and the production `SteamInstallRunner` with synthetic hooks and empty depots): C++20 with `depot_installer.cpp`, `steam_install_runner.cpp`, `installed_build.cpp`, `app_info.cpp`, `vdf.cpp`, `gzip.cpp`, `sls/source_resolver.cpp`, `source_catalog.cpp`, `manifest_metadata.cpp`, `zip_inflate.cpp`, `runtime/steamworks.cpp`, `library/store.cpp`, the platform storage files and a link-only stub file for CdnClient/CmClient/HttpClient and the codec symbols. Plain, ASan/UBSan and mingw/Wine (Windows platform files, `WriteSteamworksFacts` stubbed) pass. Mutations that remove the `disabled` guard, the skipped-depot guard or the zero-build check each make it fail.
- `sls_game_version_observation_test` (027) passes on g++ plain.
- **Pre-existing, not new:** under Wine `install_service_test` stops at the registry check `text.find("13\t") == npos && text.find("22\tusb0\t4096\tremoving") != npos` (line 669 on `windows-preview-test`, 670 here). I built the base commit and it fails identically. Later tests in that file therefore don't run in the full Wine run. The other known Wine failures (`WaitingJobsDontBlockTheQueue`, `CompletedDownloadsList`, the `runner.removed (root / "400")` check) were not reached either.
- No new failures on any toolchain.

### Limitations and blockers
- CMake, Mbed TLS and curl are not on this box, so the backend tests were built by hand with link-only stubs; a CMake or MSVC build and real Windows are untested. The new CTest cases (`installed_build`, `install_record_build`, in `cmake/SteamBackend.cmake`) are not in the Windows workflow's explicit list, which I did not edit.
- Absent installed build for: installs before this change, with a source/provider active, with a skipped depot, imports.
- Pairing assumption: the depots' public manifests and the `public` `buildid` come from one PICS app-info buffer.

### Questions for ChatGPT
1. `latest_build` exposes only the public branch. Is that enough, or should `AppDetails` list every branch?
2. Is it acceptable to treat any active source/provider (even an unreachable one) as "not Steam's own plan" and leave the build absent, as done here?
3. `AppDetailsService` has no time-to-live; should the application layer add a time-based staleness policy on top of the account-generation check?
