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
