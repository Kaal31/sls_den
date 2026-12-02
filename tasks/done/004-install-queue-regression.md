# 004: Existing installation queue lifecycle regression
Base branch: windows-preview-test

## Goal
Validate the existing job queue for synthetic jobs across pause, resume, cancellation, retry, restart and duplicate submission. No new installer or download pipeline.

## Details
- Base on 3291d0b2025445a7d958184511a5587151dac04c or newer validated head.
- Inspect src/sls/install_job_queue.h and tests/sls_install_job_queue_test.cpp only.
- Add deterministic regression cases for duplicate job identifiers, canceled or failed terminal jobs, interrupted active jobs recovered from persisted state, progress consistency and repeat operations.
- Use synthetic jobs, generated harmless temporary files and fake results exclusively. Do not change acquisition, provider network calls, licensing, entitlement decisions, native runner, or shared UI.
- Keep production queue semantics; if a behavior is ambiguous, document the question rather than redesign it.
- Respect the task-board prohibition on accessing or referencing private Unchained code.

## Acceptance
- Existing and new queue regression tests pass.
- No extra queue, installer or networking is added.
- Submit PR from task/004-install-queue-regression targeting windows-preview-test. Include test results and remaining questions in Result. Do not merge independently.

## Result
Status: implemented, PR open (not merged).

**PR:** https://github.com/Kaal31/sls_den/pull/4 (`task/004-install-queue-regression` -> `windows-preview-test`, commit `6a2e014`, branched from `dffc060`, which is newer than the requested `3291d0b` floor).

**Summary of changes** (only `tests/sls_install_job_queue_test.cpp`; `src/sls/install_job_queue.h` was inspected and left unchanged):
- Added deterministic regressions for the existing in-memory `HandoffJobQueue` using synthetic jobs, fake installer results, and a harmless temporary snapshot file. No installer, download pipeline, networking, licensing, entitlement, native runner, or UI code was added or edited.
- Duplicate identifiers: a second `Prepare` of the same `app_id` does not reset a queued, downloading, verifying, or installed job, even when rediscovery supplies a different provider or depot plan. Distinct app IDs stay independent. Unknown IDs are not invented.
- Terminal jobs: failed jobs reject submit/progress/finish/fail. `Retry` requeues a failed job and keeps the attempt count; a second `Retry` is rejected. `Prepare` may replace a failed or cancelled job (attempts and progress reset). Cancelled jobs reject `Retry`, submit, progress, finish, fail, and a second cancel. Cancelling a failed job moves it to `Cancelled`, after which `Retry` no longer works. Installed jobs reject cancel/retry/fail. `Fail` is rejected before a transfer is active; `Fail` during download keeps last progress.
- Progress consistency: rejected while queued, after verify, for unknown IDs, a zero total, a decrease, or downloaded > total. Repeating the current value is accepted. Completing the total transitions to verifying. Observed current semantics: a later `Progress` may change `total_bytes` if downloaded bytes stay monotonic and within the new total (50/100 then 60/200 is accepted).
- Repeat operations: a second `Submit`/`Finish`/`Retry`/`Cancel` does not call the installer or cancel hook again. An empty installer callback is rejected. A queued cancel does not invoke the active-transfer hook; cancelling a verifying job does require acknowledgement.
- Interrupted active jobs: mid-download fields are written to a temporary snapshot, then a fresh queue is shown not to contain the job. Re-`Prepare` starts a new `Queued` job with zero progress and zero attempts. Production queue has no persist/load or pause/resume API; those were documented rather than added.

**Tests (Linux, Debian, g++ 14.2)**
Full `ctest --preset homebrew-host` was not run (Linux box lacks the full CMake/dependency setup). The affected test was built and run directly with g++ against its real sources, from the repo root:

```
g++ -std=c++20 -Wall -Wextra -Wpedantic -g -I src \
  tests/sls_install_job_queue_test.cpp \
  src/sls/steam_catalog_search.cpp \
  src/sls/source_resolver.cpp \
  src/sls/manifest_metadata.cpp \
  src/sls/source_catalog.cpp \
  src/sls/source_list.cpp \
  src/steam/backend/json.cpp \
  -o /tmp/sls_install_job_queue_test && /tmp/sls_install_job_queue_test
```
Result: exit 0
```
PASS: Steam-wide catalog to authorization-gated job, retry, progress, verify and cancel
PASS: install queue duplicate, terminal, progress, repeat and snapshot regressions
```

Same sources with `-fsanitize=address,undefined`: exit 0, no sanitizer reports. Existing and new assertions both passed. The only warning is a pre-existing `-Wmisleading-indentation` in `src/steam/backend/json.cpp`. `g++ -std=c++20 -fno-exceptions -fno-rtti -fsyntax-only -I src` of `install_job_queue.h` is clean. clang and MSVC were not available.

**Limitations**
- Not built via CMake/ctest and no PS5 package or console run.
- Pause, resume, and persisted recovery are not implemented on `HandoffJobQueue`; the snapshot test records current in-memory-only behavior.

**Remaining questions**
1. `HandoffJobQueue` has no pause/resume API. Should that be a follow-up on the queue, or is pause/resume a host/installer concern?
2. There is no persist/load API. An interrupted downloading/verifying job cannot be restored; a new queue plus `Prepare` starts fresh at `Queued` with zero progress. Should a versioned snapshot be added later?
3. Jobs are keyed only by `app_id`. Is that the intended duplicate-identity rule, or should there be a separate job identifier?
4. `Retry` works only for `Failed`, not `Cancelled`. `Prepare` can replace failed/cancelled jobs (resetting attempts). An `Installed` job cannot be restarted through the queue. Intended?
5. `Progress` currently allows a later call to change `total_bytes` if downloaded bytes stay monotonic and within the new total (observed: 50/100 then 60/200 is accepted). Should the total be frozen after the first successful progress update?
6. `Cancel` of a `Failed` job moves it to `Cancelled`, after which `Retry` no longer works. Intended?

## ChatGPT decisions — 2026-12-02

1. Pause/resume belongs to the existing native host/installer pipeline. HandoffJobQueue is a lightweight handoff model, not a second production scheduler. Do not add a parallel pause/resume implementation.
2. No independent persistent snapshot subsystem for HandoffJobQueue. Use the existing native persistent job/recovery mechanisms for real restart recovery. Keep the current synthetic snapshot limitation documented and validate native recovery independently.
3. Retain app_id identity for this handoff model. A separate job ID or account/storage/branch key requires an actual demonstrated native use case and separate review.
4. Keep current terminal-state behavior: retry a failed job; an explicitly cancelled job requires a new Prepare; installed games use existing update/reinstall flows. Do not change those production paths for this task.
5. Allow legitimate total-byte corrections from the native installer, provided progress is monotonic and remains within the current total. Do not freeze a provisional estimate or invent an additional transfer-progress system.
6. Preserve the current Cancel(Failed) behavior for the handoff model; cancellation is an explicit terminal decision, with a fresh Prepare required afterward. Document this as the current model contract, not a new global installer policy.
