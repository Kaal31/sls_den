# Existing Steam Cloud save mapping and offline conflict audit

Phase 5 should reuse Playden's current Cloud pipeline (`CloudSync`, `SteamCloudRunner`, `CloudService`) rather than add a second synchronizer. This inventory is based on the sources below at `windows-preview-test` head `a5ff781d7363f962432fdb2c58146e460bc058f1` (newer than the validated base `74a98919d15cea7e4e8d5f1b9e30e9ce5353e47c`; the cloud mapping, sync, runner, service and their tests are unchanged between those commits). The inventory itself edited no production sync, runtime, UI, installer, authentication or workflow files; the 021 follow-up changed only `CloudService::SaveStatus` on Windows. No real network, credentials or real saves were used.

Inspected: `src/steam/backend/cloud_mapping.*`, `cloud_sync.*`, `steam_cloud_runner.*`, `src/steam/cloud_service.*`, `tests/cloud_service_test.cpp`, `tests/steam_cloud_test.cpp`. Message codecs in `cloud_messages.*` are noted where they bound the engine.

Legend:

- **Implemented:** present in production code.
- **Fixture-tested:** covered by the standalone tests with generated local files and the in-memory `FakeCloud` / fake `CloudRunner` (no live Steam).
- **Missing:** not implemented, or implemented only in a weaker form than a full Phase 5 pipeline would need. Gaps are reported as follow-ups, not filled in here.

## Local path mapping

| Topic | Status | Interfaces |
| --- | --- | --- |
| Windows UFS roots to a Wine/prospero prefix or the game folder | Implemented, fixture-tested (`ParsesUfsAndMaps`, end-to-end downloads) | `BuildSaveMapping`, `SavePaths`, `SaveRoot`, `kPrefixUserFolder` |
| Account tokens `{64BitSteamID}` / `{Steam3AccountID}`; unsigned IDs leave the mapping unusable | Implemented, fixture-tested | `BuildSaveMapping` |
| Bare Cloud names under the emulator `userdata/<appid>/remote` tree | Implemented, fixture-tested | `kEmulatorUserData`, `SavePaths::LocalFor` / `RemoteFor` |
| Case-insensitive identity, glob `*` / `?`, recursive rules, root aliases (`SteamCloudDocuments`, …), path-traversal refusal | Implemented, fixture-tested | `GlobMatch`, `LocalSavePath::key`, `SavePaths` |
| Mac/Linux native roots, unless a Windows `rootoverrides` maps them | Missing (dropped or unresolved). One unresolved location makes `SaveMapping::usable()` false, so the whole game becomes `PlanStatus::kUnsupported` | `BuildSaveMapping`, `SaveMapping::usable`, `CloudSync::Check` |
| Ambiguous rules that map one Cloud name to two local slots | Implemented (`LocalFor` sets `error`); not fixture-tested | `SavePaths::LocalFor` |

## Upload / download planning and apply

| Topic | Status | Interfaces |
| --- | --- | --- |
| Plan from a full changelist plus a local scan: download, upload, unchanged, conflict, unavailable | Implemented, fixture-tested (first sync, later upload, both-sides conflict, missing game folder) | `CloudSync::Check`, `Decision`, `Action`, `CloudPlan` |
| First overwrite of Cloud saves from this console asks (`first_overwrite`); later uploads on a trusted baseline do not | Implemented, fixture-tested | `CloudPlan::first_overwrite`, `Baseline::uploaded`, `CloudSync::Check` / `Apply` |
| First upload with no baseline needs account confirmation | Implemented, fixture-tested (engine and, in this change, `CloudService`) | `PlanStatus::kNeedsAccount`, `CloudSync::Apply(..., confirm_account)` |
| SHA-1 / size checks, unzip of compressed downloads, HTTP/transport failures, change-number guard between Check and Apply | Implemented, fixture-tested | `CloudSync::Apply`, `DecodeFileDownloadResponse` |
| Local and Cloud copies backed up under `state_root/backup/` before replace or remove; backups pruned to five | Implemented; backup-on-replace fixture-tested; prune not fixture-tested | `CloudSync::Apply`, `CloudSync::RemoveLocal` |
| Atomic writes (`.playden-partial`) and skipping those names in a scan | Implemented; not directly fixture-tested | `WriteFileAtomic`, `Enumerate` |
| Progress callbacks during Apply | Implemented, fixture-tested | `ApplyProgress`, `SteamCloudRunner::SetProgress` |
| Per-file `Action::kUnavailable` when the game folder is missing (kept bottle): those Cloud files are never transferred | Implemented, fixture-tested | `CloudSync::Check`, `MissingGameFolder` |
| `SteamCloudRunner` binds Apply to the location actually checked; no bottle yet refuses a transfer | Implemented, fixture-tested | `SteamCloudRunner::Check` / `Apply`, `SaveLocation` |
| Re-upload requested by Steam for an otherwise identical file | Implemented, fixture-tested in this change | `RemoteFile::reupload_requested`, `CloudSync::Check` |
| Unmapped Cloud names noted on the plan, not transferred | Implemented, fixture-tested in this change | `CloudSync::Check` |
| Encrypted tickets or encrypted upload plans | Implemented as a hard refusal; not fixture-tested | `CloudSync::Apply` |
| Quota / `max_num_files` from `CloudSaveInfo` | Missing (only local caps `kMaxLocalSaveFiles` / `kMaxLocalSaveBytes` and remote file cap `kMaxRemoteFileBytes`) | `CloudSaveInfo`, `CloudSync::Check` |
| Changelist deltas | Missing: `DecodeChangelistResponse` refuses them. `Check` always requests a full list (`synced_change_number` 0). `QuickCheck` compares change numbers only | `DecodeChangelistResponse`, `DecodeChangelistChangeNumber`, `CloudSync::Check` / `QuickCheck` |

## Conflicts, absent files and deletes

Timestamps never pick a winner. A file changed on both sides since the last trusted baseline is `Action::kConflict` for the player.

| Topic | Status | Interfaces |
| --- | --- | --- |
| Both sides changed; `Resolution::kUseLocal` / `kUseCloud` | Implemented, fixture-tested | `CloudSync::Check`, `CloudSync::Apply`, `Resolution` |
| Local file missing, Cloud unchanged since the baseline (deliberate local delete): conflict. UseCloud restores; UseLocal deletes the Cloud copy (after backing it up) | Implemented, fixture-tested in this change | `CloudSync::Check` (the `base && SameContent(*base, cloud)` branch), `Action::kDeleteRemote` |
| Cloud file missing, local unchanged since the baseline (deliberate Cloud delete): conflict. UseCloud deletes the local copy (after backing it up); UseLocal uploads it again | Implemented, fixture-tested in this change | `CloudSync::Check` (the `base && SameContent(*base, local)` branch), `Action::kDeleteLocal` |
| A `RemoteState::kDeleted` changelist entry for a still-present, previously synced local file: same conflict as a missing Cloud file | Implemented, fixture-tested in this change | `RemoteState::kDeleted`, `CloudSync::Check` |
| `RemoteState::kForgotten`: slot is `kUnavailable`, never transferred | Implemented, fixture-tested in this change | `RemoteState::kForgotten` |
| New Cloud file after a baseline (no local, no baseline entry): download. New local file: upload, no account prompt | Implemented, fixture-tested in this change | `CloudSync::Check` / `Apply` |
| Automatic delete of the other side without a player choice | Missing by design in `Check`: `kDeleteLocal` / `kDeleteRemote` appear only after `Apply` resolves a conflict | `CloudSync::Check`, `CloudSync::Apply` |

## Retries, interrupted operations, disconnect and restart

| Topic | Status | Interfaces |
| --- | --- | --- |
| Automatic retry of a failed Check or Apply, or persisted retry state | Missing. The attempt fails with a short "Try again" message. `CloudService` will run another Sync only when asked. Two failed checks in a row end a multi-game job | `CloudSync::Check` / `Apply`, `CloudService::Sync`, `CloudService::RunJob` |
| Resume of a mid-batch upload or a crashed Apply | Missing. There is no transfer journal. `Apply` writes downloads and local deletes before the upload batch. A later failure leaves those local writes in place (fixture-tested in this change). An in-flight batch is aborted with `CompleteAppUploadBatchBlocking(succeeded=false)` when an upload step fails, but a process crash is not recorded | `CloudSync::Apply` |
| Local file or Cloud change-number changing between Check and Apply | Implemented, fixture-tested (Cloud change already; local change in this change) | `CloudSync::Apply` |
| Signed-in account changing between Check and Apply | Implemented, fixture-tested in this change | `CloudSync::Apply` (`AccountKey` vs `CloudPlan::account_key`) |
| Cancel forwarded to the HTTP hook; a cancelled download leaves the local slot alone | Implemented (hooks receive `cancel`); fixture-tested in this change against `FakeCloud`. Live `CmClient` / `HttpClient` cancel paths are not exercised here | `CloudHooks::session` / `http`, `CloudSync::Apply` |
| Offline / unreachable Steam | Implemented as a hard failure: Check returns `PlanStatus::kFailed` / "Steam is not reachable. Try again." QuickCheck leaves `Drift::kUnknown` even when local files have drifted (it will not report `kLocal` without a successful change-number request). There is no offline queue of later uploads | `CloudSync::Check`, `CloudSync::QuickCheck` |
| Process restart after a successful sync | Implemented: `cloud-baseline.txt` and `cloud-index.txt` under `state_root` are enough for a new `CloudSync` to treat the game as in step and to upload a later local edit without asking. Fixture-tested in this change | `LoadBaseline`, `LoadIndex`, `CloudSync::Check` / `QuickCheck` / `Apply` |
| Process restart during a conflict | Implemented: a new `CloudSync::Check` still reports the conflict from the on-disk baseline. `SteamCloudRunner`'s in-memory `plans_` do not survive a restart; `CloudService::Resolve` re-runs Check and then Apply (fixture-tested at service level) | `CloudSync::Check`, `SteamCloudRunner::plans_`, `CloudService::Restore`, `CloudService::Resolve` |
| `CloudService` status restore (`cloud-status.txt`), including `needs-account` and `first_overwrite` | Implemented, fixture-tested (conflict already; the others in this change) | `CloudService::Restore`, `SaveStatus` / `LoadStatus` |
| Failed Sync retried by a later request, once the runner recovers | Implemented, fixture-tested in this change. Not automatic | `CloudService::Sync` |

## Account separation

| Topic | Status | Interfaces |
| --- | --- | --- |
| Baseline and index are tagged with `account_key`; a different signed-in account does not trust them (`kConflict` + `requires_account_confirmation`; QuickCheck is `kUnknown`) | Implemented, fixture-tested | `AccountKey`, `CloudSync::Check`, `CloudSync::QuickCheck` |
| Per-account baseline / index files | Missing. One `cloud-baseline.txt` and one `cloud-index.txt` live per game `state_root`. A successful Check/Apply for account B overwrites account A's files | `SaveBaseline`, `WriteIndex` |

## Service jobs and local removal

Covered by `tests/cloud_service_test.cpp` against a fake `CloudRunner` (not the Steam engine): auto-apply of choice-free transfers, conflict wait, no session, job quick-check vs sync-all, stop-after-current, two failures ending a job, the launch gate, `RemoveLocal` leaving Cloud copies as `kWaiting`, and `Forget`. `CloudSync::RemoveLocal` itself (backup then delete, refused without an index) is fixture-tested in `QuickCheckAndIndex`.

## Follow-ups (not done here)

1. Decide whether a later failure in `CloudSync::Apply` should roll back already-written local downloads, and whether a transfer journal should resume an interrupted batch.
2. Decide whether `QuickCheck` should report `Drift::kLocal` when Steam is unreachable but the on-disk index shows local changes.
3. Store baselines and indexes per account so switching accounts cannot overwrite the other account's last agreement.
4. Confirm that a previously synced delete is always a player choice (current behavior) and never an automatic delete of the other side.
5. Confirm that one unmappable save location should keep failing the whole game (`SaveMapping::usable()`) rather than being skipped like a missing game folder (`Action::kUnavailable`).
6. Automatic retry / backoff inside `CloudSync` (distinct from `CmClient`'s logon backoff), if Phase 5 wants more than "try again".
7. Enforce `CloudSaveInfo` quota and max file counts during planning.
8. UI and installer wiring for conflict / account confirmation, freshness, and check-only kept bottles (`CloudState::kWaiting`) — out of scope for this audit.
9. Real Windows CI for `steam_cloud` / `cloud_service` (no workflow edits here). Tests were run locally as recorded in the pull request.

## Questions

See the pull request and the task Result. The behavioral questions in follow-ups 1–6 should be settled before inventing new production behavior.

## Verification (this change)

Standalone `g++` against the real sources named above, no CMake (the pinned Steam network-deps prefix is not present on this machine) and no live Steam.

- `cloud_service_test` and `steam_cloud_test` (existing cases plus the new ones) passed on Linux, unsanitized.
- Both also passed on Linux with `-fsanitize=address,undefined`. The steam cloud sanitizer link used `-fno-sanitize=vptr` because this standalone binary does not link `CmClient` (tests use `CloudHooks` only).
- `cloud_service_test` cross-compiled with `x86_64-w64-mingw32-g++`. Under Wine 10 (`wine64`) it originally failed an existing `Jobs()` assertion that `cloud-status.txt` was written after Sync, because Windows `SaveStatus` treated a missing state folder as an error when `is_directory` set `directory_error`. Task 021 fixes that: `SaveStatus` now uses `create_directory` the same way the other platforms use `mkdir` (create a missing folder, accept an existing directory, fail closed on an invalid path). The original `Jobs()` check and new `StatusDirectoryPersistence` cases (missing directory created, file where a directory is expected, persistence failure) pass under Wine. `steam_cloud_test` was not cross-compiled: MinGW builds of curl, Mbed TLS and zlib were not available.
- Full Windows CI, the CMake suite, and a PS5 build were not run.
