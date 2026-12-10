# 026: Registration removal during active operations — regression tests
Base branch: windows-preview-test (use current head after the live navigation fixture correction 45b608f)

## Goal
Close the Phase 1.3 removal edge cases through tests, rather than a new removal feature or pipeline. Existing registration removal must not cancel or uninstall independently managed content.

## Scope
Use isolated synthetic registrations and injected local discovery/status and installation snapshots. Cover queued discovery removal, removal while an active result is outstanding, late success/failure after removal, re-registering the same identity before an old result returns, and removal while native download or install state exists. Verify persistence across a restart and no unintended native install, cancel, or uninstall request. Use actual supported navigation actions for live model tests; route: actions are simulation-only. Do not change production UI, acquisition, authorization, provider transport, or installer. If a test exposes a defect, report it with a minimal reproduction instead of redesigning the interface. Coordinate with ChatGPT before touching existing offline_host.cpp navigation fixture; prefer an isolated existing test target or separate fixture.

## Acceptance
Submit a PR, exact test commands/results and remaining limitations, including any defect that requires a main application fix. No independent merge or workflow changes. No private Unchained access.
