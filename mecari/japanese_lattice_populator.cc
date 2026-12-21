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

#include "mecari/japanese_lattice_populator.h"

#include <cstddef>
#include <cstdint>

#include "absl/algorithm/container.h"
#include "absl/container/flat_hash_set.h"
#include "absl/strings/ascii.h"
#include "absl/strings/string_view.h"
#include "mecari/char_category/char_category.h"
#include "mecari/char_category/japanese_char_categories.h"
#include "mecari/text.h"
#include "mecari/util.h"
#include "subako_nlp/text_matchers/text_matchers.h"
#include "subako_nlp/text_matchers/text_matchers_emoji.h"
#include "subako_nlp/text_matchers/text_matchers_unicode.h"
#include "unicode/uchar.h"
#include "unicode/uscript.h"
#include "unicode/utypes.h"

namespace mecari {

bool IsJapaneseLseqCandidate(absl::string_view surface) {
  if (!absl::c_all_of(surface, absl::ascii_isalpha)) return false;

  // Allow short words regardless of case, e.g. "abc".
  constexpr std::size_t kMaxAnyCaseLseqLength = 4;
  if (surface.size() <= kMaxAnyCaseLseqLength) return true;

  // Allow words that have only vowels or only consonants regardless of case,
  // e.g. "html".
  bool has_vowel = false, has_consonant = false;
  for (char c : surface) {
    if (mecari_util::IsAsciiVowel(c))
      has_vowel = true;
    else
      has_consonant = true;
    if (has_vowel && has_consonant) break;
  }
  if (!has_vowel || !has_consonant) return true;

  const std::size_t upper_count =
      absl::c_count_if(surface, absl::ascii_isupper);

  // Allow all-uppercase words, e.g. "EMNLP".
  // At most 1 lowercase letter is allowed, e.g. "RBCi".
  return surface.size() - upper_count <= 1;
}

bool IsJapaneseKanaBoundaryAllowed(char32_t cp1, char32_t cp2) {
  // 'ん' and 'ン' can be pronounced independently.
  // e.g. 'なる*ん*だ' (なるのだ),  'ンジャメナ'

  // ぁぃぅぇぉゃゅょゎー
  constexpr auto is_invalid_kana_char = [](char32_t w) {
    return w == U'ぁ' || w == U'ぃ' || w == U'ぅ' || w == U'ぇ' || w == U'ぉ' ||
           w == U'ゃ' || w == U'ゅ' || w == U'ょ' || w == U'ゎ' || w == U'ー';
  };

  // ァィゥェォャュョヮー
  constexpr auto is_invalid_kata_char = [](char32_t w) {
    return w == U'ァ' || w == U'ィ' || w == U'ゥ' || w == U'ェ' || w == U'ォ' ||
           w == U'ャ' || w == U'ュ' || w == U'ョ' || w == U'ヮ' || w == U'ー';
  };

  constexpr auto is_kana = [](char32_t w) {
    return (w >= U'ぁ' && w <= U'ゖ') || w == U'ー';
  };

  constexpr auto is_kata = [](char32_t w) {
    return (w >= U'ァ' && w <= U'ヺ') || w == U'ー';
  };

  return !((is_kana(cp1) && is_invalid_kana_char(cp2)) ||
           (is_kata(cp1) && is_invalid_kata_char(cp2)));
}

bool ShouldAttemptTransliteration(const JapaneseCharacterCategories& categories,
                                  size_t begin, size_t end) {
  for (size_t i = begin; i < end; ++i) {
    if (CharCategoryIsLetter(categories[i])) return true;
  }
  return false;
}

namespace japanese_lattice_populator_internal {

namespace {

using ::subako_nlp::text_matchers::AnyOf;
using ::subako_nlp::text_matchers::CodePointIs;
using ::subako_nlp::text_matchers::Eq;
using ::subako_nlp::text_matchers::HasGeneralCategoryMask;
using ::subako_nlp::text_matchers::HasScript;
using ::subako_nlp::text_matchers::MatchFrom;
using ::subako_nlp::text_matchers::MatchResult;
using ::subako_nlp::text_matchers::Opt;
using ::subako_nlp::text_matchers::Plus;
using ::subako_nlp::text_matchers::Star;

static const auto CaptureCategory = [](std::int8_t* category) {
  return CodePointIs([category](char32_t c) {
    *category = u_charType(c);
    return true;
  });
};

static const auto NotUpperPrecededByLower = [](std::int8_t* prev_category) {
  return CodePointIs([prev_category](char32_t c) {
    const auto category = u_charType(c);
    if (mecari_util::IsLowerThenUpper(*prev_category, category)) return false;
    *prev_category = category;
    return true;
  });
};

static const auto kNotInvalidKatakanaStarter = CodePointIs([](char32_t c) {
  return !(c == U'ァ' || c == U'ィ' || c == U'ゥ' || c == U'ェ' || c == U'ォ' ||
           c == U'ャ' || c == U'ュ' || c == U'ョ' || c == U'ゎ' || c == U'ー');
});

static const auto kIsKatakanaLetter = CodePointIs([](char32_t c) {
  return ublock_getCode(c) == UBLOCK_KATAKANA && c != U'・';
});

static const auto UnknownMatcher = [](std::int8_t* prev_category) {
  return AnyOf(
      // Numbers:
      //
      // Most numbers are handled via semiotics, so we don't need to match
      // any punctuation here.
      Plus(HasGeneralCategoryMask(U_GC_N_MASK)),

      // Katakana
      Seq(AllOf(kIsKatakanaLetter, kNotInvalidKatakanaStarter),
          Star(kIsKatakanaLetter)),

      // Latin script words with internal apostrophes.
      //
      // We don't care about trailing apostrophe (e.g. James'), as it doesn't
      // affect pronunciation.
      Seq(AllOf(HasScript(USCRIPT_LATIN), CaptureCategory(prev_category)),
          Star(Seq(Opt(Eq('\'')),
                   AllOf(HasScript(USCRIPT_LATIN),
                         NotUpperPrecededByLower(prev_category))))),

      // Emoji:
      subako_nlp::text_matchers::kMultiCodePointEmoji);
};

// Match a sequence of codepoints of the same script (or USCRIPT_INHERITED).
// NOTE: Only works for forward matching (not `MatchBefore`).
static const auto ForeignScriptSequenceForward =
    [](const absl::flat_hash_set<UScriptCode>& native_scripts,
       UScriptCode* seq_script, std::int8_t* prev_category) {
      return Seq(AllOf(CodePointIs([&, seq_script](char32_t c) {
                         UErrorCode err = UErrorCode::U_ZERO_ERROR;
                         *seq_script = uscript_getScript(c, &err);
                         return *seq_script != UScriptCode::USCRIPT_COMMON &&
                                *seq_script != UScriptCode::USCRIPT_INHERITED &&
                                !native_scripts.contains(*seq_script);
                       }),
                       CaptureCategory(prev_category)),
                 Plus(AllOf(CodePointIs([seq_script](char32_t c) {
                              UErrorCode err = UErrorCode::U_ZERO_ERROR;
                              const auto script = uscript_getScript(c, &err);
                              return script == UScriptCode::USCRIPT_INHERITED ||
                                     script == *seq_script;
                            }),
                            NotUpperPrecededByLower(prev_category))));
    };

}  // namespace

MatchResult MatchUnknown(const Text& text, int from) {
  static const auto* const kNativeScripts =
      new absl::flat_hash_set<UScriptCode>{{
          UScriptCode::USCRIPT_HAN,
          UScriptCode::USCRIPT_HIRAGANA,
          UScriptCode::USCRIPT_JAPANESE,
          UScriptCode::USCRIPT_KATAKANA,
          UScriptCode::USCRIPT_KATAKANA_OR_HIRAGANA,
      }};
  UScriptCode script;
  std::int8_t category;
  return MatchFrom(
      text, from,
      AnyOf(UnknownMatcher(&category),
            ForeignScriptSequenceForward(*kNativeScripts, &script, &category)));
}

bool IsLatticeBoundaryAllowed(char32_t cp1, char32_t cp2, UScriptCode script1,
                              UScriptCode script2, std::int8_t cat1,
                              std::int8_t cat2) {
  // If both have the same general category or both are letters,
  // we may not want to allow a boundary here.
  if (cat1 == cat2 || (((U_MASK(cat1) & U_GC_L_MASK) != 0) &&
                       ((U_MASK(cat2) & U_GC_L_MASK) != 0))) {
    if (script1 == script2 &&
        (cat1 == U_DECIMAL_DIGIT_NUMBER ||
         (script1 != UScriptCode::USCRIPT_INVALID_CODE &&
          script1 != UScriptCode::USCRIPT_COMMON &&
          script1 != UScriptCode::USCRIPT_INHERITED &&
          !mecari_util::IsNonSpaceSegmentedScript(script1) &&
          !mecari_util::IsLowerThenUpper(cat1, cat2))))
      return false;
  }

  // Don't split zero-width joined text (often used in Emoji, e.g.
  // 👱🏻‍♀️):
  constexpr char32_t kZeroWidthJoiner = U'\x200D';
  if (cp1 == kZeroWidthJoiner || cp2 == kZeroWidthJoiner) return false;

  // Avoid splitting various combined emoji. Spec:
  // http://www.unicode.org/reports/tr51/tr51-10.html
  if (mecari_util::IsCombiningMark(cp2) ||
      mecari_util::IsVariationSelector(cp2) ||
      mecari_util::IsEmojiModifier(cp2) || mecari_util::IsEmojiTag(cp2)) {
    return false;
  }

  return true;
}

}  // namespace japanese_lattice_populator_internal

bool IsJapaneseLatticeBoundaryAllowed(char32_t cp1, char32_t cp2) {
  UErrorCode err1 = UErrorCode::U_ZERO_ERROR;
  UErrorCode err2 = UErrorCode::U_ZERO_ERROR;
  const UScriptCode script1 = uscript_getScript(cp1, &err1);
  const UScriptCode script2 = uscript_getScript(cp2, &err2);
  return japanese_lattice_populator_internal::IsLatticeBoundaryAllowed(
             cp1, cp2, script1, script2, u_charType(cp1), u_charType(cp2)) &&
         IsJapaneseKanaBoundaryAllowed(cp1, cp2);
}

}  // namespace mecari
