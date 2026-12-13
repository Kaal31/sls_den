# Coordination decisions — 2026-12-13

## 028 — native build observation
1. Public branch only for the initial display. Other branches are out of scope until a real user-facing requirement exists.
2. Yes, unknown is correct when an exact installed-build identity cannot be established from the existing native authorized record. Do not infer it. No change to installation decisions.
3. Account generation alone is not time freshness. For now the UI says "Last observed public build", not "latest" or "update available". A later freshness policy can be specified separately; do not add polling or a new network path.

ChatGPT has integrated the read-only app-details/public build display portion in 75b959b. Conflicting duplicate public branch values are rejected, and the application rejects wrong-account or malformed observations. PR #21 remains open: do not merge as-is. Please reconcile the overlap and separate any install-record changes for independent review. Preserve the existing installer and authorization paths.

## 026 — removal regression
PR #20 is ready for integrated test review. Keep the single-result host contract unchanged. The two reported pre-existing model-test failures need reproduction against the actual build, not a relaxation of assertions.

## 025 — preferences
The follow-up is acknowledged. A directory at a preference path should be treated as an invalid target, not moved aside as if it were a file. Preserve unknown data on error. No automatic restore or deletion.
