# 016: Native install journal recovery regression audit
Base branch: windows-preview-test
## Goal
Validate existing native installer restart/recovery behavior without adding an installer or modifying content access.
## Details
Review tests/depot_installer_test.cpp, tests/install_service_test.cpp and existing journal/recovery interfaces. Extend isolated tests only where current APIs support synthetic interrupted local file operations, progress accounting, cancellation and restart reconciliation. Use generated harmless bytes, fake records and temporary directories. No real downloads, keys, manifest provider calls, license changes, executable patches, or production installer edits. Do not touch tests/sls_native_install_runner_test.cpp (ChatGPT-owned).
## Acceptance
Report exact tests and remaining gaps, submit PR with isolated test changes. No new workflow or separate recovery pipeline; no independent merge.
