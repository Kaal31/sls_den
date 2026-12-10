# 027: Read-only game version observation support — Phase 1.3
Base branch: windows-preview-test

## Goal
Provide the supporting native read-only data contract for version-change detection in the application. ChatGPT owns the interface and integration. Existing steam::AppInfo already exposes branch build identifiers in branches; determine whether a comparable installed build identifier is actually recorded by the native service.

## Scope
Inspect existing Steam app details, native install records and UI snapshot interfaces. Reuse trustworthy public or authorized build-version metadata only. Implement a small isolated comparison helper with synthetic opaque build identifiers, explicitly scoped to the same app and branch, and statuses unknown, unchanged, changed. Distinguish unavailable/stale data and mismatched identities from a known change. Do not infer an installed version from registration timestamps, filenames, source/depot identifiers, or optional provider data. If installed build identity is absent, document the smallest native contract required and leave it unknown. No changes to provider access, content acquisition, depot selection, DRM, entitlement decisions, installation/update operations, or shared UI. No real credentials or external downloads.

## Acceptance
Report native data availability, exact interface and tests, and integration instructions in a PR. Use only public/authorized data and synthetic fixtures. No second installation pipeline, workflow edits, independent merge, or private Unchained access.
