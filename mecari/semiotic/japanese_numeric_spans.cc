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

#include "mecari/semiotic/japanese_numeric_spans.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/fixed_array.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/string_view.h"
#include "absl/types/span.h"
#include "mecari/char_category/japanese_char_categories.h"
#include "mecari/semiotic/japanese_number_factorization.h"
#include "mecari/semiotic/japanese_number_verbalization.h"
#include "mecari/span.h"
#include "mecari/text.h"
#include "mecari/util.h"
#include "subako_nlp/text_matchers/text_matchers.h"
#include "subako_nlp/text_matchers/text_matchers_unicode.h"
#include "subako_nlp/unicode/utf8_encode.h"

namespace mecari {

namespace {

using ::subako_nlp::UnsafeEncodeUtf8;
using ::subako_nlp::text_matchers::AnyCodePoint;
using ::subako_nlp::text_matchers::AnyOf;
using ::subako_nlp::text_matchers::CodePointIs;
using ::subako_nlp::text_matchers::Eq;
using ::subako_nlp::text_matchers::MatchBefore;
using ::subako_nlp::text_matchers::MatchFrom;
using ::subako_nlp::text_matchers::Not;
using ::subako_nlp::text_matchers::Seq;

bool IsSubMyriadKanjiPower(char32_t code_point) {
  const int power = ToKanjiPower(code_point);
  return power != -1 && power < 4;
}

// Returns the next span of Arabic digits and/or Kanji numbers.
NumericSpan FindNextNumber(const TextSlice& text,
                           const JapaneseCharacterCategories& char_categories,
                           int from, KanjiNumbersMode kanji_numbers_mode) {
  NumericSpan result;
  const int len = text.size();
  const bool allow_kanji = kanji_numbers_mode != KanjiNumbersMode::kNone;
  int begin = -1;
  for (int i = from; i < len; ++i) {
    const char32_t code_point = text.code_point(i);
    if (IsArabicDigit(code_point) ||
        (allow_kanji && IsKanjiDigit(code_point))) {
      begin = i;
      break;
    } else if (allow_kanji && IsSubMyriadKanjiPower(code_point)) {
      // Powers >= 10^4 without preceding numbers are not allowed. In
      // kPureSubMyriadOnly, also skip sub-myriad powers immediately after an
      // Arabic digit (e.g. `3千3百円`, `3千万`).
      if (kanji_numbers_mode == KanjiNumbersMode::kPureSubMyriadOnly && i > 0 &&
          IsArabicDigit(text.code_point(i - 1))) {
        continue;
      }
      begin = i;
      break;
    }
  }
  if (begin == -1) return result;
  result.span.begin = begin;
  result.span.begin_ws = char_categories.FindLastPrecedingSpace(begin);

  if (kanji_numbers_mode == KanjiNumbersMode::kPureSubMyriadOnly) {
    if (IsArabicDigit(text.code_point(begin))) {
      for (int i = begin + 1; i < len; ++i) {
        if (!IsArabicDigit(text.code_point(i))) {
          result.span.end = i;
          return result;
        }
      }
      result.span.end = len;
      return result;
    }
    for (int i = begin; i < len; ++i) {
      const char32_t code_point = text.code_point(i);
      if (IsKanjiDigit(code_point)) {
        result.has_kanji_digit = true;
      } else if (IsSubMyriadKanjiPower(code_point)) {
        result.has_kanji_power = true;
      } else {
        result.span.end = i;
        return result;
      }
    }
    result.span.end = len;
    return result;
  }

  bool has_arabic_digit = false;
  for (int i = begin; i < len; ++i) {
    const char32_t code_point = text.code_point(i);
    if (IsArabicDigit(code_point)) {
      if (result.has_kanji_digit) {
        // Arabic digits are not allowed after kanji digits.
        result.span.end = i;
        return result;
      }
      has_arabic_digit = true;
      continue;
    }
    if (allow_kanji && IsKanjiDigit(code_point) &&
        (!has_arabic_digit || result.has_kanji_digit)) {
      result.has_kanji_digit = true;
    } else if (allow_kanji && IsKanjiPower(code_point)) {
      result.has_kanji_power = true;
    } else {
      result.span.end = i;
      return result;
    }
  }
  result.span.end = len;
  return result;
}

// Whether `a` is immediately followed by a single code point and then `b`.
bool AreConsecutiveWithSeparator(const NumericSpan& a, const NumericSpan& b) {
  return a.span.end + 1 == b.span.begin;
}

// Returns true if the given spans (all consecutive modulo a separator code
// point) form a single number.
bool DigitGroupSeparatorsAreValid(const TextSlice& text,
                                  absl::Span<const NumericSpan> spans) {
  if (ToDigitArabicOrKanji(text.code_point(spans[0].span.begin)) == 0) {
    return false;
  }
  bool preceding_span_has_kanji_digit = spans[0].has_kanji_digit;
  if (spans[0].span.size() > 4) return false;
  for (int i = 1; i < spans.size(); ++i) {
    const auto& num_span = spans[i];
    const int size = num_span.span.size();
    if (size != 3 && size != 4) return false;

    // Do not treat spans such as "三、100" as a single group.
    if (preceding_span_has_kanji_digit) {
      if (!num_span.has_kanji()) return false;
    } else {
      preceding_span_has_kanji_digit = num_span.has_kanji_digit;
    }
  }
  return true;
}

NumericSpan MergeSpans(absl::Span<NumericSpan> spans) {
  NumericSpan result(Span::Merge(spans.front().span, spans.back().span));
  for (const auto& span : spans) {
    result.has_kanji_digit |= span.has_kanji_digit;
    result.has_kanji_power |= span.has_kanji_power;
  }
  return result;
}

void SortSpans(std::vector<NumericSpan>& spans) {
  absl::c_sort(spans, [](const NumericSpan& a, const NumericSpan& b) {
    return a.span.end < b.span.end ||
           (a.span.end == b.span.end && a.span.begin_ws < b.span.begin_ws);
  });
}

// Requires: spans are sorted with `SortSpans`.
void MarkDuplicateSpansForRemoval(absl::Span<NumericSpan> spans) {
  if (spans.size() < 2) return;
  for (size_t i = 0; i < spans.size() - 1; ++i) {
    if (spans[i].span.begin_ws == spans[i + 1].span.begin_ws &&
        spans[i].span.end == spans[i + 1].span.end) {
      spans[i].span = Span::NotFound();
    }
  }
}

void DeleteRemovedSpans(std::vector<NumericSpan>& spans) {
  spans.erase(std::remove_if(spans.begin(), spans.end(),
                             [&](const NumericSpan& num_span) {
                               return !num_span.span.found();
                             }),
              spans.end());
}

void AnalyzeArabicNumericSpan(const TextSlice& text, NumericSpan* num_span) {
  for (std::size_t i = num_span->span.begin; i < num_span->span.end; ++i) {
    const char32_t code_point = text.code_point(i);
    if (IsDigitGroupSeparator(code_point)) {
      num_span->group_separator = code_point;
      continue;
    }
    const int digit = ToArabicDigit(code_point);
    if (digit != -1) num_span->digits.push_back(digit);
  }
}

void AnalyzeMixedKanjiNumericSpan(const TextSlice& text,
                                  NumericSpan* num_span) {
  for (std::size_t i = num_span->span.begin; i < num_span->span.end; ++i) {
    const char32_t code_point = text.code_point(i);
    if (IsDigitGroupSeparator(code_point)) {
      num_span->group_separator = code_point;
      continue;
    }
    int digit = ToArabicDigit(code_point);
    if (digit == -1) {
      digit = ToKanjiDigit(code_point);
      if (digit != -1) num_span->has_kanji_digit = true;
    }
    if (digit == -1) num_span->has_kanji_power = true;
  }
  auto parsed_digits = ParseMixedKanjiCardinal(
      text.utf8_slice(num_span->span.begin, num_span->span.end));
  if (parsed_digits.ok()) {
    num_span->digits = std::move(parsed_digits).value();
  }
}

Digits ParsePureSubMyriadKanjiDigits(const TextSlice& text,
                                     const NumericSpan& num_span) {
  Digits digits;
  if (!num_span.has_kanji_power) {
    for (std::size_t i = num_span.span.begin; i < num_span.span.end; ++i) {
      const int digit = ToKanjiDigit(text.code_point(i));
      if (digit == -1) return {};
      digits.push_back(digit);
    }
    return digits;
  }

  // Strictly parse a sub-myriad place-value Kanji numeral in [1, 9999] with
  // strictly descending powers (千 > 百 > 十), at most one non-zero digit
  // before each power, and at most one trailing non-zero digit.
  static constexpr int kPower10[] = {1, 10, 100, 1000};
  int value = 0;
  int last_power = 4;
  int pending_digit = -1;
  for (std::size_t i = num_span.span.begin; i < num_span.span.end; ++i) {
    const char32_t cp = text.code_point(i);
    if (const int digit = ToKanjiDigit(cp); digit != -1) {
      if (digit == 0 || pending_digit != -1) return {};
      pending_digit = digit;
    } else if (const int power = ToKanjiPower(cp); power != -1 && power < 4) {
      if (power >= last_power) return {};
      const int coeff = pending_digit == -1 ? 1 : pending_digit;
      value += coeff * kPower10[power];
      pending_digit = -1;
      last_power = power;
    } else {
      return {};
    }
  }
  if (pending_digit != -1) value += pending_digit;
  if (value <= 0) return {};
  for (int v = value; v > 0; v /= 10) digits.push_back(v % 10);
  absl::c_reverse(digits);
  return digits;
}

void AnalyzeSpan(const TextSlice& text, NumericSpan& num_span,
                 KanjiNumbersMode kanji_numbers_mode) {
  if (num_span.has_kanji()) {
    if (kanji_numbers_mode == KanjiNumbersMode::kPureSubMyriadOnly) {
      num_span.digits = ParsePureSubMyriadKanjiDigits(text, num_span);
    } else {
      AnalyzeMixedKanjiNumericSpan(text, &num_span);
    }
  } else {
    AnalyzeArabicNumericSpan(text, &num_span);
  }
}

void MergeDigitSeparatorGroups(const TextSlice& text,
                               KanjiNumbersMode kanji_numbers_mode,
                               std::vector<NumericSpan>& spans) {
  if (spans.size() <= 1) return;

  // Merge consecutive spans if the digit group separator positions seem valid.
  const auto process_consecutive = [&](std::size_t begin, std::size_t end,
                                       char32_t separator,
                                       char32_t prev_separator) {
    if (begin + 1 == end) return;
    auto sequence = absl::MakeSpan(&spans[begin], end - begin);

    // If it's preceded by the same type of separator (except space),
    // then it is highly unlikely to be a digits group.
    if (separator != U' ' && spans[begin].prev_code_point(text) == separator)
      return;

    // If surrounded by \d-...-\d, then the group separator most likely denotes
    // a list, e.g. of telephone numbers.
    const uint32_t spans_begin = sequence.front().span.begin;
    const uint32_t spans_end = sequence.back().span.end;
    if (spans_begin >= 2 && spans_end <= text.size() - 2 &&
        MatchBefore(text, spans_begin, Seq(CodePointIs(IsArabicDigit), Eq('-')))
            .ok() &&
        MatchFrom(text, spans_end, Seq(Eq('-'), CodePointIs(IsArabicDigit)))
            .ok()) {
      return;
    }

    if (!DigitGroupSeparatorsAreValid(text, sequence)) return;
    NumericSpan mergedSpan = MergeSpans(sequence);
    AnalyzeSpan(text, mergedSpan, kanji_numbers_mode);
    if (mergedSpan.digits.empty()) return;

    // Preserve existing spans for ambiguous cases.
    // 1. Space-separated digit groups.
    // 2. Groups immediately preceded by a different non-space separator,
    // e.g.
    //    10:20、2018
    if (separator == U' ' ||
        (prev_separator != U'\0' && prev_separator != U' ' &&
         prev_separator != separator)) {
      // Insert at the end to avoid quadratic behaviour (sorted later).
      spans.push_back(MergeSpans(sequence));
    } else {
      spans[begin] = MergeSpans(sequence);
      for (auto& n_span : sequence.subspan(1)) n_span.span = Span::NotFound();
    }
  };

  // Find consecutive spans separated by the same digit separator.
  int begin = 0;
  char32_t separator = spans[0].next_code_point(text);
  char32_t prev_separator = U'\0';
  for (int end = 1; end < spans.size(); ++end) {
    const char32_t next_separator = spans[end - 1].next_code_point(text);
    const bool are_consecutive =
        AreConsecutiveWithSeparator(spans[end - 1], spans[end]);
    const bool skip_kanji =
        kanji_numbers_mode == KanjiNumbersMode::kPureSubMyriadOnly &&
        (spans[end - 1].has_kanji() || spans[end].has_kanji());
    if (!are_consecutive || skip_kanji || separator != next_separator ||
        !IsDigitGroupSeparator(separator)) {
      process_consecutive(begin, end, separator, prev_separator);
      prev_separator =
          (are_consecutive && !skip_kanji) ? next_separator : U'\0';
      begin = end;
      if (!are_consecutive || skip_kanji || next_separator != U'.') {
        // Allow a different separator.
        separator = spans[end].next_code_point(text);
      }
    }
  }
  process_consecutive(begin, spans.size(), separator, prev_separator);
  DeleteRemovedSpans(spans);
}

// Returns the position of decimal quantity start.
// Returns num_span.span.end if the span does not contain a decimal quantity.
// Returns -1 if the span is not a valid fraction span.
int ValidateDecimalFractionAndFindQuantity(const TextSlice& text,
                                           const NumericSpan& num_span) {
  if (num_span.has_group_separator()) return -1;
  const auto& span = num_span.span;
  if (!num_span.has_kanji_power) return span.end;

  // A sequence of kanji or arabic digits optionally followed by quantity.
  int first_kanji_power = -1;
  int first_kanji_power_pos = -1;
  if (IsArabicDigit(text.code_point(span.begin))) {
    for (int i = span.begin + 1; i < span.end; ++i) {
      const char32_t code_point = text.code_point(i);
      const int power = ToKanjiPower(code_point);
      if (power == -1) {
        if (!IsArabicDigit(code_point)) return -1;
      } else {
        first_kanji_power = power;
        first_kanji_power_pos = i;
        break;
      }
    }
  } else if (IsKanjiDigit(text.code_point(span.begin))) {
    for (int i = span.begin + 1; i < span.end; ++i) {
      const char32_t code_point = text.code_point(i);
      const int power = ToKanjiPower(code_point);
      if (power == -1) {
        if (!IsKanjiDigit(code_point)) return -1;
      } else {
        first_kanji_power = power;
        first_kanji_power_pos = i;
        break;
      }
    }
  } else {
    return -1;
  }

  // Up to 2 decimal quantity kanji.
  if (first_kanji_power_pos == -1) return span.end;
  if (first_kanji_power == 1) return -1;
  if (first_kanji_power_pos == span.end - 1 ||
      (first_kanji_power_pos == span.end - 2 &&
       ToKanjiPower(text.code_point(span.end - 1)) > first_kanji_power)) {
    return first_kanji_power_pos;
  }
  return -1;
}

void DetectDecimals(const TextSlice& text, KanjiNumbersMode kanji_numbers_mode,
                    std::vector<NumericSpan>& num_spans) {
  absl::FixedArray<int> decimal_fracs(num_spans.size());
  decimal_fracs[0] = -1;
  for (int i = 1; i < num_spans.size(); ++i) {
    auto& num_span = num_spans[i];
    if (kanji_numbers_mode == KanjiNumbersMode::kPureSubMyriadOnly &&
        num_span.has_kanji()) {
      decimal_fracs[i] = -1;
      continue;
    }
    const int quantity_start =
        ValidateDecimalFractionAndFindQuantity(text, num_span);

    // 1. Preceded by an appropriate decimal separator.
    // 2. Not followed by the same decimal separator and a digit.
    const char32_t prev = num_span.prev_code_point(text);
    if (quantity_start != -1 &&
        (prev == U'.' ||
         (prev == U'・' && (num_span.has_kanji_digit ||
                            num_span.next_code_point(text) == U'%'))) &&
        MatchFrom(
            text, num_span.span.end,
            AnyOf(Not(Eq(prev)),
                  Seq(AnyCodePoint, Not(CodePointIs(IsDigitArabicOrKanji)))))
            .ok()) {
      decimal_fracs[i] = quantity_start;
    } else {
      decimal_fracs[i] = -1;
    }
  }

  for (int i = 0; i < num_spans.size() - 1; ++i) {
    auto& num_span = num_spans[i];
    auto& next_num_span = num_spans[i + 1];
    const bool is_decimal_int_span =
        !(kanji_numbers_mode == KanjiNumbersMode::kPureSubMyriadOnly &&
          num_span.has_kanji()) &&
        num_span.verbalizable_as_cardinal() &&
        // Is not a decimal fraction span:
        decimal_fracs[i] == -1 &&
        // Followed by a decimal fraction span:
        decimal_fracs[i + 1] != -1 &&
        AreConsecutiveWithSeparator(num_span, next_num_span) &&
        // Not preceded by the same decimal separator:
        num_span.prev_code_point(text) != num_span.next_code_point(text);
    if (is_decimal_int_span) {
      num_span.is_decimal_int = true;
      next_num_span.decimal_quantity_start = decimal_fracs[i + 1];

      // By default, numbers are parsed as cardinals. Here, we re-parse
      // the fractional part.
      //
      // This has 2 effects:
      // 1. The quantity (if any) is not included in `digits`.
      // 2. Leading zeroes are allowed.
      absl::StatusOr<Digits> digits = ParseDecimalFractionalPart(
          text.utf8_slice(next_num_span.span.begin,
                          next_num_span.decimal_quantity_start),
          ToDigitArabicOrKanji);
      if (digits.ok()) next_num_span.digits = *std::move(digits);
    }
  }
}

// Removes spans that have a decimal span as a prefix.
// For example, consider the input "1 99.8 104.3".
// Here, [8 104] is added as a cardinal. However, it is unreachable because
// [99.8] is only added as a decimal, so we remove [8 104].
void RemoveSpansStartingWithDecimalFraction(const TextSlice& text,
                                            std::vector<NumericSpan>& spans) {
  for (size_t i = 0; i < spans.size(); ++i) {
    while (spans[i].is_decimal_frac()) {
      const uint32_t begin = spans[i].span.begin_ws;
      const uint32_t end = spans[i].span.end;
      while (true) {
        if (++i == spans.size()) return;
        if (spans[i].span.begin_ws != begin || spans[i].span.end < end) break;
        spans[i].span = Span::NotFound();
      }
    }
  }
}

void DeleteSpansStartingWithDecimalFraction(const TextSlice& text,
                                            std::vector<NumericSpan>& spans) {
  RemoveSpansStartingWithDecimalFraction(text, spans);
  DeleteRemovedSpans(spans);
}

void FixupMixedKanjiSpans(const TextSlice& full_text,
                          const JapaneseCharacterCategories& char_categories,
                          KanjiNumbersMode kanji_numbers_mode,
                          std::vector<NumericSpan>& spans) {
  const size_t original_size = spans.size();
  bool changed = false;
  for (size_t i = 0; i < original_size; ++i) {
    if (!spans[i].has_kanji() || !spans[i].digits.empty() ||
        spans[i].is_decimal_frac())
      continue;
    // A span with kanji and no digits is not a numeric span but there could be
    // Arabic numeric spans within it.
    const TextSlice text = full_text.slice(0, spans[i].span.end);
    for (NumericSpan cur{Span{0, 0, spans[i].span.begin_ws}};
         (cur = FindNextNumber(text, char_categories, cur.span.end,
                               KanjiNumbersMode::kNone))
             .span.found();) {
      if (cur.span.end < text.size()) {
        const char32_t next_code_point = text.code_point(cur.span.end);
        if (mecari_util::IsCombiningMark(next_code_point) ||
            mecari_util::IsVariationSelector(next_code_point)) {
          continue;
        }
      }
      // This can introduce duplicate spans but we remove them later.
      spans.push_back(cur);
    }
    spans[i].span = Span::NotFound();
    changed = true;
  }
  if (!changed) return;
  SortSpans(spans);
  // We may have introduced duplicate spans above. Remove them.
  MarkDuplicateSpansForRemoval(absl::MakeSpan(spans));
  DeleteRemovedSpans(spans);
  if (spans.empty()) return;
  MergeDigitSeparatorGroups(full_text, kanji_numbers_mode, spans);
  for (NumericSpan& span : spans) {
    if (!span.span.found() || !span.digits.empty()) continue;
    AnalyzeSpan(full_text, span, kanji_numbers_mode);
  }
  DetectDecimals(full_text, kanji_numbers_mode, spans);
  DeleteSpansStartingWithDecimalFraction(full_text, spans);
  SortSpans(spans);
}

void SplitOptionalSpans(const TextSlice& text,
                        const JapaneseCharacterCategories& char_categories,
                        KanjiNumbersMode kanji_numbers_mode,
                        std::vector<NumericSpan>& spans) {
  // The Kei power (京) is also a character frequently used in normal words.
  // Thus, the kei span must be optional.
  const std::size_t initial_size = spans.size();
  for (std::size_t i = 0; i < initial_size; ++i) {
    const NumericSpan& span = spans[i];
    if (text.code_point(span.span.end - 1) != U'京') continue;
    NumericSpan new_span =
        FindNextNumber(text.slice(0, span.span.end - 1), char_categories,
                       span.span.begin_ws, kanji_numbers_mode);
    if (!new_span.span.found()) continue;
    AnalyzeSpan(text, new_span, kanji_numbers_mode);
    spans.push_back(std::move(new_span));
  }
}

}  // namespace

std::vector<NumericSpan> FindNumericSpans(
    const TextSlice& text, const JapaneseCharacterCategories& char_categories,
    KanjiNumbersMode kanji_numbers_mode) {
  std::vector<NumericSpan> spans;
  for (NumericSpan cur; (cur = FindNextNumber(text, char_categories,
                                              cur.span.end, kanji_numbers_mode))
                            .span.found();) {
    if (cur.span.end < text.size()) {
      const char32_t next_code_point = text.code_point(cur.span.end);
      if (mecari_util::IsCombiningMark(next_code_point) ||
          mecari_util::IsVariationSelector(next_code_point)) {
        continue;
      }
    }
    spans.push_back(cur);
  }
  if (spans.empty()) return spans;
  MergeDigitSeparatorGroups(text, kanji_numbers_mode, spans);
  for (auto& span : spans) AnalyzeSpan(text, span, kanji_numbers_mode);
  SplitOptionalSpans(text, char_categories, kanji_numbers_mode, spans);
  SortSpans(spans);
  DetectDecimals(text, kanji_numbers_mode, spans);
  DeleteSpansStartingWithDecimalFraction(text, spans);
  FixupMixedKanjiSpans(text, char_categories, kanji_numbers_mode, spans);
  return spans;
}

std::string NumericSpan::DebugString(const TextSlice& text) const {
  std::string result =
      absl::StrCat(text.utf8_slice(span.begin_ws, span.begin), "[",
                   text.utf8_slice(span.begin, span.end), "]");
  if (!digits.empty()) {
    absl::StrAppend(&result, " ", absl::StrJoin(digits, ""));
  }
  if (has_group_separator()) {
    char utf8_buf[4];
    const absl::string_view group_separator_utf8{
        utf8_buf,
        static_cast<std::size_t>(UnsafeEncodeUtf8(group_separator, utf8_buf))};
    absl::StrAppend(&result, " group_separator=[", group_separator_utf8, "]");
  }
  if (has_kanji_digit) result.append(" has_kanji_digit");
  if (has_kanji_power) result.append(" has_kanji_power");
  if (is_decimal_int) result.append(" is_decimal_int");
  if (is_decimal_frac()) {
    result.append(" is_decimal_frac");
    if (has_decimal_quantity()) {
      absl::StrAppend(&result, "(",
                      text.utf8_slice(decimal_quantity_start, span.end), ")");
    }
  }
  return result;
}

}  // namespace mecari
