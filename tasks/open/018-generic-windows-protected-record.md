# 018-generic-windows-protected-record

Implement isolated generic Windows current-user DPAPI record helper following task 017, 64 KiB plaintext bound, private non-roaming root, bounded reads and atomic replace. Dummy bytes only. No real credential migration, account/provider authentication, credential_adapter edits, content access, installer or workflow changes. Tests and dependency notes. PR to windows-preview-test.

Read DECISIONS-2026-12-03.md. Record tests, limitations and questions in Result. No independent merges or private Unchained access.
