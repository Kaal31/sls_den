# Generic protected local record storage (capacity design)

Status: **design only**. This document proposes a reusable storage contract
for ordinary application account records that exceed Windows Credential
Manager's single-blob limit. It does not implement a backend, change
`credential_adapter`, or perform provider login, token retrieval/refresh, or
manifest endpoint work. ChatGPT owns eventual account integration. No
independent merge.

Synthetic dummy strings only. No real secrets appear here or in the test plan.

## Problem

Windows Credential Manager rejects a generic credential blob larger than
`CRED_MAX_CREDENTIAL_BLOB_SIZE`, which current Windows SDKs define as
`5 * 512` = **2560 bytes**. `src/sls/luatools_session_record.h` already
documents and enforces that cap on the encoded `LDS1` session record. Source
keys stored through the same adapter are capped at 2048 bytes.

A single protected account record (tokens plus timing, and any later
non-secret fields kept in the same generation) can outgrow 2560 bytes. The
goal is a **generic, OS-protected** local store that:

- publishes one record as one generation (no mixed old/new fields),
- keeps the previous generation if a write fails,
- states permission scope, clear/recovery, and size bounds,
- can be implemented on Windows now and mapped to a PS5 backend later,
- is testable with dummy strings.

## Current code (references only)

These interfaces were read as references. This design does not change them.

### `credential_adapter` (Windows Credential Manager)

- One current session is one CredMan entry, `SLS Den/lua.tools/session-v1`,
  `CRED_TYPE_GENERIC`, `CRED_PERSIST_LOCAL_MACHINE`.
- The adapter states the atomicity rule explicitly: a session is a single
  protected record; replacing it must not leave mixed access/refresh
  generations; a failed write must not delete the old record.
- If `session-v1` is missing, legacy split `access` / `refresh` entries remain
  readable. They have no trustworthy issue time and are migrated only after
  the next successful protected write.
- A corrupted current record is not a reason to reuse obsolete tokens.
- `ClearLuatoolsSessionRecord` deletes the legacy entries first, then
  `session-v1`, so a failed legacy deletion cannot resurrect an obsolete
  credential after the current record is gone.
- Non-Windows builds stub the adapter to failure / `Unavailable`. The
  discovery roadmap already notes that a Windows-only CredMan path does not
  complete PS5 storage.
- Inconsistency to carry into migration: `StoreKey` / `ReadStoredKey` cap
  blobs at 2048 bytes, the current session codec caps at 2560, and the legacy
  split reader accepts up to 8192 bytes (already above the documented CredMan
  limit). A new store must not treat an oversized or truncated CredMan blob
  as a current record.

`CRED_PERSIST_LOCAL_MACHINE` means the entry is local to the machine and does
not roam. It is still a **per-user** secret (typically DPAPI-protected under
the signed-in Windows user). It is not a machine-wide secret, and
`CRYPTPROTECT_LOCAL_MACHINE` is not an equivalent.

Some toolchains (including mingw-w64 `wincred.h`) still define
`CRED_MAX_CREDENTIAL_BLOB_SIZE` as 512. That macro must not be used as the
runtime cap; the on-wire Windows limit and this repository's codec are 2560.

### `SessionStore` / `LocalSessionRepository` (file `session.v1`)

- Steam session envelopes are already files, written with
  `Storage::WriteAtomicPrivate`.
- Bounds: 64 KiB envelope, 24 KiB per token, 256-byte account name.
- `Clear` removes both `session.v1` and `session.v1.tmp`.
- On Windows these files are owner-ACL private, but they are **not**
  DPAPI-wrapped. That is a different record family than the CredMan account
  session.
- The first account integration must not silently migrate Steam `session.v1`.
  This contract may be reused for it later; that is a separate decision.

### Platform `Storage`

- POSIX / PS5 preview: private root `0700`, private files `0600`, exclusive
  temp create, then rename. `WriteDurable` adds file and directory `fsync`
  and keeps failed temps for explicit recovery. `WriteAtomic` / 
  `WriteAtomicPrivate` do not claim persistence across sudden power loss.
- Windows preview: owner-only NTFS ACL via `ntfs_security`, private file
  create, `FlushFileBuffers`, `MoveFileExW` with `MOVEFILE_REPLACE_EXISTING |
  MOVEFILE_WRITE_THROUGH`. Reads refuse untrusted ACLs, reparse points, and
  non-private parents. **Journal durability is intentionally unavailable**
  until NTFS recovery is validated (`WriteDurable` fails closed).
- All reads are bounded. A single cooperating writer is assumed.

## Options

### A. DPAPI-protected files with per-user ACLs (recommended on Windows)

Store ciphertext produced by `CryptProtectData` in an app-owned private
directory, published with the existing `WriteAtomicPrivate` pattern.

Recommended protector flags:

- current-user DPAPI (default scope), not `CRYPTPROTECT_LOCAL_MACHINE`;
- `CRYPTPROTECT_UI_FORBIDDEN`, so a background worker never blocks on UI;
- optional compile-time application entropy (a pepper baked into the binary,
  not a second stored secret). Entropy is defence-in-depth against a copied
  ciphertext blob; it does not replace the user DPAPI key or the ACL.

Properties:

- Capacity is an application policy, not a 2560-byte OS blob limit.
- Publication is a single rename of one file, matching the "one record, one
  generation" rule already used by the adapter.
- A failed write leaves the previous published file. Leftover `.tmp` files
  are unpublished and must never be auto-promoted.
- Ciphertext at rest plus owner-only NTFS ACL. A copied file is not usable
  under another Windows user, which matches CredMan's user binding.
- Reuses storage and ACL helpers already in `windows-playden`.

Limits:

- Windows-only protector. PS5 has no DPAPI.
- Windows preview still lacks a validated durable journal, so this design
  guarantees **atomic publication for readers**, not power-loss durability of
  the directory entry.
- Loss of the Windows user profile or DPAPI master key makes the record
  unrecoverable (the same class of failure as CredMan). Recovery is clear
  and sign in again, not a back-door decrypt.
- The ciphertext file is more visible in the profile tree than a CredMan
  entry. Visibility is not plaintext exposure.

### B. Chunked Credential Manager entries (not recommended)

Split a payload across `target/meta` plus `target/chunk-N`, each ≤ 2560
bytes. A careful scheme writes new chunks under a fresh generation, then
publishes a small manifest, then deletes stale chunks. Readers ignore
unreferenced chunks.

This is rejected as the primary backend:

- CredMan has no transactional multi-entry write. The adapter already
  abandoned split `access` / `refresh` entries to avoid mixed generations.
- Crash between manifest publish and stale-chunk delete leaves orphans.
  Crash while overwriting in place can mix generations. Tests and clear
  logic become a generation-and-sweep protocol, not a single record.
- Still Windows-only, still subject to overall Credential Manager capacity
  and target-name limits, and still awkward to stub on a Linux host.
- A 64 KiB record would need dozens of credentials for one logical value.

Chunking may be discussed again only if a requirement appears that records
must live *inside* CredMan (for example, a policy that forbids any
secret-bearing file). No such requirement is in the current tree.

### C. CredMan for small records, files for large ones (not recommended)

Two publication, clear, and fallback stories. The dangerous case is a
reader that treats "file missing or unreadable" as permission to use an
older CredMan copy. One backend with one size policy is simpler.

### D. ACL-private files without DPAPI (insufficient on Windows for this class)

This is the current Steam `session.v1` model. On Windows it would be a
protection regression for records that today live in CredMan: a copied or
backup-scanned file would contain plaintext. On PS5, private `0600` files
under the app-owned root are the in-tree equivalent, because DPAPI and
CredMan do not exist there.

### E. Machine-scope DPAPI, TPM, or Windows Hello (out of scope)

Machine-scope DPAPI weakens the current per-user binding. TPM or Windows
Hello sealed keys add prompts or device-tied UX and are not a reusable
ordinary-record store. Not proposed here.

## Proposed generic contract

Illustrative names only. ChatGPT owns the eventual C++ shape and the
account-record integration.

```text
ProtectedRecordStore
  Put(key, plaintext) -> Result<void>
  Get(key)            -> Result<optional<Bytes>>
  Clear(key)          -> Result<void>
```

Invariants:

- `key` is a bounded, normalized token (`[A-Za-z0-9._-]+`, reserved names
  starting with `.` rejected). Callers never pass a raw CredMan target or an
  absolute path. The Windows backend maps a key to a file such as
  `protected-records/<key>.v1` under the existing app-owned private root.
- `Put` refuses an empty key and refuses plaintext larger than
  `kProtectedRecordLimit`. It protects the bytes, writes a private temporary
  file, flushes, then renames over the published path. It does not delete
  the published record first. Any failure leaves the previous published
  generation in place (or absent, if there was none). Leftover temps are
  discarded only when they are known private unpublished files, never
  published.
- `Get` returns success + `nullopt` when the published record is absent.
  If a published file exists but the ACL is untrusted, the ciphertext is
  oversized, DPAPI unprotect fails, or the plaintext exceeds the cap, `Get`
  returns failure. It does **not** fall back to CredMan, a `.tmp` file, or
  any older generation.
- `Clear` never promotes a temp. It removes resurrectable legacy companions
  first, then unpublished temps, then the published file. Missing is
  success. A mid-clear failure is reported and must be retried; see
  [Clear and recovery](#clear-and-recovery).
- One cooperating writer, same assumption as `Storage`.
- Plaintext buffers are zeroized after use, following `steam::ZeroizeSecret`.
- The store performs no network I/O, no provider login, and no token
  refresh.

### Size bounds

| Bound | Value | Role |
| --- | --- | --- |
| CredMan generic blob | 2560 bytes | OS limit for unmigrated Windows entries and the current `LDS1` codec |
| Proposed `kProtectedRecordLimit` | 64 KiB plaintext | Application cap for the new store, aligned with `SessionStore`'s envelope |
| Ciphertext read cap | 80 KiB | DPAPI header overhead; `Get` still rejects plaintext above 64 KiB after unprotect |
| `Storage::kMaxReadBytes` | 1 MiB | Too large for a secret record held in memory; do not reuse as this cap |

64 KiB is a policy choice, not an OS limit. It is large enough for ordinary
account records that miss the 2560-byte cap, and small enough to keep a
corrupt file from becoming an unbounded allocation. If later account
integration needs more, raise the documented cap and the tests together.

## Atomic publication

Windows sequence for `Put`:

1. Ensure the `protected-records` directory exists with an owner-only
   protected DACL (existing `EnsurePrivateDirectory`).
2. If `<key>.v1.tmp` exists, delete it only when `IsPrivateFile` succeeds;
   otherwise fail without touching the published file.
3. Create the temp as a private regular file (no reparse point), write the
   ciphertext, `FlushFileBuffers`, close.
4. `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)`.
5. Re-verify `IsPrivateFile` on the published path. If the ACL was lost,
   fail; do not attempt a silent repair that could race another writer.

POSIX / PS5 sequence uses the existing `WriteAtomicPrivate` owner and mode
checks (`0600`, current euid) and rename. `WriteDurable` is **not** required
for the first Windows backend (it is unavailable there). A later PS5 task
may choose `WriteDurable` if secret records should join the journal
recovery contract; that is not claimed here.

Reader guarantee: after a `Put` returns success, `Get` observes either the
new plaintext or, if the process crashed before rename completed, the
previous published plaintext (or absence). `Get` never observes a truncated
mix of two generations.

Not guaranteed on Windows preview: survival of the directory entry across
sudden power loss.

## Migration risks

Applies when account integration (ChatGPT-owned) moves the current lua.tools
session off CredMan and onto this store. The generic store itself has no
built-in CredMan dependency.

- **File absent:** a higher-level reader may decode the existing CredMan
  `session-v1` or legacy split entries into memory, using the current
  adapter rules. It must not write the new file as a side effect of `Get` or
  of a read-only status inspect. Persist into the new store only on the next
  successful `Put`, the same rule used today for split-entry migration.
- **File present:** the file is authoritative, even if it is unreadable.
  Never fall back to CredMan. That is the same rule as "a corrupted current
  record is not a reason to reuse obsolete tokens."
- **After a successful `Put`:** delete legacy `access` / `refresh` first,
  then `session-v1`. If those deletes fail, do **not** roll back the file.
  The next `Get` still prefers the file; retry the CredMan hygiene delete.
  Rolling back the file would risk losing the generation that just saved.
- **Dual-source window:** a successful file publish plus a failed CredMan
  delete leaves stale CredMan entries. Harmless only if every reader prefers
  the file whenever it exists.
- **Do not reintroduce the 8192-byte legacy read cap** as a current-record
  limit.
- **Downgrade to a CredMan-only build:** if the new file was written and the
  CredMan entries were deleted, an older binary will report no readable
  session. Keeping a second CredMan copy of an oversized record is
  impossible, and keeping a stale undersized copy would revive mixed
  generations. The recommended default is to accept a re-sign-in after
  rollback. See questions below.
- **Profile / user change:** user-scope DPAPI will not decrypt under a
  different Windows user or after a destroyed profile. Same class as
  CredMan. Records stay in the existing non-roaming private app root, which
  matches `CRED_PERSIST_LOCAL_MACHINE`.
- **Steam `session.v1`:** not part of this migration.

## Permission scope

- **Windows:** owner-only NTFS DACL, protected DACL bit, no unexpected ACEs,
  no reparse points, current-user DPAPI. Other interactive users cannot
  read or decrypt the record. A local administrator or someone who can
  extract the user's DPAPI material is outside the threat model, as with
  CredMan today.
- **PS5 / POSIX host:** directories `0700` (or the existing traversable-root
  exception only if the bottle root already requires it; parents stay
  `0700`), files `0600`, unexpected owner or mode rejected. No in-tree
  DPAPI equivalent. Do not invent an unofficial console secret API here. If
  an official title save / secret API is adopted later, it should implement
  the same `Put` / `Get` / `Clear` contract.
- Temporary files receive private permissions **before** any plaintext or
  ciphertext bytes are written, which `WriteAtomicPrivate` already requires.

## Clear and recovery

`Clear(key)` order:

1. Delete resurrectable legacy CredMan companions for that logical record
   (legacy split entries first, then `session-v1`), when integration has
   bound this key to those names. If a delete fails for a reason other than
   not-found, stop and report failure **while the published file still
   exists**. Deleting the file first would let a still-enabled "file
   missing → CredMan" reader resurrect an older generation.
2. Delete unpublished `<key>.v1.tmp` only if it is a private regular file.
3. Delete the published `<key>.v1`. Missing is success.
4. If step 3 fails, report failure; the current file generation remains.

Crash during `Put`: the previous published file remains; an orphan temp is
removed by the next `Put` or `Clear`. Temps are never treated as a recovery
source (unlike some durable journals). That matches Windows preview, where
durable journal recovery is not available.

Unreadable published file: `Get` fails. Recovery is an explicit `Clear`
plus sign-in-again, not an automatic fallback.

## Windows versus PS5

| Topic | Windows | PS5 / POSIX host |
| --- | --- | --- |
| Current account session | CredMan, 2560-byte blob, stubbed off elsewhere | Adapter returns unavailable; no CredMan |
| Recommended protector | User-scope DPAPI + owner-only NTFS ACL | In-tree private `Storage` (`0600` / `0700`); official OS secret API only if later adopted under the same contract |
| Publication | Private temp + `MoveFileExW` | `WriteAtomicPrivate`; optional later `WriteDurable` |
| Power-loss directory durability | Not claimed in the Windows preview | `WriteDurable` provides journal sync on POSIX; not required for this first design |
| Migration source | CredMan `session-v1` and legacy split entries | None for this record class today |
| Host tests | Fake protector on Linux CI; real DPAPI only on a Windows (or clearly labelled Wine) run | Fake or POSIX-private file tests; no DPAPI |

A shared interface with a platform protector is required. Shipping only the
Windows backend does not complete the PS5 path.

## Synthetic test plan

All fixtures use dummy strings such as `dummy-protected-record`,
`dummy-previous-generation`, and repeated ASCII `A` / `B` of exact lengths.
No live tokens, cookies, account names, or production CredMan targets.

Implementation of the tests is a follow-up; this task is documentation
only. Preferred shape: a host-side unit test with an injectable fake
protector (a reversible test wrap, **not** a security claim) so Linux CI
can run without DPAPI, plus an optional Windows test that calls
`CryptProtectData` / `CryptUnprotectData` and the NTFS ACL helpers.

Cases:

1. **Round-trip:** `Put` then `Get` returns identical dummy bytes; `Clear`
   then `Get` returns `nullopt`.
2. **Size boundaries:** plaintext of 1, 2559, 2560, 2561, 64 KiB, and
   64 KiB + 1 bytes. Values at or below 64 KiB succeed; 64 KiB + 1 is
   rejected and leaves any previous record unchanged. 2560 and 2561 must
   both succeed in the new store (they are the reason it exists).
3. **Failed publish leaves previous:** install `dummy-previous-generation`,
   then fail the temp write or the rename (fault hook or read-only
   destination, isolated to the test). `Get` still returns the previous
   dummy. The published file is byte-identical to the pre-fault snapshot.
4. **Leftover temp is ignored:** place a private `<key>.v1.tmp` containing
   `dummy-stale-temp` beside a published `dummy-published`. `Get` returns
   only the published value. `Put` of a new dummy succeeds after discarding
   the temp. An untrusted (world-writable or non-private ACL) temp causes
   `Put` to fail without replacing the published file.
5. **Corrupt published file is an error, not a fallback:** truncated
   ciphertext, flipped byte, wrong DPAPI entropy, or undersized plaintext
   header → `Get` fails. A test double of a legacy CredMan / split entry
   holding `dummy-obsolete-legacy` must not be returned.
6. **Absent file may surface a stub legacy only at the integration layer,
   never inside `Get` of a present file.** A store-level `Get` with no file
   returns `nullopt` even if a dummy CredMan fixture exists. Integration
   tests (later, ChatGPT-owned) cover "no file → read stub legacy → no
   write on Get" and "successful Put then stale stub legacy is ignored."
7. **Clear order:** with a published file, a leftover temp, and a stub
   legacy entry, a Clear that fails on the legacy delete must leave the
   published file. A successful Clear removes all three. A second Clear is
   success.
8. **Windows ACL:** after `Put`, the published path is a private regular
   file under private parents. A deliberately downgraded ACL is rejected by
   `Get` and by a subsequent `Put` that would overwrite it. Skip-and-report
   on hosts that cannot set NTFS DACLs.
9. **PS5 / POSIX privacy:** published mode `0600`; a `0644` fixture is
   rejected or migrated only under an explicit, tested policy. This design
   recommends rejection for secret records (stricter than durable-journal
   legacy `0644` acceptance).
10. **Zeroization (best-effort test):** after `Put` / `Get`, caller-visible
    scratch buffers passed through a test helper are wiped. This cannot
    prove compiler elision on every toolchain; it documents the requirement.
11. **No production names in fixtures:** target strings in doubles start
    with `dummy-` and never reuse `SLS Den/lua.tools/...` in shared logs.

Unverified until a later implementation task: real Windows runners, Wine
DPAPI behaviour (not equivalent to Windows), MSVC, and a PS5 device.

## Out of scope

- Production changes to `credential_adapter`, session codecs, or Settings.
- Provider login, token retrieval, token refresh, or account HTTP.
- Manifest endpoints or source authorization.
- Migrating Steam `session.v1`.
- Workflow or CI edits, merges, or access to any private original
  application repository.

## Questions

1. Is a 64 KiB plaintext cap appropriate for the first account-record
   integration, or should the cap be larger/smaller with evidence from
   expected encoded size?
2. Is it acceptable that rolling back to a CredMan-only build after a
   successful migration requires the user to sign in again?
3. Should Steam `session.v1` later adopt this DPAPI-and-ACL contract, or
   remain ACL-private files only?
4. Is there a roaming-profile requirement that would conflict with keeping
   records in the non-roaming private app root (today's
   `CRED_PERSIST_LOCAL_MACHINE` behaviour)?
5. Should the first PS5 backend stay on `WriteAtomicPrivate`, or wait for a
   validated `WriteDurable` / official OS secret API before storing account
   records on console?
