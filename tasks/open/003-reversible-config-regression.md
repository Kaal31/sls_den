# 003: Reversible local configuration regression
Base branch: windows-preview-test

## Goal
Strengthen regression coverage for the existing reversible local configuration editor and its backup/restore lifecycle, preparing later compatibility work without modifying game executables.

## Details
- Start from validated base 3291d0b2025445a7d958184511a5587151dac04c or a newer validated head.
- Inspect src/sls/config_fix.h, src/sls/config_fix.cpp and tests/sls_config_fix_test.cpp.
- Use temporary directories and harmless generated text configuration files to cover repeated application, restoration, missing originals, failure during persistence, user changes after application, and invalid paths.
- Preserve unrelated settings and existing path restrictions. No executable patches, DRM changes, launch bypasses, remote scripts, external fix downloads or entitlement changes.
- Limit edits to the local configuration module and its tests. Do not modify shared UI, installer code or workflows.
- Respect the board's prohibition on accessing or referencing the private Unchained repository.

## Acceptance
- Existing config tests and additional regression cases pass.
- Original bytes are restored exactly when a restore is appropriate; unrelated user edits are not silently overwritten.
- Submit a PR from task/003-reversible-config-regression targeting windows-preview-test. Include test results and limitations in Result. Do not merge or promote independently.
