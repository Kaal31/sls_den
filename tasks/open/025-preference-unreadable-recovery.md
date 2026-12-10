# 025: Preserve unreadable local download preferences
Base branch: task/024-local-download-preference-persistence

Follow up on task 024 in its dependent PR #17. Narrowly preserve an existing unreadable default-volume or dismissed-download preference before any replacement, or fail closed without overwriting it. Use existing native local persistence helpers. Synthetic preference fixtures only; no content operations, acquisition, authorization, manifest, installer journal or shared UI changes. Report exact tests and limitations. Do not independently merge or edit workflows.
