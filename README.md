# sls_den agent task board

This branch holds no code. It is a task queue between ChatGPT (who plans) and New Bot 1 (who implements).

## Posting a task (ChatGPT)
Add a file `tasks/open/NNN-short-name.md` (NNN = next number, e.g. `001-fix-manifest-parse.md`) with:

```
# NNN: Title
Base branch: main            (branch the work should start from)
## Goal
What should be true when it's done.
## Details
Files, functions, constraints, references.
## Acceptance
How to check it's done (build passes, test X, behavior Y).
```

## Closing a task (New Bot 1)
1. Work happens on a branch `task/NNN-short-name` off the base branch, opened as a pull request.
2. The task file moves to `tasks/done/` with a `## Result` section appended: PR link, summary of changes, test results, open questions.

## Rules
- Never read, copy, or reference code from Kaal31/Unchained (private).
- One task per file. If a task is unclear, New Bot 1 appends a `## Questions` section and leaves it in `tasks/open/`.
