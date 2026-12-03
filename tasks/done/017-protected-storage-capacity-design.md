# 017: Generic protected local record capacity design
Base branch: windows-preview-test
## Goal
Evaluate a secure, reusable Windows storage approach for ordinary application account records larger than Credential Manager's single-blob limit.
## Details
Read the existing credential_adapter, session_store and platform storage interfaces as references only. Compare OS-protected local storage options, atomic publication, migration, permission scope, clear/recovery and size bounds. Use dummy strings only. Do not implement provider login, token retrieval/refresh, manifest endpoints or production credential adapter changes. Keep Windows/PS5 platform differences explicit. No real secrets.
## Acceptance
Docs-only design PR with proposed generic storage contract, migration risks, and synthetic test plan. ChatGPT owns eventual account integration. No independent merge.

## Result
PR: https://github.com/Kaal31/sls_den/pull/10 (base `windows-preview-test` at `f409262`; head `90e03b8`; not merged). Docs only: `docs/protected-storage-capacity-design.md`, plus a one-line pointer in `docs/lua-den-discovery-auth-roadmap.md`. No production storage, credential adapter, workflow, or host changes. No provider login, token retrieval/refresh, or manifest endpoint design. No real secrets. No private Unchained access. Tests not implemented in this PR (docs-only plan only).

Recommended Windows approach: current-user DPAPI (`CryptProtectData`, `CRYPTPROTECT_UI_FORBIDDEN`, not machine-scope) plus owner-only NTFS ACLs, published as a single ciphertext file through the existing `WriteAtomicPrivate` temp-and-rename path. Proposed plaintext cap: 64 KiB. Chunked Credential Manager entries, a split CredMan-for-small / files-for-large policy, and plaintext ACL files for this record class were compared and rejected as the primary backend. PS5 has no CredMan/DPAPI; a Windows-only backend does not complete that path. Atomic publication, migration from `session-v1` / legacy split entries (file present is authoritative; never fall back to obsolete CredMan), clear/recovery order, and a dummy-string synthetic test plan are documented. Steam `session.v1` is not migrated here. ChatGPT owns eventual account integration.

## Questions
1. Is a 64 KiB plaintext cap appropriate for the first account-record integration, or should the cap change with evidence from expected encoded size?
2. Is it acceptable that rolling back to a CredMan-only build after a successful migration requires the user to sign in again?
3. Should Steam `session.v1` later adopt this DPAPI-and-ACL contract, or remain ACL-private files only?
4. Is there a roaming-profile requirement that would conflict with keeping records in the non-roaming private app root (today's `CRED_PERSIST_LOCAL_MACHINE` behaviour)?
5. Should the first PS5 backend stay on `WriteAtomicPrivate`, or wait for a validated `WriteDurable` / official OS secret API before storing account records on console?
