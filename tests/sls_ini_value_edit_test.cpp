// Standalone tests for the in-memory INI value editor.
// Fixtures are harmless synthetic audio, window and accessibility settings only.
// This file does not write game files, touch CMake, or call config_fix.
#include "sls/ini_value_edit.h"
#include <iostream>
#include <string>
#include <string_view>
#include <cstdlib>

using playden::sls::EditIniValue;
using playden::sls::IniEditResult;
using playden::sls::IniEditStatus;
using playden::sls::kMaxIniEditBytes;

static int g_failures = 0;

static void check(bool ok, const char* message) {
    if (ok) return;
    std::cerr << "FAIL: " << message << "\n";
    ++g_failures;
}

static void check_status(const IniEditResult& result, IniEditStatus expected,
                         std::string_view original, const char* message) {
    if (result.status != expected) {
        std::cerr << "FAIL: " << message << " (status "
                  << static_cast<int>(result.status) << ")\n";
        ++g_failures;
        return;
    }
    if (expected != IniEditStatus::Applied && result.text != original) {
        std::cerr << "FAIL: " << message << " (input bytes were modified)\n";
        ++g_failures;
    }
}

int main() {
    // No-op: the unique key already holds the requested value, including when
    // trailing value spaces or an inline comment would be ignored in comparison.
    const std::string already =
        "[Audio]\n"
        "Volume=80\n";
    auto result = EditIniValue(already, "Audio", "Volume", "80");
    check_status(result, IniEditStatus::Unchanged, already, "no-op leaves identical bytes");

    const std::string already_pad =
        "[Audio]\r\n"
        "Volume = 80  ; master\r\n";
    result = EditIniValue(already_pad, "audio", "volume", "80");
    check_status(result, IniEditStatus::Unchanged, already_pad,
                 "no-op ignores case, spacing, trailing value spaces and comments");

    // Existing-key edit changes only the value region.
    const std::string source =
        "; user audio preferences\n"
        "\n"
        "[Audio]\n"
        "Volume = 80 ; master\n"
        "MusicVolume=50\n"
        "\n"
        "[Display]\n"
        "Width=1920\n"
        "Height=1080\n"
        "\n"
        "[Accessibility]\n"
        "HighContrast=0\n"
        "SubtitleSize=medium\n";
    result = EditIniValue(source, "Audio", "Volume", "50");
    check_status(result, IniEditStatus::Applied, source, "existing key is updated");
    const std::string expected =
        "; user audio preferences\n"
        "\n"
        "[Audio]\n"
        "Volume = 50 ; master\n"
        "MusicVolume=50\n"
        "\n"
        "[Display]\n"
        "Width=1920\n"
        "Height=1080\n"
        "\n"
        "[Accessibility]\n"
        "HighContrast=0\n"
        "SubtitleSize=medium\n";
    check(result.text == expected, "comments, blanks, spacing, unrelated keys and sections kept");

    // CRLF style, indentation, and original spelling are preserved.
    const std::string crlf =
        "[Display]\r\n"
        "  Width=1920\r\n"
        "  Height=1080\r\n";
    result = EditIniValue(crlf, "display", "HEIGHT", "1440");
    check_status(result, IniEditStatus::Applied, crlf, "CRLF existing-key edit");
    check(result.text == "[Display]\r\n  Width=1920\r\n  Height=1440\r\n",
          "CRLF, indent and key spelling preserved");

    // Mixed endings stay mixed; a last line without a newline stays that way.
    const std::string mixed = "[Audio]\nVolume=1\r\nMusicVolume=2";
    result = EditIniValue(mixed, "Audio", "MusicVolume", "3");
    check_status(result, IniEditStatus::Applied, mixed, "mixed endings existing-key edit");
    check(result.text == "[Audio]\nVolume=1\r\nMusicVolume=3",
          "LF, CRLF and missing final newline preserved");

    // Same key name in another section is left alone.
    const std::string shared =
        "[Audio]\nVolume=80\n[Chat]\nVolume=10\n";
    result = EditIniValue(shared, "Chat", "Volume", "0");
    check_status(result, IniEditStatus::Applied, shared, "same key in another section");
    check(result.text == "[Audio]\nVolume=80\n[Chat]\nVolume=0\n",
          "only the requested section is edited");

    // Missing keys and sections are not invented.
    result = EditIniValue(source, "Audio", "Mute", "1");
    check_status(result, IniEditStatus::Missing, source, "missing key is not inserted");
    result = EditIniValue(source, "Input", "Volume", "80");
    check_status(result, IniEditStatus::Missing, source, "missing section is not inserted");
    const std::string empty;
    result = EditIniValue(empty, "Audio", "Volume", "80");
    check_status(result, IniEditStatus::Missing, empty, "empty document is missing, not created");

    // Empty values are valid existing records.
    const std::string blank_value = "[Audio]\nVolume=\nMusicVolume=50\n";
    result = EditIniValue(blank_value, "Audio", "Volume", "80");
    check_status(result, IniEditStatus::Applied, blank_value, "empty value can be filled");
    check(result.text == "[Audio]\nVolume=80\nMusicVolume=50\n", "empty value replaced");
    result = EditIniValue(already, "Audio", "Volume", "");
    check_status(result, IniEditStatus::Applied, already, "value may be cleared");
    check(result.text == "[Audio]\nVolume=\n", "cleared value keeps the assignment");
    const std::string empty_comment = "[Audio]\nVolume= ; master\n";
    result = EditIniValue(empty_comment, "Audio", "Volume", "");
    check_status(result, IniEditStatus::Unchanged, empty_comment,
                 "empty value with trailing comment is a no-op when cleared");
    result = EditIniValue(empty_comment, "Audio", "Volume", "50");
    check_status(result, IniEditStatus::Applied, empty_comment,
                 "empty value before a comment can be filled");
    check(result.text == "[Audio]\nVolume= 50 ; master\n",
          "a separator space is kept before the existing comment");

    // Unnamed preamble keys, when uniquely requested with an empty section name.
    const std::string preamble =
        "Volume=80\n"
        "[Audio]\n"
        "Volume=20\n";
    result = EditIniValue(preamble, "", "Volume", "70");
    check_status(result, IniEditStatus::Applied, preamble, "unnamed preamble key");
    check(result.text == "Volume=70\n[Audio]\nVolume=20\n",
          "section-qualified key is not used for a preamble edit");

    // Ambiguous: duplicate sections, duplicate keys, or a bare matching line.
    const std::string dup_section =
        "[Audio]\nVolume=80\n[Display]\nWidth=1\n[Audio]\nVolume=90\n";
    result = EditIniValue(dup_section, "Audio", "Volume", "50");
    check_status(result, IniEditStatus::Ambiguous, dup_section, "duplicate sections are refused");
    const std::string dup_case =
        "[Audio]\nVolume=80\n[AUDIO]\nMusicVolume=1\n";
    result = EditIniValue(dup_case, "Audio", "Volume", "50");
    check_status(result, IniEditStatus::Ambiguous, dup_case, "case-folded duplicate sections");
    const std::string dup_key = "[Audio]\nVolume=80\nVolume=90\n";
    result = EditIniValue(dup_key, "Audio", "Volume", "50");
    check_status(result, IniEditStatus::Ambiguous, dup_key, "duplicate keys are refused");
    const std::string bare = "[Audio]\nVolume\nMusicVolume=50\n";
    result = EditIniValue(bare, "Audio", "Volume", "80");
    check_status(result, IniEditStatus::Ambiguous, bare, "bare key line is ambiguous");
    result = EditIniValue(bare, "Audio", "MusicVolume", "40");
    check_status(result, IniEditStatus::Applied, bare,
                 "unrelated bare line does not block a unique assignment");
    check(result.text == "[Audio]\nVolume\nMusicVolume=40\n",
          "unrelated bare line is preserved");

    // Malformed records and illegal arguments.
    const std::string unclosed = "[Audio\nVolume=80\n";
    result = EditIniValue(unclosed, "Audio", "Volume", "50");
    check_status(result, IniEditStatus::Malformed, unclosed, "unclosed section header");
    const std::string junk = "[Audio] extra\nVolume=80\n";
    result = EditIniValue(junk, "Audio", "Volume", "50");
    check_status(result, IniEditStatus::Malformed, junk, "junk after section header");
    const std::string empty_key_line = "[Audio]\n=80\nVolume=1\n";
    result = EditIniValue(empty_key_line, "Audio", "Volume", "50");
    check_status(result, IniEditStatus::Malformed, empty_key_line, "empty assignment key");
    std::string with_nul = "[Audio]\nVolume=80\n";
    with_nul.insert(with_nul.begin() + 3, '\0');
    result = EditIniValue(with_nul, "Audio", "Volume", "50");
    check_status(result, IniEditStatus::Malformed, with_nul, "embedded NUL is rejected");
    result = EditIniValue(already, "Audio", "Volume", "80\n50");
    check_status(result, IniEditStatus::Malformed, already, "newline in value is rejected");
    result = EditIniValue(already, "Audio", "Volume", "80 ; injected");
    check_status(result, IniEditStatus::Malformed, already, "inline comment pattern in value");
    result = EditIniValue(already, "Audio", "", "80");
    check_status(result, IniEditStatus::Malformed, already, "empty key argument");
    result = EditIniValue(already, "Aud[io]", "Volume", "80");
    check_status(result, IniEditStatus::Malformed, already, "brackets in section argument");

    // Non-ASCII comments, keys and values are preserved as UTF-8 bytes.
    const std::string utf8 =
        "\xEF\xBB\xBF"
        "; accessibility \xC3\xA9\xE6\x98\x9F\n"
        "[Accessibility]\n"
        "Label=\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\n"
        "HighContrast=0\n";
    result = EditIniValue(utf8, "Accessibility", "HighContrast", "1");
    check_status(result, IniEditStatus::Applied, utf8, "UTF-8 document edit");
    const std::string utf8_expected =
        "\xEF\xBB\xBF"
        "; accessibility \xC3\xA9\xE6\x98\x9F\n"
        "[Accessibility]\n"
        "Label=\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\n"
        "HighContrast=1\n";
    check(result.text == utf8_expected, "BOM, comments and non-ASCII values preserved");
    result = EditIniValue(utf8, "Accessibility", "Label",
                          "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E");
    check_status(result, IniEditStatus::Unchanged, utf8, "non-ASCII no-op is exact");

    // Quoted characters are literal; the helper does not invent quotes.
    const std::string quoted = "[Audio]\nVolume=\"80\"\n";
    result = EditIniValue(quoted, "Audio", "Volume", "80");
    check_status(result, IniEditStatus::Applied, quoted, "quotes are part of the value");
    check(result.text == "[Audio]\nVolume=80\n", "requested unquoted value is written as given");

    // Semicolon without a preceding space stays inside the value.
    const std::string packed = "[Audio]\nDevice=speakers;hdmi\n";
    result = EditIniValue(packed, "Audio", "Device", "speakers;hdmi");
    check_status(result, IniEditStatus::Unchanged, packed,
                 "semicolon without space is not a comment");

    // Size bound, including a would-be result that would exceed it.
    std::string huge(kMaxIniEditBytes + 1, 'x');
    result = EditIniValue(huge, "Audio", "Volume", "80");
    check_status(result, IniEditStatus::TooLarge, huge, "oversized input");
    const std::string almost = "[Audio]\nVolume=1\n";
    std::string huge_value(kMaxIniEditBytes, '2');
    result = EditIniValue(almost, "Audio", "Volume", huge_value);
    check_status(result, IniEditStatus::TooLarge, almost, "oversized result is refused");

    // Hash comments and section-name interior whitespace.
    const std::string hash =
        "# display\n"
        "[ Display ]\n"
        "Width=800\n";
    result = EditIniValue(hash, "Display", "Width", "1024");
    check_status(result, IniEditStatus::Applied, hash, "hash comment and padded header");
    check(result.text == "# display\n[ Display ]\nWidth=1024\n",
          "padded section header spelling preserved");

    // External review: a value beginning with ';' or '#' is accepted, then
    // re-parsed as a comment when the line has spacing after '='.
    const std::string spaced = "[Audio]\nVolume = 80\n";
    result = EditIniValue(spaced, "Audio", "Volume", ";quiet");
    check_status(result, IniEditStatus::Malformed, spaced,
                 "value beginning with semicolon is rejected");
    result = EditIniValue(spaced, "Audio", "Volume", "#quiet");
    check_status(result, IniEditStatus::Malformed, spaced,
                 "value beginning with hash is rejected");
    const std::string tight = "[Audio]\nVolume=80\n";
    result = EditIniValue(tight, "Audio", "Volume", ";quiet");
    check_status(result, IniEditStatus::Malformed, tight,
                 "leading semicolon is rejected even without spacing after '='");
    result = EditIniValue(tight, "Audio", "Volume", "#quiet");
    check_status(result, IniEditStatus::Malformed, tight,
                 "leading hash is rejected even without spacing after '='");

    // Successful edits are idempotent: a second pass is Unchanged, which
    // means a re-parse of the output yields exactly the requested value.
    result = EditIniValue(source, "Audio", "Volume", "50");
    check_status(result, IniEditStatus::Applied, source, "idempotency fixture");
    auto once = result;
    auto twice = EditIniValue(once.text, "Audio", "Volume", "50");
    check_status(twice, IniEditStatus::Unchanged, once.text,
                 "re-edit of an applied value is a no-op");

    // External review: default-constructed string_view has data() == nullptr.
    const std::string_view null_text{};
    const std::string_view null_value{};
    check(null_text.data() == nullptr && null_value.data() == nullptr,
          "default string_view uses a null data pointer");
    result = EditIniValue(null_text, "Audio", "Volume", "80");
    check_status(result, IniEditStatus::Missing, "",
                 "empty null string_view document is missing, not created");
    result = EditIniValue(already, "Audio", "Volume", null_value);
    check_status(result, IniEditStatus::Applied, already,
                 "empty null string_view value may clear a key");
    check(result.text == "[Audio]\nVolume=\n",
          "null string_view value writes an empty assignment");
    twice = EditIniValue(result.text, "Audio", "Volume", null_value);
    check_status(twice, IniEditStatus::Unchanged, result.text,
                 "clearing an already-empty value is a no-op");

    // External review: leading/trailing whitespace in value is never
    // Unchanged, and leading spaces accumulate on repeat.
    result = EditIniValue(already, "Audio", "Volume", " 80");
    check_status(result, IniEditStatus::Malformed, already,
                 "leading whitespace in value is rejected");
    result = EditIniValue(already, "Audio", "Volume", "80 ");
    check_status(result, IniEditStatus::Malformed, already,
                 "trailing whitespace in value is rejected");
    result = EditIniValue(already, "Audio", "Volume", "\t50");
    check_status(result, IniEditStatus::Malformed, already,
                 "leading tab in value is rejected");
    result = EditIniValue(already, "Audio", "Volume", "50\t");
    check_status(result, IniEditStatus::Malformed, already,
                 "trailing tab in value is rejected");
    result = EditIniValue(already, "Audio", "Volume", " ");
    check_status(result, IniEditStatus::Malformed, already,
                 "whitespace-only value is rejected");

    if (g_failures) {
        std::cerr << "sls_ini_value_edit_test: " << g_failures << " assertion(s) failed\n";
        return 1;
    }
    std::cout << "PASS: in-memory INI value editing model\n";
    return 0;
}
