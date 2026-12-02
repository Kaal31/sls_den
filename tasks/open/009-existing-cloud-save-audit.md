# 009: Existing Steam cloud save mapping and offline conflict regression
Base branch: windows-preview-test

## Goal
Prepare Phase 5 using PlayDen's existing cloud save pipeline rather than introducing a redundant synchronization system.

## Details
- Start from validated base 74a98919d15cea7e4e8d5f1b9e30e9ce5353e47c or a newer validated head.
- Inspect src/steam/backend/cloud_mapping.*, cloud_sync.*, steam_cloud_runner.*, src/steam/cloud_service.* and tests/cloud_service_test.cpp / tests/steam_cloud_test.cpp.
- Inventory already implemented local path mapping, upload/download planning, conflicts, retries, interrupted operations, offline behavior, and account separation. Identify concrete missing functionality.
- Extend existing independent cloud tests with generated local save files or synthetic records, prioritizing local/remote conflicts, absent/deleted files and disconnect/restart behavior where supported by current APIs. Do not add new cloud services, endpoints or credentials. No real network or real saves.
- Limit edits to existing cloud test files and a small audit document under docs/. Do not edit production sync, runtime, shared UI, installer, authentication or workflows. Report production gaps as follow-ups rather than inventing behavior.
- Respect the task-board prohibition on accessing or referencing private Unchained code.

## Acceptance
- Existing and added standalone tests pass where local dependencies allow.
- Audit distinguishes implemented, fixture-tested and missing functionality and names relevant existing interfaces for each gap.
- Submit PR from task/009-existing-cloud-save-audit targeting windows-preview-test. Record exact tests, limitations and questions. Do not merge independently.
