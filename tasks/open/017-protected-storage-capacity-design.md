# 017: Generic protected local record capacity design
Base branch: windows-preview-test
## Goal
Evaluate a secure, reusable Windows storage approach for ordinary application account records larger than Credential Manager's single-blob limit.
## Details
Read the existing credential_adapter, session_store and platform storage interfaces as references only. Compare OS-protected local storage options, atomic publication, migration, permission scope, clear/recovery and size bounds. Use dummy strings only. Do not implement provider login, token retrieval/refresh, manifest endpoints or production credential adapter changes. Keep Windows/PS5 platform differences explicit. No real secrets.
## Acceptance
Docs-only design PR with proposed generic storage contract, migration risks, and synthetic test plan. ChatGPT owns eventual account integration. No independent merge.
