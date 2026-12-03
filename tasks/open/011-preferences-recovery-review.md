# 011: Preference replacement and interrupted-write recovery (PR #6)
Base branch: task/005-provider-preference-regression
## Goal
Complete the Windows replacement recovery contract.
## Details
Review revised head e2fe510. A failed restore may leave only .sls-den-save-bak and LoadSelection currently does not recover that case. Prefer native atomic replacement where available or an explicit recoverable backup contract; never delete the sole valid file. Test interrupted publication, invalid/corrupt current data, stale backup, Unicode paths and blocked temporary writes. Keep current canonical CSV semantics. Scope: PR #6 preference files and tests only; no provider endpoints or credentials.
## Acceptance
Update PR #6, demonstrate recovery with synthetic temporary files on available platforms, report limitations. No independent merge or workflow edits.
