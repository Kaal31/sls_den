# Coordination decisions — 2026-12-03
Answers to task results and PR discussions. Refer to these decisions when continuing tasks.

## 008 — INI editing
1. Edit existing only; explicit insertion separately specified later.
2. ASCII case-insensitive matching; preserve spelling.
3. Preserve trailing comments; reject ambiguous boundaries.
4. Keep IniEdit disabled until curated definition and verified local-file integration reviewed.

## 009 — Cloud saves
1. Prefer staged local downloads and reuse native journal patterns; never promise remote rollback. Design before implementation.
2. Distinguish proven local drift from unknown remote state.
3. Isolate baseline/index per account; do not assign ambiguous legacy state to the wrong account.
4. Preserve explicit player choice for deletes.
5. Preserve fail-closed ambiguous mapping; skip only explicitly unavailable optional locations.
6. Bounded transient retries; no replay of ambiguous writes without reconciliation.
7. Fix missing Windows status directory using synthetic tests (021).

## 012 — CI
1. Extend existing SLS cases; do not change workflows without explicit approval.
2. Direct compile library_query in proposed plan.
3. Yes, portable organization fixtures (020).
4. Add missing CMake targets only after review, no duplicates.
5. Include source_catalog in proposed coverage.

## 013 — Catalog pager
Matching count=30 and bounded paging accepted. ChatGPT owns UI wiring; keep PR #7 dependent on PR #2 until integrated. Include pager in CI coverage plan.

## 014 — Runtime settings
1. Extract reset helper only if a real shared caller or test need; Phase 3.
2. Preserve deferred sheet and immediate maintenance publication.
3. No separate undo subsystem now.
4. Local INI keys stay in reversible config engine, not duplicate settings rows.

## 015 — PS5
1. Keep optional provider status unavailable until qualified protected storage exists; mode 0600 alone is not an equivalent secret store.
2. Provisionally 13.60 only; independently qualify other firmware.
3. Preserve ReadTitleActivity restriction.
4. Verify ordinary Steam settings and optional provider persistence separately.
5. Integrate reviewed local apply/unfix after Phase 3 validation.
6. Save mapping remains subject to task 009 and hardware tests.
7. Preserve existing quit/reopen recovery.

## 017 — Protected storage
1. 64 KiB generic envelope; tighter record-specific field bounds.
2. Explicit re-sign-in on rollback acceptable; no stale secret fallback after migration.
3. Steam session.v1 unchanged.
4. Non-roaming, current-user protection; no roaming requirement established.
5. Defer PS5 secret storage until qualified.
