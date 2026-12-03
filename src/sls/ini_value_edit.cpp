#include "sls/ini_value_edit.h"

namespace playden::sls {
namespace {

bool IsWs(char c) { return c == ' ' || c == '\t'; }

bool HasNul(std::string_view s) {
    return s.find('\0') != std::string_view::npos;
}

bool AsciiIeEq(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        unsigned char ca = static_cast<unsigned char>(a[i]);
        unsigned char cb = static_cast<unsigned char>(b[i]);
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return true;
}

std::string_view Trim(std::string_view s) {
    std::size_t begin = 0;
    while (begin < s.size() && IsWs(s[begin])) ++begin;
    std::size_t end = s.size();
    while (end > begin && IsWs(s[end - 1])) --end;
    return s.substr(begin, end - begin);
}

std::string_view TrimTrailing(std::string_view s) {
    std::size_t end = s.size();
    while (end > 0 && IsWs(s[end - 1])) --end;
    return s.substr(0, end);
}

bool ValidName(std::string_view s, bool allow_empty) {
    if (s.empty()) return allow_empty;
    if (s != Trim(s)) return false;
    for (char c : s) {
        if (c == '\n' || c == '\r' || c == '\0' || c == '[' || c == ']' ||
            c == '=' || c == ';' || c == '#')
            return false;
    }
    return true;
}

bool ValidValue(std::string_view s) {
    if (HasNul(s) || s.find('\n') != std::string_view::npos ||
        s.find('\r') != std::string_view::npos)
        return false;
    if (s != Trim(s)) return false;
    if (!s.empty() && (s.front() == ';' || s.front() == '#')) return false;
    for (std::size_t i = 1; i < s.size(); ++i) {
        if ((s[i] == ';' || s[i] == '#') && IsWs(s[i - 1])) return false;
    }
    return true;
}

bool StartsWithBom(std::string_view text) {
    return text.size() >= 3 &&
           static_cast<unsigned char>(text[0]) == 0xef &&
           static_cast<unsigned char>(text[1]) == 0xbb &&
           static_cast<unsigned char>(text[2]) == 0xbf;
}

enum class LineKind { Blank, Comment, Section, Assignment, Bare, MalformedHeader,
                      MalformedAssignment };

struct Line {
    LineKind kind = LineKind::Blank;
    std::string_view name;  // trimmed section or key
    std::size_t value_begin = 0;
    std::size_t value_end = 0;
    std::string_view parsed_value;
    bool pad_comment = false;
};

IniEditResult Finish(IniEditStatus status, std::string_view text) {
    IniEditResult result;
    result.status = status;
    result.text = std::string(text);
    return result;
}

Line Classify(std::string_view text, std::size_t body_begin, std::size_t body_end) {
    Line line;
    const std::string_view body = text.substr(body_begin, body_end - body_begin);
    std::size_t p = 0;
    while (p < body.size() && IsWs(body[p])) ++p;
    if (p == body.size()) {
        line.kind = LineKind::Blank;
        return line;
    }
    if (body[p] == ';' || body[p] == '#') {
        line.kind = LineKind::Comment;
        return line;
    }
    if (body[p] == '[') {
        const std::size_t close = body.find(']', p + 1);
        if (close == std::string_view::npos ||
            body.find('[', p + 1) < close) {
            line.kind = LineKind::MalformedHeader;
            return line;
        }
        const std::string_view name = Trim(body.substr(p + 1, close - (p + 1)));
        std::size_t q = close + 1;
        while (q < body.size() && IsWs(body[q])) ++q;
        if (name.empty() || q != body.size() ||
            name.find(']') != std::string_view::npos) {
            line.kind = LineKind::MalformedHeader;
            return line;
        }
        line.kind = LineKind::Section;
        line.name = name;
        return line;
    }
    const std::size_t eq = body.find('=');
    if (eq == std::string_view::npos) {
        line.kind = LineKind::Bare;
        line.name = Trim(body);
        return line;
    }
    const std::string_view key = Trim(body.substr(0, eq));
    if (key.empty()) {
        line.kind = LineKind::MalformedAssignment;
        return line;
    }
    std::size_t value_local = eq + 1;
    while (value_local < body.size() && IsWs(body[value_local])) ++value_local;
    std::size_t comment = body.size();
    for (std::size_t i = value_local; i < body.size(); ++i) {
        if ((body[i] == ';' || body[i] == '#') && i > 0 && IsWs(body[i - 1])) {
            comment = i;
            break;
        }
    }
    std::size_t value_end_local = comment;
    if (comment != body.size()) {
        while (value_end_local > value_local && IsWs(body[value_end_local - 1]))
            --value_end_local;
    }
    line.kind = LineKind::Assignment;
    line.name = key;
    line.value_begin = body_begin + value_local;
    line.value_end = body_begin + value_end_local;
    line.parsed_value = TrimTrailing(text.substr(line.value_begin,
                                                 line.value_end - line.value_begin));
    line.pad_comment = comment != body.size() && value_end_local == comment;
    return line;
}

}  // namespace

IniEditResult EditIniValue(std::string_view text,
                           std::string_view section,
                           std::string_view key,
                           std::string_view value) {
    section = Trim(section);
    key = Trim(key);
    if (HasNul(text) || !ValidName(section, true) || !ValidName(key, false) ||
        !ValidValue(value))
        return Finish(IniEditStatus::Malformed, text);
    if (text.size() > kMaxIniEditBytes) return Finish(IniEditStatus::TooLarge, text);

    const std::size_t start = StartsWithBom(text) ? 3 : 0;
    bool saw_malformed_header = false;
    bool saw_malformed_assignment = false;
    int section_hits = 0;
    int key_hits = 0;
    bool bare_key_in_target = false;
    bool in_target = section.empty();
    bool preamble_closed = false;
    Line target;

    std::size_t i = start;
    while (i < text.size()) {
        const std::size_t body_begin = i;
        while (i < text.size() && text[i] != '\n' && text[i] != '\r') ++i;
        const std::size_t body_end = i;
        if (i < text.size() && text[i] == '\r') {
            ++i;
            if (i < text.size() && text[i] == '\n') ++i;
        } else if (i < text.size() && text[i] == '\n') {
            ++i;
        }
        const Line line = Classify(text, body_begin, body_end);
        if (line.kind == LineKind::MalformedHeader) saw_malformed_header = true;
        if (line.kind == LineKind::MalformedAssignment) saw_malformed_assignment = true;
        if (line.kind == LineKind::Section) {
            preamble_closed = true;
            in_target = AsciiIeEq(line.name, section);
            if (in_target) ++section_hits;
            continue;
        }
        if (!in_target) continue;
        if (section.empty() && preamble_closed) continue;
        if (line.kind == LineKind::Bare && AsciiIeEq(line.name, key))
            bare_key_in_target = true;
        if (line.kind == LineKind::Assignment && AsciiIeEq(line.name, key)) {
            ++key_hits;
            target = line;
        }
    }

    if (saw_malformed_header || saw_malformed_assignment)
        return Finish(IniEditStatus::Malformed, text);
    if (!section.empty() && section_hits == 0) return Finish(IniEditStatus::Missing, text);
    if (section_hits > 1 || key_hits > 1 || bare_key_in_target)
        return Finish(IniEditStatus::Ambiguous, text);
    if (key_hits == 0) return Finish(IniEditStatus::Missing, text);
    if (target.parsed_value == value) return Finish(IniEditStatus::Unchanged, text);

    const bool pad = target.pad_comment && !value.empty();
    const std::size_t next_size =
        text.size() - (target.value_end - target.value_begin) + value.size() +
        (pad ? 1u : 0u);
    if (next_size > kMaxIniEditBytes) return Finish(IniEditStatus::TooLarge, text);

    IniEditResult result;
    result.status = IniEditStatus::Applied;
    result.text.reserve(next_size);
    result.text = std::string(text.substr(0, target.value_begin));
    result.text += value;
    if (pad) result.text.push_back(' ');
    result.text += text.substr(target.value_end);
    return result;
}

}  // namespace playden::sls
