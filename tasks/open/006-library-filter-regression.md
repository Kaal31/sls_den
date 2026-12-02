# 006: Existing library filtering regression
Base branch: windows-preview-test

## Goal
Validate existing library query and organization behavior with synthetic library records, independently of provider discovery.

## Details
- Base on 3291d0b2025445a7d958184511a5587151dac04c or newer validated head.
- Inspect tests/library_query_test.cpp, tests/library_organization_test.cpp and their existing library query/organization modules.
- Add fixture coverage for case-insensitive search, combinations of filters, favorites, sorting stability, empty results, duplicate records, and preservation of existing provenance/ownership distinctions.
- Do not touch public catalogue parser (task 002), registration registry (task 001), shared simulation UI, provider authentication or native installer.
- Do not add live network access, change entitlement handling, or add any game content.
- Respect the task-board prohibition on accessing or referencing private Unchained code.

## Acceptance
- Existing and new library filter tests pass.
- Existing owned/imported provenance semantics are preserved.
- Submit PR from task/006-library-filter-regression targeting windows-preview-test. Include test results and limitations in Result. Do not merge independently.
