# 015: PS5 platform adapter readiness audit
Base branch: windows-preview-test
## Goal
Prepare the Phase 4 native integration plan without porting the Windows UI.
## Details
Review the existing PS5 host, title runtime, platform storage and native build entrypoints. Identify platform-specific interfaces for ordinary account settings, secure local storage, controller input, public catalog browsing, configuration edits and cloud sync. Document which existing capabilities can be reused and which require hardware verification. No implementation of provider authentication, manifest retrieval, DRM changes, or launch bypasses. Avoid changes to shared host or workflows.
## Acceptance
Docs-only PR mapping existing interfaces, portability dependencies and physical test prerequisites. Report gaps and questions; no private Unchained access.
