# 008: Local INI value editing model
Base branch: windows-preview-test

## Goal
Prepare Phase 3 support for editing individual values in ordinary user-owned game configuration files while preserving unrelated content.

## Details
- Start from validated base 74a98919d15cea7e4e8d5f1b9e30e9ce5353e47c or a newer validated head.
- Inspect the existing config_fix and game_fix_service interfaces to determine the narrowest reusable in-memory text-editing helper. Add isolated files for the helper and standalone tests; do not edit config_fix files or their tests while PR #3/task 007 are in progress.
- Use only harmless synthetic INI text, such as audio volume, window dimensions and accessibility settings. Preserve comments, unrelated sections/keys, blank lines and LF/CRLF style. Define behavior for duplicate keys/sections, missing keys, empty values, malformed records and non-ASCII text. Do not silently overwrite ambiguous input.
- No disk writes, network, remote scripts, executable patches, licence or DRM changes. The existing reversible configuration engine will own eventual disk operations and backup/restore. Do not add a second fix engine.
- Do not modify shared UI, provider authentication, installer, or CMake/workflow files. Document the intended integration/test registration for later review.
- Respect the board rule against accessing or referencing private Unchained code.

## Acceptance
- Portable C++ standalone tests pass, including no-op, existing-key edits, formatting preservation, missing keys and ambiguous input.
- Report the exact public helper contract, implementation limitations, and test commands/results.
- Submit PR from task/008-local-ini-edit-model targeting windows-preview-test. Do not merge independently.
