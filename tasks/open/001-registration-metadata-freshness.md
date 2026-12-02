# 001: Registered-game metadata freshness and persistence
Base branch: windows-preview-test

## Goal
Add deterministic metadata freshness and durable refresh state to the existing registration registry. Cached catalogue information should survive a failed refresh and restart.

## Details
- Work from validated base 3291d0b2025445a7d958184511a5587151dac04c or a newer validated head.
- Inspect src/sls/added_game_registry.h and tests/sls_added_game_registry_test.cpp.
- Add versioned backwards-compatible timestamps and freshness evaluation, using an injectable clock or explicit current-time parameter.
- Exercise missing/old timestamps, clock rollback, successful refresh, failed refresh retaining the prior snapshot, atomic persistence and migration.
- Use synthetic metadata and temporary directories only. A registration remains distinct from an installed game or a Steam licence.
- Limit edits to the registry and its existing unit test. Do not alter provider networking, native installation, entitlements, UI or workflows.
- Respect the task board rule: do not access or reference the private Unchained repository.

## Acceptance
- Existing registry tests and new deterministic cache tests pass.
- A failed save or refresh leaves previous metadata intact.
- Legacy registry entries remain readable and can be refreshed.
- Submit a PR from task/001-registration-metadata-freshness targeting windows-preview-test. Record test output, compatibility decisions and remaining questions in the task Result. Do not merge or promote independently.
