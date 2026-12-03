# 012: Windows validation coverage and command plan
Base branch: windows-preview-test
## Goal
Prepare an exact low-cost validation plan for the new agent tests without changing CI configuration.
## Details
Audit existing workflows and CMake targets. Task 007 found that several parser, preference and library tests are not executed by Windows CI. Identify which tests can be compiled/run with the existing clang-cl/MSVC environment, dependencies, source lists and portable equivalents for POSIX-only organization fixtures. Draft a minimal proposed patch as documentation (not an actual workflow change). Identify coverage that truly needs a host or PS5 environment.
## Acceptance
Submit docs-only PR with reproducible commands, expected results, limitations and recommended existing workflow additions. No new workflows, changes to CI, production code or private repositories.
