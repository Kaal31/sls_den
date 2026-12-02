# 005: Provider preferences migration and restart regression
Base branch: windows-preview-test

## Goal
Validate durable provider selection settings and their compatibility across restarts and legacy preferences.

## Details
- Base on 3291d0b2025445a7d958184511a5587151dac04c or newer validated head.
- Inspect src/sls/provider_preferences.h, tests/preferences_test.cpp and the existing provider preference serialization tests.
- Cover disable/enable round-trip, default restoration, malformed/unknown preference entries, legacy migration, failure to save and preservation of unrelated settings.
- Use synthetic provider IDs and temporary directories; no live manifest access, credentials, provider endpoint additions, or authorization changes.
- Limit edits to provider preference persistence and its independent tests; do not edit credential_adapter, luatools_auth, luatools_http, native_source_fetch, registry, catalogue, installer, simulation, or workflow files.
- Respect the task-board prohibition on accessing or referencing private Unchained code.

## Acceptance
- Existing preference tests and new deterministic cases pass.
- No secret values enter preference files or diagnostics.
- Submit PR from task/005-provider-preference-regression targeting windows-preview-test. Include test results and migration behavior in Result. Do not merge independently.
