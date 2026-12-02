# 002: Public Steam catalogue pagination and robustness
Base branch: windows-preview-test

## Goal
Complete the standalone public catalogue search parser's pagination and resilience for ordinary public game discovery.

## Details
- Start from validated base 3291d0b2025445a7d958184511a5587151dac04c or a newer validated head.
- Inspect src/sls/steam_catalog_search.h, src/sls/steam_catalog_search.cpp and their existing catalogue parser tests.
- Verify bounded page size, offset handling, total count, duplicate entries across pages, empty and malformed responses, and escaped title text.
- Keep public discovery separate from registration, licence, installation and launch decisions.
- Use offline synthetic HTML/JSON fixtures. Do not request third-party manifests, credentials or content. Do not edit steam_catalog_worker.cpp, simulation.cpp, installer code, or workflows.
- Respect the board's prohibition on accessing or referencing the private Unchained repository.

## Acceptance
- Existing parser tests and added pagination/error fixtures pass.
- Malformed or empty responses do not produce invented games or indefinite pagination.
- Public search remains read-only.
- Submit a PR from task/002-catalog-pagination targeting windows-preview-test. Record test results and any remaining worker/UI integration separately. Do not merge or promote independently.
