#pragma once

#include <Arduino.h>
#include <cstdint>
#include <vector>

namespace Bidi {

enum class Dir : int8_t { Neutral = -1, Ltr = 0, Rtl = 1 };

struct Char {
    char32_t code_pt;
    Dir dir;

    bool is_rtl() const;
    bool is_ltr() const;
    bool is_neutral() const;

    static bool is_strong_rtl(const char32_t c);
    static bool is_strong_ltr(const char32_t c);
    static char32_t mirror_rtl_bracket(const char32_t c);
    static Char from_code_pt(const char32_t c);
};

class Str {
  public:
    explicit Str(const String &str);

    bool is_empty() const;
    bool is_strong_ltr() const;
    Dir base_dir() const;
    void resolve_neutrals(const Dir base);
    String to_visual(const Dir base) const;

  private:
    std::vector<Char> chars_;
};

String str_to_visual(const String &str);

}  // namespace Bidi
