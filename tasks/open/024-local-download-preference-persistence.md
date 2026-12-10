# 024: Local download preferences persistence
Base branch: windows-preview-test

Resolve the narrow local preference replacement defects noted in task 016: repeated saves of default volume and dismissed download-list preferences on Windows. Reuse established atomic local storage semantics; keep previous preference data if replacement fails. Synthetic temporary directory and dummy preference tests only. Do not touch acquisition, content, manifest or entitlement code, installer journal interpretation, or the shared application UI. Coordinate with PR #14 before changing any overlapping files; use a dependent PR if needed. Report tests, limitations and questions. No independent merge or workflow edits.
