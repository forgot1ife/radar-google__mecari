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

#include "mecari/counter_suffix/suffix_word_verbalizer_rules.h"

#include <cstddef>

#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/string_view.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/string.h"
#include "flatbuffers/vector.h"
#include "mecari/counter_suffix/suffix_word_verbalizer_rules.lite.fbs.h"
#include "mecari/counter_suffix/suffix_word_verbalizer_rules_matchers.lite.fbs.h"
#include "mecari/semiotic/japanese_number_factorization.h"
#include "mecari/text.h"
#include "subako_nlp/text_matchers/text_matchers.h"
#include "subako_nlp/text_matchers/text_matchers_unicode.h"
#include "subako_nlp/unicode/utf8_decode.h"
#include "unicode/uscript.h"

namespace mecari::counter_suffix {

namespace {

using ::subako_nlp::DecodeUtf8;
using ::subako_nlp::UnsafeLastUtf8CodePoint;

// Implementation of `str->string_view()` for Abseil string views.
absl::string_view FbStrView(const flatbuffers::String* str) {
  return absl::string_view(str->c_str(), str->size());
}

}  // namespace

using ::subako_nlp::text_matchers::AnyOf;
using ::subako_nlp::text_matchers::Eq;
using ::subako_nlp::text_matchers::HasScript;
using ::subako_nlp::text_matchers::IsAnchor;
using ::subako_nlp::text_matchers::Matches;
using ::subako_nlp::text_matchers::Seq;

absl::StatusOr<GeneralCategory> GetGeneralCounterCategory(
    absl::string_view suffix, absl::string_view suffix_reading) {
  absl::string_view s = suffix;
  absl::string_view r = suffix_reading;

  // "F" as in floor, 階 (e.g. 1F):
  if ((s == "F" || s == "階") && r == "かい") return GeneralCategory::KAI_FLOOR;

  // キロ
  if ((absl::StartsWith(s, "キロ") || absl::StartsWith(s, "k") ||
       absl::StartsWith(s, "K")) &&
      absl::StartsWith(r, "きろ"))
    return GeneralCategory::KILO;

  // Validate reading:
  // Reading is Hiragana, all Hiragana are 3 code units long and begin with the
  // '\xE3' code unit:
  constexpr std::size_t kReadingCodePointSize = 3;
  if (r.size() < kReadingCodePointSize || r[0] != '\xE3')
    return GeneralCategory::NONE;

  // The second code unit is either \x81 or \x82 (except
  // "ー" but a reading can't start with it).
  const bool is_x81 = (r[1] == '\x81');
  if (!is_x81 && r[1] != '\x82') return GeneralCategory::NONE;

  const char u2 = r[kReadingCodePointSize - 1];
  const absl::string_view r1 =
      r.size() <= kReadingCodePointSize
          ? ""
          : r.substr(kReadingCodePointSize, kReadingCodePointSize);

  // Rule 1 matches many code points. In order to reduce binary size,
  // we match ranges directly instead of storing a set.
  //
  // UTF8 code units are matched as it's slightly easier here than matching
  // code points and we can avoid decoding.
  //
  // あいうえおがぎぐげござずぜぞだぢ:
  //   \xE3\x81[\x82-\xA2 ^\x98(じ) | mod 2 = 0].
  // ばびぶべぼ: \xE3\x81[\xB0-\xBC | mod 3 = 2].
  // づでどまみ: \xE3\x81[\xA5\xA7\xA9\xBE\xBF].
  // むめも:    \xE3\x82[\x80-\x82]
  // らりるれろ: \xE3\x82[\x89-\x8D].
  // TODO: We don't do anything with DEFAULT_1. Why match it?
  if ((is_x81 &&
       ((u2 >= '\x82' && u2 <= '\xA2' && (u2 % 2) == 0 && u2 != '\x98') ||
        (u2 >= '\xB0' && u2 <= '\xBC' && (u2 % 3) == 2) ||
        (u2 == '\xA5' || u2 == '\xA7' || u2 == '\xA9' || u2 == '\xBE' ||
         u2 == '\xBF'))) ||
      (!is_x81 && ((u2 == '\x80' || u2 == '\x81' || u2 == '\x82') ||
                   (u2 >= '\x89' && u2 <= '\x8D')))) {
    return GeneralCategory::DEFAULT_1;
  }

  if (u2 == '\x98' /* じ */) {
    if (r1 == "ゃ" || r1 == "ゅ" || r1 == "ょ") {
      return GeneralCategory::DEFAULT_2;
    }
    return GeneralCategory::DEFAULT_4;
  }

  // なにぬねの: \xE3\x81[\xAA-\xAE]
  if (is_x81 && u2 >= '\xAA' && u2 <= '\xAE') {
    if ((absl::StartsWith(suffix, "ナノ") || absl::StartsWith(suffix, "n")) &&
        absl::StartsWith(suffix_reading, "なの")) {
      // Sandhi does not apply to nano-.
      return GeneralCategory::NONE;
    }
    return GeneralCategory::DEFAULT_3;
  }

  Text text;
  ABSL_RETURN_IF_ERROR(text.Set(suffix));

  // かきくけこ: \xE3\x81[\x8B..\x93 | mod 2 == 1].
  const bool is_ka_ki_ku_ke_ko =
      is_x81 && u2 >= '\x8B' && u2 <= '\x93' && (u2 % 2 == 1);

  if (Matches(text,
              AnyOf(HasScript(USCRIPT_LATIN), Eq("%"),
                    // Katakana only if followed by katakana, because suffixes
                    // such as ヶ月 are in other categories.
                    Seq(HasScript(USCRIPT_KATAKANA),
                        AnyOf(HasScript(USCRIPT_KATAKANA), IsAnchor()))))) {
    if (is_ka_ki_ku_ke_ko) return GeneralCategory::DEFAULT_5;

    // ばびぶべぼ: \xE3\x81[\xB0-\xBC | mod 3 = 2].
    // ぱぴぷぺぽ: \xE3\x81[\xB1-\xBD | mod 3 = 0].
    if (is_x81 && (u2 >= '\xB0' && u2 <= '\xBD' && (u2 % 3 != 1))) {
      return GeneralCategory::DEFAULT_6;
    }
  }

  if (is_ka_ki_ku_ke_ko) return GeneralCategory::DEFAULT_7;

  // さしすせそたち: \xE3\x81[\x95-\xA1 | mod 2 = 1]
  // つてと:        \xE3\x81[\xA4\xA6\xA8]
  if (is_x81 && ((u2 >= '\x95' && u2 <= '\xA1' && (u2 % 2) == 1) ||
                 u2 == '\xA4' || u2 == '\xA6' || u2 == '\xA8'))
    return GeneralCategory::DEFAULT_8;

  // はひふへほ: \xE3\x81[\xAF-\xBB | mod 3 = 1]
  if (is_x81 && u2 >= '\xAF' && u2 <= '\xBB' && (u2 % 3) == 1 && r1 != "ー") {
    for (int i = 0; i < text.size(); ++i) {
      if (Matches(text, i, HasScript(USCRIPT_HAN))) {
        return GeneralCategory::DEFAULT_9;
      }
    }
  }
  if (s == "羽" && r == "わ") return GeneralCategory::DEFAULT_10;
  return GeneralCategory::NONE;
}

NumberSuffixEuphony ApplyRule(
    const flatbuffers::Vector<flatbuffers::Offset<NumPronSuffixMatcher>>&
        matchers,
    std::size_t num_decimal_fraction_digits, absl::string_view number_reading) {
  const auto apply = [num_decimal_fraction_digits](
                         const NumPronSuffixMatcher* m,
                         absl::string_view num_reading_to_replace,
                         absl::string_view sokuon_pron = "") {
    NumberSuffixEuphony result;
    if (m->decimal_fraction_digits_count_lt() != 0 &&
        num_decimal_fraction_digits >= m->decimal_fraction_digits_count_lt()) {
      return result;
    }
    if (m->suf() == CounterSuffixModificationType::VOICE) {
      result.counter_change.type = CounterSuffixChange::VOICE;
    } else if (m->suf() == CounterSuffixModificationType::DEVOICE) {
      result.counter_change.type = CounterSuffixChange::DEVOICE;
    } else if (m->suf_replace() != nullptr) {
      result.counter_change.type = CounterSuffixChange::REPLACE;
      result.counter_change.replacement = FbStrView(m->suf_replace());
    }
    if (m->replace() != nullptr) {
      result.number_suffix_to_replace = num_reading_to_replace;
      result.number_suffix_replacement = FbStrView(m->replace());
    } else if (m->sokuon()) {
      if (sokuon_pron.empty()) return result;
      result.number_suffix_to_replace = num_reading_to_replace;
      result.number_suffix_replacement = sokuon_pron;
    }
    return result;
  };

  constexpr char kZero[] = "ぜろ";
  constexpr char kIchi[] = "いち";
  constexpr char kSan[] = "さん";
  constexpr char kYon[] = "よん";
  constexpr char kRoku[] = "ろく";
  constexpr char kNana[] = "なな";
  constexpr char kHachi[] = "はち";
  constexpr char kSen[] = "せん";
  constexpr char kZen[] = "ぜん";
  constexpr char kMan[] = "まん";
  constexpr char kNani[] = "なに";
  constexpr char kNann[] = "なん";
  const absl::string_view r = number_reading;
  for (const auto* m : matchers) {
    switch (m->val()) {
      case NumPronSuffix::ICHI:
        if (absl::EndsWith(r, kIchi)) return apply(m, kIchi, "いっ");
        break;
      case NumPronSuffix::SAN:
        if (absl::EndsWith(r, kSan)) return apply(m, kSan);
        break;
      case NumPronSuffix::YON:
        if (absl::EndsWith(r, kYon)) return apply(m, kYon, "よっ");
        break;
      case NumPronSuffix::ROKU:
        if (absl::EndsWith(r, kRoku)) return apply(m, kRoku, "ろっ");
        break;
      case NumPronSuffix::NANA:
        if (absl::EndsWith(r, kNana)) return apply(m, kNana);
        break;
      case NumPronSuffix::HACHI:
        if (absl::EndsWith(r, kHachi)) return apply(m, kHachi, "はっ");
        break;
      case NumPronSuffix::KYUU:
        if (r.size() >= 9 &&
            absl::EndsWith(r.substr(0, r.size() - 3), "きゅ")) {
          if (absl::EndsWith(r, "ー")) return apply(m, "きゅー");
          if (absl::EndsWith(r, "う")) return apply(m, "きゅう");
        }
        break;
      case NumPronSuffix::JYUU:
        if (r.size() >= 9 &&
            absl::EndsWith(r.substr(0, r.size() - 3), "じゅ")) {
          if (absl::EndsWith(r, "ー")) return apply(m, "じゅー", "じゅっ");
          if (absl::EndsWith(r, "う")) return apply(m, "じゅう", "じゅっ");
        }
        break;
      case NumPronSuffix::HYAKU: {
        if (r.size() < 9 || !absl::EndsWith(r, "ゃく")) break;
        const absl::string_view c = r.substr(r.size() - 9, 3);
        if (c == "ひ") return apply(m, "ひゃく", "ひゃっ");
        if (c == "び") return apply(m, "びゃく", "びゃっ");
        if (c == "ぴ") return apply(m, "ぴゃく", "ぴゃっ");
        break;
      }
      case NumPronSuffix::SEN:
        if (absl::EndsWith(number_reading, kSen)) return apply(m, kSen);
        if (absl::EndsWith(number_reading, kZen)) return apply(m, kZen);
        break;
      case NumPronSuffix::MAN:
        if (absl::EndsWith(number_reading, kMan)) return apply(m, kMan);
        break;
      case NumPronSuffix::ZERO:
        if (absl::EndsWith(number_reading, kZero)) return apply(m, kZero);
        break;
      case NumPronSuffix::NANI:
        if (absl::EndsWith(number_reading, kNani)) return apply(m, kNani);
        break;
      case NumPronSuffix::NANN:
        if (absl::EndsWith(number_reading, kNann)) return apply(m, kNann);
        break;
      default:
        return {};
    }
  }
  return {};
}

NumberSuffixEuphony ApplyExceptionRule(
    const ExceptionRuleValue& rule, absl::string_view number,
    absl::string_view number_reading_last_word,
    absl::string_view code_point_before) {
  NumberSuffixEuphony result;
  const auto apply = [&](const PronReplacements& p) {
    if (p.preserve()) {
      result.preserve = true;
    } else {
      if (p.num() != nullptr) {
        result.number_suffix_to_replace = number_reading_last_word;
        result.number_suffix_replacement = FbStrView(p.num());
      }
      if (p.suf() != nullptr) {
        result.counter_change.type = CounterSuffixChange::REPLACE;
        result.counter_change.replacement = FbStrView(p.suf());
      }
    }
    return result;
  };

  if (rule.code_point_before_ne() != nullptr && !code_point_before.empty()) {
    for (const auto* cp : *rule.code_point_before_ne()) {
      if (FbStrView(cp) == code_point_before) return result;
    }
  }

  if (rule.num() != nullptr) {
    int num = -1;
    if (number == "10" || number == "十") {
      num = 10;
    } else if (number == "14" || number == "十四") {
      num = 14;
    } else if (number == "17" || number == "十七") {
      num = 17;
    } else if (number == "24" || number == "二十四") {
      num = 24;
    } else if (number == "27" || number == "二十七") {
      num = 27;
    } else {
      if (number.size() > 1 && number[0] == '0') number.remove_prefix(1);
      std::size_t code_point_len;
      const char32_t code_point = DecodeUtf8(number, &code_point_len);
      if (code_point_len == number.size()) {
        num = ToDigitArabicOrKanji(code_point);
      }
    }
    if (num != -1) {
      for (const auto& m : *rule.num()) {
        if (m->code_point_before() == nullptr ||
            FbStrView(m->code_point_before()) == code_point_before) {
          for (const auto eq : *m->eq()) {
            if (num == eq) {
              return apply(*m->pron());
            }
          }
        }
      }
    }
  }

  if (rule.last_digit() != nullptr) {
    const int last_digit =
        ToDigitArabicOrKanji(UnsafeLastUtf8CodePoint(number));
    if (last_digit != -1) {
      for (const auto& m : *rule.last_digit()) {
        for (const auto eq : *m->eq()) {
          if (last_digit == eq) {
            return apply(*m->pron());
          }
        }
      }
    }
  }

  if (rule.num_text() != nullptr) {
    for (const auto& m : *rule.num_text()) {
      for (const auto* eq : *m->eq()) {
        if (FbStrView(eq) == number) return apply(*m->pron());
      }
    }
  }

  if (rule.otherwise() != nullptr) return apply(*rule.otherwise()->pron());
  return result;
}

}  // namespace mecari::counter_suffix
