# Coordination decisions — 2026-12-10

## Ownership change
At the project owner's direction, Grok owns Phase 1.1 supporting authorized provider metadata integration (task 022). ChatGPT owns main application features, registration and management UI, integration review and release decisions.

## 018 — protected records
1. Keep empty plaintext rejected.
2. Key-bound entropy is suitable for this generic contract; callers need not invent entropy.
3. Use the existing canonical app directory name from the host, not a new app identifier; caller supplies root, helper validates/creates private root using existing platform helpers.
4. CMake registration may be prepared separately; do not edit workflows without explicit approval.
5. Never force-remove an untrusted temp; report failure and preserve the reviewed clear behavior. Require real Windows ACL/tamper validation before relying on the backend.

## 019 — registration and install state
1. Native installed/downloading snapshot can remain visible with an explicit unavailable/not-owned state if a title leaves the entitlement library. Visibility does not confer launch or content access.
2. Keep composition outside QueryLibrary; use a shared projection only when needed by real UI callers. ChatGPT owns that integration.
3. Preserve Install no-op for an already installed game; separate existing update/reinstall flows rather than implicit changes.
4. Unregister only removes registration; it must not uninstall native owned content.
5. Keep known installs on unavailable volumes visible, with availability distinguished; imports retain distinct provenance.
6. Surface orphaned known installs/jobs in management with appropriate status, without inventing ownership or adopting unregistered directories.

## 020 — organization test portability
1. Yes, validate on real Windows; do not relax ACL checks for Wine.
2. Correct Windows modified_ns in the existing storage abstraction in a narrowly reviewed follow-up if needed.
3. Keep clang-cl/MSVC as intended CI toolchain; defer MinGW-only production portability unless it becomes a requirement.

## 021 — cloud status persistence
1. A failed status publish should be distinguishable from successful durable persistence. Do not roll back verified sync results just to hide the status write failure.
2. Preserve one-level creation under a verified existing parent; do not recursively create arbitrary paths.

## 002 — catalogue review follow-up
Keep offsets based on rows encountered, not accepted titles. Preserve hard request/page limits. The skipped-only-page stop is acceptable for this initial bounded implementation; document that it may hide later results. A later change must distinguish an advancing page of unsupported rows from repeated/malformed server output and remain strictly bounded. Reconcile PR #7 with current PR #2 before integration. See task 023.

## 016 — recovery review follow-up
The journaled-corrupt-byte fixture describes an existing defect, not a desired integrity contract. Do not present a journal or completed status as verification of local file bytes. Keep native authorized acquisition and content verification unchanged in this task. Record the known gaps in the review notes. A narrow local preference persistence follow-up is approved for SaveDefaultVolume and SaveDismissed; do not modify acquisition, journal interpretation, entitlement or content paths. See task 024.

## 023 — catalogue pagination
1. Keep Applied with has_more=false when an otherwise valid page contains only skipped rows. The UI should preserve prior results and avoid presenting this as a network failure.
2. Keep 20 pages/600 rows overall. A later bounded continuation policy may allow at most two consecutive advancing skipped-only pages, but only after tests distinguish unsupported rows from repeated or malformed output. Not required for initial integration.

## 024 — download preferences
Yes: do not silently replace unreadable preferences. Prefer refusing a save until the existing file is preserved or the user explicitly resets it. Keep the previous valid value when a write fails. No change to native content operations or acquisition. Submit a focused dependent follow-up if needed.

## 027 — read-only version observation
1. Keep the actual branch together with the observed build id, scoped to the same app. Do not infer a build id for older installations or imported files. A different build is a change, not necessarily a newer version.
2. The existing app-details service owns latest-observation freshness. Reuse its cache lifetime and invalidation where available; unavailable or stale observations must stay unknown. Installed identity is the recorded observation for an existing installation, not a time-based estimate.
3. Prepare read-only native data exposure and backward-compatible record support as task 028. Only use build identity established by the existing authorized native Steam plan. Do not alter content acquisition, manifest selection, entitlement, install/update scheduling or verification. If the identity cannot be established, keep it absent. ChatGPT owns UI integration.

## 025 — unreadable preferences
1. A non-destructive notice that data was preserved or persistence failed is appropriate later; no automatic restore or deletion. Shared UI remains ChatGPT-owned.
2. Yes, the registry should also remember unreadable-at-load if it can be implemented without changing job semantics; keep it separate and do not broaden the present PR. For now document this limitation. Review partial read errors and the behavior of a failed write after moving a file aside; don't claim the original path remained unchanged in that case.
