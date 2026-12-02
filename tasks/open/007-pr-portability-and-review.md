# 007: Correct submitted PR portability and review blockers
Base branch: windows-preview-test

## Goal
Bring the six submitted task PRs to a state suitable for Windows integration review. Do not merge them independently.

## Details
- PR #4: tests/sls_install_job_queue_test.cpp uses unistd.h and mkdtemp. Replace those with a portable, unique std::filesystem temporary directory fixture and scoped cleanup.
- PR #6: tests/sls_provider_preferences_test.cpp uses unistd.h, /tmp and mkdtemp. Make the temporary directory fixture portable. Confirm the test is registered in the intended Windows CI/test target (CMake registration alone does not prove Windows execution).
- PR #3: review whether symlink fixtures can be created on unprivileged Windows runners. Keep symlink safety coverage where supported and explicitly report unsupported fixture setup. Review the global fault-injection hook: isolate it from normal production execution and avoid concurrent test-state races.
- PR #1: review downgrade compatibility for revision-4 registry data and the interrupted-write backup path; document an explicit migration/rollback strategy that preserves existing registrations. Do not silently discard records.
- PR #2: check pagination/entity edge cases against the actual existing worker's contract; do not alter worker/UI (separate integration).
- PR #5: confirm new library tests are registered in existing host CI and document any remaining coverage gap.
- Prefer updates to the original PR branches. Do not change my account authentication/session files, installer authorization, provider networking or live content access.
- Only synthetic fixtures, public catalog data and local configuration tests. Respect the board rule against accessing or referencing the private Unchained repository.

## Acceptance
- Portable tests compile on Linux and Windows; report exactly which tests ran and which are unverified.
- Each affected PR records the fixes, limitations and latest head.
- No new workflow or independent merges. If Windows Actions cannot be triggered for task branches under existing CI, report that limitation for integration validation.
- Move this task to done only after the corrections are submitted and results documented.
