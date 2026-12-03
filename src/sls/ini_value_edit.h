#pragma once
// In-memory editor for ordinary user-owned INI game configuration text.
// This is not a second fix engine: it never writes disk, opens files, or uses
// the network. The existing reversible configuration engine (config_fix)
// remains the only path that may later persist an Applied result.
#include <cstddef>
#include <string>
#include <string_view>

namespace playden::sls {

// Same bound as ApplyConfigFix: a later persistence step must still reject a
// payload that exceeds the configuration engine's limit.
inline constexpr std::size_t kMaxIniEditBytes = 1024 * 1024;

enum class IniEditStatus {
    Applied,     // unique existing key updated; only that value region changed
    Unchanged,   // unique existing key already has the requested value
    Missing,     // section or key not found; no insertion is performed
    Ambiguous,   // duplicate or otherwise unsafe target; no byte is changed
    Malformed,   // unusable records or illegal arguments; no byte is changed
    TooLarge     // input, or the would-be result, exceeds kMaxIniEditBytes
};

struct IniEditResult {
    IniEditStatus status = IniEditStatus::Malformed;
    std::string text;  // original bytes unless status is Applied
};

// Replace the value of one existing unique key in one existing unique section.
//
// Contract:
// - `text` is a byte string (ASCII or UTF-8). A leading UTF-8 BOM is preserved
//   and is not part of the first record. Embedded NUL or UTF-16 is Malformed.
// - `section` is matched case-insensitively for ASCII letters after trimming
//   interior header whitespace. An empty section name targets keys that appear
//   before the first section header (the unnamed preamble). Original header
//   spelling is never rewritten.
// - `key` is matched the same way. Original key spelling, indentation, spacing
//   around '=', trailing comments of the form " ;" or " #", blank lines,
//   unrelated keys and sections, and each line's LF / CRLF / CR ending are
//   preserved.
// - `value` is inserted as given into the existing value region. Newlines, CR,
//   or NUL in `value` are Malformed. Leading or trailing ASCII spaces or tabs,
//   a value that begins with ';' or '#', or a value that contains an inline
//   comment pattern (whitespace then ';' or '#') are Malformed, so a later
//   read cannot split or trim the value differently than requested. A later
//   edit with the same arguments is Unchanged (idempotent). Quoted characters
//   are part of the value; this helper does not add or remove quotes.
// - An empty `value` (including a default-constructed string_view) clears the
//   unique existing key. Empty `text` is Missing, not created. Both are copied
//   without passing a null data pointer to string assign/append.
// - Comparison for Unchanged uses the parsed current value, which already has
//   leading spacing after '=' skipped and trailing spaces or tabs trimmed.
//   Because `value` itself may not carry those spaces, the compared strings
//   match only when the caller passes the exact parsed text.
// - Duplicate section names, duplicate keys in the target section, or a bare
//   (no '=') line in that section whose trimmed text equals the key, are
//   Ambiguous. An unclosed or junk-suffixed section header, or an assignment
//   with an empty key, makes the whole document Malformed.
// - Missing sections or keys, including an empty document, return Missing.
//   The helper never invents a section, key, or file layout.
// - On every status other than Applied, `text` is a byte-for-byte copy of the
//   input. On Applied, every byte outside the single value region is copied
//   unchanged.
//
// Intended later integration (not done here; CMake, workflows, config_fix,
// and game_fix_service are out of scope for this change):
// - Add src/sls/ini_value_edit.cpp to sls_manifest in cmake/SlsManifest.cmake.
// - In the existing `BUILD_TESTING AND NOT PLAYDEN_PLATFORM_PS5` block:
//     add_executable(sls_ini_value_edit_test
//         "${CMAKE_SOURCE_DIR}/tests/sls_ini_value_edit_test.cpp")
//     target_link_libraries(sls_ini_value_edit_test PRIVATE sls_manifest)
//     add_test(NAME sls_ini_value_edit COMMAND sls_ini_value_edit_test)
// - A later caller may read a user-owned file, call EditIniValue, and only if
//   the status is Applied pass result.text to ApplyConfigFix. Do not give this
//   helper its own backup or sidecar logic.
// - Leave FixOperation::IniEdit rejected by ValidCuratedDefinition until a
//   curated INI-edit definition is designed.
IniEditResult EditIniValue(std::string_view text,
                           std::string_view section,
                           std::string_view key,
                           std::string_view value);

}  // namespace playden::sls
