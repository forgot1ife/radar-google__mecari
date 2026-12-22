// Copyright 2026 Google LLC.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#ifndef MECARI_SEMIOTIC_JAPANESE_NUMERIC_SPANS_H_
#define MECARI_SEMIOTIC_JAPANESE_NUMERIC_SPANS_H_

#include <string>
#include <vector>

#include "absl/algorithm/container.h"
#include "mecari/char_category/japanese_char_categories.h"
#include "mecari/semiotic/japanese_number_factorization.h"
#include "mecari/semiotic/japanese_number_verbalization.h"
#include "mecari/span.h"
#include "mecari/text.h"

namespace mecari {

struct NumericSpan {
  NumericSpan() = default;
  explicit NumericSpan(Span span) : span(span) {}

  Span span;
  Digits digits;

  char32_t group_separator = U'\0';
  bool has_group_separator() const { return group_separator != U'\0'; }

  bool has_kanji_digit = false;
  bool has_kanji_power = false;
  bool has_kanji() const { return has_kanji_digit || has_kanji_power; }

  bool is_decimal_int = false;
  int decimal_quantity_start = -1;
  bool is_decimal_frac() const { return decimal_quantity_start != -1; }
  bool has_decimal_quantity() const {
    return is_decimal_frac() && decimal_quantity_start != span.end;
  }

  bool has_zero() const { return absl::c_find(digits, 0) != digits.end(); }
  bool starts_with_zero() const { return !digits.empty() && digits[0] == 0; }
  bool verbalizable_as_cardinal() const {
    return !digits.empty() && digits.size() <= kMaxCardinalDigits &&
           (digits[0] != 0 || digits.size() == 1);
  }

  bool is_two_digits_with_leading_zero() const {
    return digits.size() == 2 && digits[0] == 0;
  }

  inline bool is_arabic_cardinal() const {
    return !has_kanji() && !is_decimal_int && !is_decimal_frac() &&
           verbalizable_as_cardinal();
  }

  char32_t prev_code_point(const TextSlice& text) const {
    if (span.begin == 0) return U'\0';
    return text.code_point(span.begin - 1);
  }

  char32_t prev_code_point(const Text& text) const {
    return prev_code_point(TextSlice{text});
  }

  char32_t next_code_point(const TextSlice& text) const {
    if (span.end == text.size()) return U'\0';
    return text.code_point(span.end);
  }

  char32_t next_code_point(const Text& text) const {
    return next_code_point(TextSlice{text});
  }

  bool is_decimal_part() const { return is_decimal_int || is_decimal_frac(); }

  int as_int() const {
    int result = 0;
    for (const auto d : digits) result = result * 10 + d;
    return result;
  }

  std::string DebugString(const TextSlice& text) const;
};

// Controls how Kanji numerals are matched by `FindNumericSpans`.
enum class KanjiNumbersMode {
  // Match all Kanji and mixed Arabic+Kanji numerals, including myriad powers
  // (万/萬/億/兆/京).
  kAll,
  // Match pure sub-myriad Kanji numerals (digits 〇/零..九 and powers
  // 十/拾/百/千) separately from Arabic numerals and myriad powers. Mixed
  // Arabic+Kanji spans (such as `3千3百円` or `2.5万`) and myriad powers
  // (`一万円` -> `[一]`) are not merged.
  kPureSubMyriadOnly,
  // Match Arabic numerals only; ignore Kanji digits and powers.
  kNone,
};

std::vector<NumericSpan> FindNumericSpans(
    const TextSlice& text, const JapaneseCharacterCategories& char_categories,
    KanjiNumbersMode kanji_numbers_mode = KanjiNumbersMode::kAll);

inline std::vector<NumericSpan> FindNumericSpans(
    const Text& text, const JapaneseCharacterCategories& char_categories,
    KanjiNumbersMode kanji_numbers_mode = KanjiNumbersMode::kAll) {
  return FindNumericSpans(TextSlice{text}, char_categories, kanji_numbers_mode);
}

inline std::vector<NumericSpan> FindNumericSpans(
    const TextSlice& text,
    KanjiNumbersMode kanji_numbers_mode = KanjiNumbersMode::kAll) {
  return FindNumericSpans(text, JapaneseCharacterCategories{text},
                          kanji_numbers_mode);
}

inline std::vector<NumericSpan> FindNumericSpans(
    const Text& text,
    KanjiNumbersMode kanji_numbers_mode = KanjiNumbersMode::kAll) {
  return FindNumericSpans(TextSlice{text}, kanji_numbers_mode);
}

}  // namespace mecari

#endif  // MECARI_SEMIOTIC_JAPANESE_NUMERIC_SPANS_H_
