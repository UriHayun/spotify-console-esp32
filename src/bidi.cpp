#include "bidi.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>

namespace Bidi {

bool Char::is_rtl() const { return dir == Dir::Rtl; }
bool Char::is_ltr() const { return dir == Dir::Ltr; }
bool Char::is_neutral() const { return dir == Dir::Neutral; }

bool Char::is_strong_rtl(const char32_t c) {
    return (c >= 0x0590 && c <= 0x05FF) || (c >= 0xFB1D && c <= 0xFB4F);
}

bool Char::is_strong_ltr(const char32_t c) {
    // ASCII letters (A-Z, a-z)
    if (c < 0x80) {
        return std::isalpha(static_cast<unsigned char>(c)) != 0;
    }

    // Extended Latin (é, ã, ñ, etc.)
    if (c >= 0x00C0 && c <= 0x024F) {
        return true;
    }

    return false;
}

char32_t Char::mirror_rtl_bracket(const char32_t c) {
    switch (c) {
    case '(':
        return ')';
    case ')':
        return '(';
    case '[':
        return ']';
    case ']':
        return '[';
    case '{':
        return '}';
    case '}':
        return '{';
    case '<':
        return '>';
    case '>':
        return '<';
    default:
        return c;
    }
}

Char Char::from_code_pt(const char32_t c) {
    if (is_strong_rtl(c)) {
        return {c, Dir::Rtl};
    }

    if (is_strong_ltr(c) || (c >= '0' && c <= '9')) {
        return {c, Dir::Ltr};
    }

    return {c, Dir::Neutral};
}

Str::Str(const String &str) {
    std::size_t char_byte_cnt = 0;
    for (std::size_t i = 0; i < str.length(); i += char_byte_cnt) {
        const auto b = static_cast<uint8_t>(str[i]);

        // Determine total byte length of this UTF-8 character (1-4 bytes)
        char_byte_cnt = b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : b >= 0xC0 ? 2 : 1;

        // Decode the UTF-8 character into a 32-bit Unicode code point
        char32_t code_pt = (char_byte_cnt == 1) ? b : (b & (0x7F >> char_byte_cnt));
        for (std::size_t j = 1; j < char_byte_cnt && (i + j) < str.length(); ++j) {
            code_pt = (code_pt << 6) | (static_cast<uint8_t>(str[i + j]) & 0x3F);
        }
        chars_.push_back(Char::from_code_pt(code_pt));
    }
}

bool Str::is_empty() const { return chars_.empty(); }

// Returns true if the entire UTF-8 string contains strong LTR characters (no Hebrew or
// neutral-only text)
bool Str::is_strong_ltr() const {
    if (is_empty()) {
        return false;
    }
    for (const auto &c : chars_) {
        if (!c.is_ltr()) {
            return false;
        }
    }
    return true;
}

Dir Str::base_dir() const {
    for (const auto &c : chars_) {
        if (c.is_rtl()) {
            return Dir::Rtl;
        }
        if (Char::is_strong_ltr(c.code_pt)) {
            return Dir::Ltr;
        }
    }
    return Dir::Ltr;
}

void Str::resolve_neutrals(const Dir base) {
    const std::size_t n = chars_.size();
    for (std::size_t i = 0; i < n; i++) {
        if (!chars_[i].is_neutral()) {
            continue;
        }

        Dir prev = Dir::Neutral;
        Dir next = Dir::Neutral;

        for (std::size_t j = i; j-- > 0;) {
            if (!chars_[j].is_neutral()) {
                prev = chars_[j].dir;
                break;
            }
        }

        for (std::size_t j = i + 1; j < n; j++) {
            if (!chars_[j].is_neutral()) {
                next = chars_[j].dir;
                break;
            }
        }
        chars_[i].dir = (prev != Dir::Neutral && prev == next) ? prev : base;
    }
}

String Str::to_visual(const Dir base) const {
    std::vector<std::u32string> runs;
    const std::size_t n = chars_.size();

    for (std::size_t i = 0; i < n;) {
        std::size_t j = i;
        std::u32string run;
        while (j < n && chars_[j].dir == chars_[i].dir) {
            const char32_t c = chars_[i].is_rtl() ? Char::mirror_rtl_bracket(chars_[j].code_pt)
                                                  : chars_[j].code_pt;
            run.push_back(c);
            j++;
        }
        if (chars_[i].is_rtl()) {
            std::reverse(run.begin(), run.end());
        }
        runs.push_back(run);
        i = j;
    }

    if (base == Dir::Rtl) {
        std::reverse(runs.begin(), runs.end());
    }

    String out;
    for (const auto &run : runs) {
        for (const char32_t c : run) {
            if (c < 0x80) {
                out += static_cast<char>(c);
            } else if (c < 0x800) {
                out += static_cast<char>(0xC0 | (c >> 6));
                out += static_cast<char>(0x80 | (c & 0x3F));
            } else if (c < 0x10000) {
                out += static_cast<char>(0xE0 | (c >> 12));
                out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (c & 0x3F));
            } else {
                out += static_cast<char>(0xF0 | (c >> 18));
                out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
                out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (c & 0x3F));
            }
        }
    }
    return out;
}

String str_to_visual(const String &str) {
    Str s(str);
    if (s.is_empty() || s.is_strong_ltr()) {
        return str;
    }

    const Dir base = s.base_dir();
    s.resolve_neutrals(base);
    return s.to_visual(base);
}

}  // namespace Bidi
