# 013: Public catalogue worker pagination
Base branch: task/002-catalog-pagination
## Goal
Prepare the public search worker side of pagination using the parser in PR #2.
## Details
Dependency: PR #2 at 7795bb3 or newer. Implement only the public search worker request/result path and independent tests. Match request offset/count to parser, reject stale results after changed query, prevent duplicate pages, cap requests and preserve prior results on a temporary failure. Do not edit the parser files from PR #2, shared simulation UI, account checks or manifest discovery. Use synthetic response fixtures, no third-party manifest endpoints or credential handling. Coordinate with ChatGPT before changing common worker interfaces beyond the public search path.
## Acceptance
Open dependent PR targeting task/002-catalog-pagination; document how to retarget after PR #2 merges. Demonstrate bounded paging and stale-result rejection. No independent merge.
