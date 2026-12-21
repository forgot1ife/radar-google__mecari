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

#include "mecari/semiotic/japanese_number_verbalization.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

#include "absl/algorithm/container.h"
#include "absl/container/inlined_vector.h"
#include "absl/status/status.h"
#include "absl/status/status_builder.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/escaping.h"
#include "absl/strings/match.h"
#include "absl/strings/str_join.h"
#include "absl/strings/string_view.h"
#include "absl/types/span.h"
#include "mecari/japanese_pron_and_lex_accent.h"
#include "mecari/pron_type.h"
#include "mecari/semiotic/japanese_number_factorization.h"
#include "subako_nlp/unicode/utf8_decode.h"
#include "subako_nlp/unicode/utf8_encode.h"

namespace mecari {
namespace {

using ::subako_nlp::DecodeUtf8;
using ::subako_nlp::UnsafeEncodeUtf8;
using ::subako_nlp::UnsafeLastUtf8CodePointSlice;

constexpr PronAndLexAccent kHundred = {"ひゃく", 2, "百"};
constexpr PronAndLexAccent kThousand = {"せん", 1, "千"};
constexpr PronAndLexAccent kTenThousand = {"まん", 1, "万"};
constexpr PronAndLexAccent kHundredMillion = {"おく", 0, "億"};
constexpr PronAndLexAccent kTrillion = {"ちょー", 0, "兆"};
constexpr PronAndLexAccent kTrillionReading = {"ちょう", 0, "兆"};
constexpr PronAndLexAccent kTenQuadrillion = {"けー", 1, "京"};
constexpr PronAndLexAccent kTenQuadrillionReading = {"けい", 1, "京"};

static const std::array<PronAndLexAccent, 9> kHundreds = {{
    kHundred,
    {"にひゃく", 3, "二百"},
    {"さんびゃく", 1, "三百"},
    {"よんひゃく", 1, "四百"},
    {"ごひゃく", 3, "五百"},
    {"ろっぴゃく", 4, "六百"},
    {"ななひゃく", 2, "七百"},
    {"はっぴゃく", 4, "八百"},
    {"きゅーひゃく", 1, "九百"},
}};

static const std::array<PronAndLexAccent, 9> kHundredsReadings = {{
    kHundred,
    {"にひゃく", 3, "二百"},
    {"さんびゃく", 1, "三百"},
    {"よんひゃく", 1, "四百"},
    {"ごひゃく", 3, "五百"},
    {"ろっぴゃく", 4, "六百"},
    {"ななひゃく", 2, "七百"},
    {"はっぴゃく", 4, "八百"},
    {"きゅうひゃく", 1, "九百"},
}};

static const std::array<PronAndLexAccent, 9> kHundredsSokuon = {{
    {"ひゃっ", 2, "百"},
    {"にひゃっ", 2, "二百"},
    {"さんびゃっ", 1, "三百"},
    {"よんひゃっ", 1, "四百"},
    {"ごひゃっ", 3, "五百"},
    {"ろっぴゃっ", 4, "六百"},
    {"ななひゃっ", 2, "七百"},
    {"はっぴゃっ", 4, "八百"},
    {"きゅーひゃっ", 1, "九百"},
}};

static const std::array<PronAndLexAccent, 9> kHundredsSokuonReadings = {{
    {"ひゃっ", 2, "百"},
    {"にひゃっ", 2, "二百"},
    {"さんびゃっ", 1, "三百"},
    {"よんひゃっ", 1, "四百"},
    {"ごひゃっ", 3, "五百"},
    {"ろっぴゃっ", 4, "六百"},
    {"ななひゃっ", 2, "七百"},
    {"はっぴゃっ", 4, "八百"},
    {"きゅうひゃっ", 1, "九百"},
}};

static const std::array<PronAndLexAccent, 9> kThousands = {{
    {"いっせん", 3, "一千"},
    {"にせん", 2, "二千"},
    {"さんぜん", 3, "三千"},
    {"よんせん", 3, "四千"},
    {"ごせん", 2, "五千"},
    {"ろくせん", 3, "六千"},
    {"ななせん", 3, "七千"},
    {"はっせん", 3, "八千"},
    {"きゅーせん", 3, "九千"},
}};

static const std::array<PronAndLexAccent, 9> kThousandsReadings = {{
    {"いっせん", 3, "一千"},
    {"にせん", 2, "二千"},
    {"さんぜん", 3, "三千"},
    {"よんせん", 3, "四千"},
    {"ごせん", 2, "五千"},
    {"ろくせん", 3, "六千"},
    {"ななせん", 3, "七千"},
    {"はっせん", 3, "八千"},
    {"きゅうせん", 3, "九千"},
}};

static const std::array<PronAndLexAccent, 9> kTrillions = {{
    {"いっちょー", 0, "一兆"},
    {"にちょー", 1, "二兆"},
    {"さんちょー", 1, "三兆"},
    {"よんちょー", 1, "四兆"},
    {"ごちょー", 0, "五兆"},
    {"ろくちょー", 0, "六兆"},
    {"ななちょー", 2, "七兆"},
    {"はっちょー", 0, "八兆"},
    {"きゅーちょー", 0, "九兆"},
}};
static const std::array<PronAndLexAccent, 9> kTrillionsReadings = {{
    {"いっちょう", 0, "一兆"},
    {"にちょう", 1, "二兆"},
    {"さんちょう", 1, "三兆"},
    {"よんちょう", 1, "四兆"},
    {"ごちょう", 0, "五兆"},
    {"ろくちょう", 0, "六兆"},
    {"ななちょう", 2, "七兆"},
    {"はっちょう", 0, "八兆"},
    {"きゅうちょう", 0, "九兆"},
}};

static const std::array<PronAndLexAccent, 9> kTenQuadrillions = {{
    {"いっけー", 0, "一京"},
    {"にけー", 1, "二京"},
    {"さんけー", 1, "三京"},
    {"よんけー", 1, "四京"},
    {"ごけー", 0, "五京"},
    {"ろっけー", 0, "六京"},
    {"ななけー", 2, "七京"},
    {"はっけー", 0, "八京"},
    {"きゅーけー", 0, "九京"},
}};
static const std::array<PronAndLexAccent, 9> kTenQuadrillionsReadings = {{
    {"いっけい", 0, "一京"},
    {"にけい", 1, "二京"},
    {"さんけい", 1, "三京"},
    {"よんけい", 1, "四京"},
    {"ごけい", 0, "五京"},
    {"ろっけい", 0, "六京"},
    {"ななけい", 2, "七京"},
    {"はっけい", 0, "八京"},
    {"きゅうけい", 0, "九京"},
}};

constexpr absl::string_view kHundredKanji = kQuantityHundred;
constexpr absl::string_view kThousandKanji = kQuantityThousand;

static const std::array<PronAndLexAccent, 10> kDigitsShort = {{
    kZero,
    {"いち", 2, "一"},
    kTwoShort,
    {"さん", 0, "三"},
    {"よん", 1, "四"},
    kFiveShort,
    {"ろく", 2, "六"},
    {"なな", 1, "七"},
    {"はち", 2, "八"},
    {"きゅー", 1, "九"},
}};

static const std::array<PronAndLexAccent, 10> kDigitsShortReadings = {{
    kZero,
    {"いち", 2, "一"},
    kTwoShort,
    {"さん", 0, "三"},
    {"よん", 1, "四"},
    kFiveShort,
    {"ろく", 2, "六"},
    {"なな", 1, "七"},
    {"はち", 2, "八"},
    {"きゅう", 1, "九"},
}};

// Same as `kDigitsShort` but 2 and 5 vowels are lengthened.
// Used for digit-by-digit verbalization.
static const std::array<PronAndLexAccent, 10> kDigitsLong = {
    {kZero, kDigitsShort[1], kTwoLong, kDigitsShort[3], kDigitsShort[4],
     kFiveLong, kDigitsShort[6], kDigitsShort[7], kDigitsShort[8],
     kDigitsShort[9]}};

static const std::array<PronAndLexAccent, 10> kDigitsLongReadings = {
    {kZero, kDigitsShortReadings[1], kTwoLong, kDigitsShortReadings[3],
     kDigitsShortReadings[4], kFiveLong, kDigitsShortReadings[6],
     kDigitsShortReadings[7], kDigitsShortReadings[8],
     kDigitsShortReadings[9]}};

static const std::array<PronAndLexAccent, 10> kEngrishDigits = {{
    kZero,
    {"わん", 1, "ワン"},
    {"つー", 1, "ツー"},
    {"すりー", 2, "スリー"},
    {"ふぉー", 1, "フォー"},
    {"ふぁいぶ", 1, "ファイブ"},
    {"しっくす", 1, "シックス"},
    {"せぶん", 1, "セブン"},
    {"えいと", 1, "エイト"},
    {"ないん", 1, "ナイン"},
}};

std::optional<PronAndLexAccent> GetPowerPron(int power, PronType pron_type) {
  switch (power) {
    case 1:
      return pron_type != PronType::kReadings ? kTen : kTenReading;
    case 2:
      return kHundred;
    case 3:
      return kThousand;
    case 4:
      return kTenThousand;
    case 8:
      return kHundredMillion;
    case 12:
      return pron_type != PronType::kReadings ? kTrillion : kTrillionReading;
    case 16:
      return pron_type == PronType::kProns ? kTenQuadrillion
                                           : kTenQuadrillionReading;
    default:
      return std::nullopt;
  }
}

// Returns false if this digit produces empty verbalization.
bool VerbalizeFactor(
    DigitsSpan digits, std::size_t digit_i, int factor_index,
    int prev_nonzero_factor, int prev_nonzero_digit, PronType pron_type,
    absl::InlinedVector<PronAndLexAccent, kMaxCardinalDigits>* result) {
  const auto add_part = [&](PronAndLexAccent part) {
    result->emplace_back(part);
  };
  const int digit = digits[digit_i];
  const int factor = kDigitFactorization[factor_index];

  // Zero-skipping logic. Valid for Japanese and Korean but not Chinese.
  if (digit == 0 && (factor <= 3 || prev_nonzero_factor >= 4)) {
    return false;
  }

  // Special cases for 2, 3, 12, and 16 followed by the general case.
  if (factor == 2) {
    add_part(pron_type != PronType::kReadings ? kHundreds[digit - 1]
                                              : kHundredsReadings[digit - 1]);
  } else if (factor == 3) {
    // Verbalize 1 as いっせん if the next 3 digits are 0, except for standalone
    // 1000 (no higher non-zero digits and no higher 4-digit unit following).
    if (digit == 1 &&
        ((prev_nonzero_factor == -1 && digits.size() <= digit_i + 4) ||
         !(digits[digit_i + 1] == 0 && digits[digit_i + 2] == 0 &&
           digits[digit_i + 3] == 0))) {
      add_part(kThousand);  // Use せん instead of いっせん.
    } else {
      add_part(pron_type != PronType::kReadings
                   ? kThousands[digit - 1]
                   : kThousandsReadings[digit - 1]);
    }
  } else if (factor == 12) {
    if (digit == 0) {
      if (prev_nonzero_factor == 1) {
        constexpr PronAndLexAccent kTenTrillion = {"じゅっちょー", 0, "十兆"};
        constexpr PronAndLexAccent kTenTrillionReading = {"じゅっちょう", 0,
                                                          "十兆"};
        result->back() = pron_type != PronType::kReadings ? kTenTrillion
                                                          : kTenTrillionReading;
      } else {
        add_part(pron_type != PronType::kReadings ? kTrillion
                                                  : kTrillionReading);
      }
    } else {
      add_part(pron_type != PronType::kReadings
                   ? kTrillions[digit - 1]
                   : kTrillionsReadings[digit - 1]);
    }
  } else if (factor == 16) {
    if (digit == 0) {
      if (prev_nonzero_factor == 1) {
        constexpr PronAndLexAccent kTenKei = {"じゅっけー", 0, "十京"};
        constexpr PronAndLexAccent kTenKeiReading = {"じゅっけい", 0, "十京"};
        result->back() =
            pron_type == PronType::kProns ? kTenKei : kTenKeiReading;
      } else {
        if (prev_nonzero_factor == 2) {
          result->back() =
              pron_type != PronType::kReadings
                  ? kHundredsSokuon[prev_nonzero_digit - 1]
                  : kHundredsSokuonReadings[prev_nonzero_digit - 1];
        }
        add_part(pron_type == PronType::kProns ? kTenQuadrillion
                                               : kTenQuadrillionReading);
      }
    } else {
      add_part(pron_type == PronType::kProns
                   ? kTenQuadrillions[digit - 1]
                   : kTenQuadrillionsReadings[digit - 1]);
    }
  } else {
    if (digit != 0 &&
        !(digit == 1 && factor == 1 /* factor 2 already handled above */)) {
      add_part(pron_type == PronType::kProns ? kDigitsShort[digit]
                                             : kDigitsShortReadings[digit]);
    }
    if (factor != 0) add_part(*GetPowerPron(factor, pron_type));
  }
  return true;
}

// Multiplies a number by 10. As a result, `frac_part` may become empty.
void MultiplyBy10(Digits* int_part, Digits* frac_part) {
  if (frac_part->empty()) {
    if (!IsEmptyOrAllZero(*int_part)) int_part->push_back(0);
  } else {
    if (!(IsEmptyOrAllZero(*int_part) && frac_part->front() == 0))
      int_part->push_back(frac_part->front());
    frac_part->erase(frac_part->begin());
  }
}

void MultiplyBy100(Digits* int_part, Digits* frac_part) {
  MultiplyBy10(int_part, frac_part);
  MultiplyBy10(int_part, frac_part);
}

void MultiplyBy1000(Digits* int_part, Digits* frac_part) {
  MultiplyBy100(int_part, frac_part);
  MultiplyBy10(int_part, frac_part);
}

// Returns the number of zeroes in the decimal representation of quantity.
// Fails if quantity is not a power of 10 represented as kanji.
absl::StatusOr<unsigned int> QuantityLog10(absl::string_view quantity) {
  unsigned int total_power = 0;
  int prev_power = -1;
  absl::string_view remaining = quantity;
  while (!remaining.empty()) {
    std::size_t code_point_len;
    const char32_t code_point = DecodeUtf8(remaining, &code_point_len);
    remaining.remove_prefix(code_point_len);
    int power = ToKanjiPower(code_point);
    if (power == -1 || power <= prev_power) {
      return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
             << "Invalid quantity: " << absl::Utf8SafeCEscape(quantity);
    }
    prev_power = power;
    total_power += power;
  }
  return total_power;
}

absl::Status MultiplyByQuantity(absl::string_view quantity, Digits* digits) {
  if (IsEmptyOrAllZero(*digits)) {
    if (digits->empty()) digits->push_back(0);
    return absl::OkStatus();
  }
  ABSL_ASSIGN_OR_RETURN(const auto power_of_10, QuantityLog10(quantity));
  digits->resize(digits->size() + power_of_10, 0);
  return absl::OkStatus();
}

// Process some quantities to better fit East Asian number factorization.
void NormalizeQuantity(Digits* int_part, Digits* frac_part,
                       absl::string_view* quantity) {
  if (*quantity == "百万") {  // 10^6 => 10^4
    MultiplyBy100(int_part, frac_part);
    *quantity = "万";
  } else if (*quantity == "千万") {  // 10^7 => 10^4
    MultiplyBy1000(int_part, frac_part);
    *quantity = "万";
  } else if (*quantity == "十億") {  // 10^9 => 10^8
    MultiplyBy10(int_part, frac_part);
    *quantity = "億";
  } else {
    return;
  }
  if (IsEmptyOrAllZero(*int_part)) *int_part = {0};
  if (IsEmptyOrAllZero(*frac_part)) *frac_part = {};
}

}  // namespace

bool IsEmptyOrAllZero(DigitsSpan digits) {
  return absl::c_all_of(digits, [](std::uint_fast8_t d) { return d == 0; });
}

DigitsSpan RemoveZeroesTail(DigitsSpan digits) {
  while (digits.size() > 1 && digits.back() == 0) digits.remove_suffix(1);
  return digits;
}

DigitsSpan RemoveLeadingZeroes(DigitsSpan digits) {
  while (digits.size() > 1 && digits.front() == 0) digits.remove_prefix(1);
  return digits;
}

PronAndLexAccent GetNativeDigitPron(int digit, PronType pron_type) {
  return pron_type != PronType::kReadings ? kDigitsShort[digit]
                                          : kDigitsShortReadings[digit];
}

PronAndLexAccent GetNativeDigitPronLong(int digit, PronType pron_type) {
  return pron_type != PronType::kReadings ? kDigitsLong[digit]
                                          : kDigitsLongReadings[digit];
}

PronAndLexAccent GetEnglishDigitPron(int digit) {
  return kEngrishDigits[digit];
}

absl::StatusOr<absl::InlinedVector<PronAndLexAccent, kMaxCardinalDigits>>
VerbalizeCardinalFromDigits(DigitsSpan digits, bool zero_rei,
                            PronType pron_type) {
  if (digits.size() > kMaxCardinalDigits) {
    return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
           << "Number too big (more than " << kMaxCardinalDigits
           << " digits): " << absl::StrJoin(digits, "");
  }
  return UnsafeVerbalizeCardinalFromDigits(digits, zero_rei, pron_type);
}

absl::InlinedVector<PronAndLexAccent, kMaxCardinalDigits>
UnsafeVerbalizeCardinalFromDigits(DigitsSpan digits, bool zero_rei,
                                  PronType pron_type) {
  absl::InlinedVector<PronAndLexAccent, kMaxCardinalDigits> result;
  if (digits.size() == 1 && digits[0] == 0) {
    result.emplace_back(
        zero_rei ? (pron_type == PronType::kProns ? kZeroRei : kZeroReiReading)
                 : kZero);
    return result;
  }
  int factor_index = kMaxCardinalDigits - digits.size();
  int prev_factor = -1;
  int prev_digit = -1;
  for (std::size_t i = 0; i < digits.size(); ++i) {
    if (VerbalizeFactor(digits, i, factor_index++, prev_factor, prev_digit,
                        pron_type, &result)) {
      prev_factor = kDigitFactorization[factor_index - 1];
      prev_digit = digits[i];
    }
  }
  return result;
}

absl::StatusOr<Digits> ParseArabicCardinal(absl::string_view input) {
  Digits digits;
  if (input.empty()) {
    return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
           << "Empty input";
  }
  absl::string_view remaining = input;
  std::size_t code_point_len;
  {
    const char32_t first = DecodeUtf8(remaining, &code_point_len);
    remaining.remove_prefix(code_point_len);

    const int digit = ToArabicDigit(first);
    if (digit == 0 && !remaining.empty()) {
      return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
             << "Number starts with 0: " << input;
    }
    if (digit == -1) {
      return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
             << "Number does not start with a digit: " << input;
    }
    digits.push_back(digit);
  }
  while (!remaining.empty()) {
    const char32_t code_point = DecodeUtf8(remaining, &code_point_len);
    remaining.remove_prefix(code_point_len);

    if (IsDigitGroupSeparator(code_point)) continue;
    const int digit = ToArabicDigit(code_point);
    if (digit == -1) {
      return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
             << "Unexpected [" << UnsafeEncodeUtf8(code_point)
             << "] in: " << input;
    }
    if (digits.size() == kMaxCardinalDigits) {
      return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
             << "Number too big (more than " << kMaxCardinalDigits
             << " digits): " << input;
    }
    digits.push_back(digit);
  }
  return digits;
}

absl::StatusOr<absl::InlinedVector<PronAndLexAccent, kMaxCardinalDigits>>
VerbalizeArabicCardinal(absl::string_view input, PronType pron_type) {
  ABSL_ASSIGN_OR_RETURN(const auto digits, ParseArabicCardinal(input));
  return UnsafeVerbalizeCardinalFromDigits(digits, /*zero_rei=*/false,
                                           pron_type);
}

absl::StatusOr<Digits> ParseMixedKanjiCardinal(absl::string_view input) {
  if (input.empty()) return absl::InvalidArgumentError("Empty input");
  std::size_t code_point_len;
  const char32_t first = DecodeUtf8(input, &code_point_len);

  Digits digits;
  if (ToDigitArabicOrKanji(first) == 0) {
    if (code_point_len != input.size()) {
      return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
             << "Number starts with 0: " << input;
    }
    digits.push_back(0);
    return digits;
  }

  std::size_t factor_index = kMaxCardinalDigits;
  absl::string_view remaining = input;
  int kanji_power = -1;
  while (!remaining.empty()) {
    const char32_t code_point =
        DecodeUtf8(UnsafeLastUtf8CodePointSlice(remaining), &code_point_len);
    remaining.remove_suffix(code_point_len);

    if (IsDigitGroupSeparator(code_point)) continue;
    const int digit = ToDigitArabicOrKanji(code_point);
    if (digit != -1) {
      if (kanji_power != -1) {
        digits.back() = digit;
        kanji_power = -1;
      } else {
        if (factor_index == 0) {
          return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
                 << "Number too big for cardinal verbalization: " << input;
        }
        digits.push_back(digit);
        --factor_index;
      }
    } else {
      const int prev_kanji_power = kanji_power;
      kanji_power = ToKanjiPower(code_point);
      if (kanji_power == -1) {
        return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
               << "Unsupported code point [" << UnsafeEncodeUtf8(code_point)
               << "] in " << input;
      }
      if (prev_kanji_power != -1 && prev_kanji_power < 4) {
        digits.back() = 1;
      }

      bool power_allowed = false;
      for (int i = factor_index; i > 0; --i) {
        digits.push_back(0);
        --factor_index;
        if (kDigitFactorization[i - 1] == kanji_power) {
          power_allowed = true;
          break;
        }
      }
      if (!power_allowed) {
        return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
               << "Power " << kanji_power << "(" << UnsafeEncodeUtf8(code_point)
               << ") in invalid position: " << input;
      }
    }
  }

  if (kanji_power > 3) {
    return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
           << "A number cannot start with a kanji power >3: " << input;
  }
  if (digits.empty()) {
    return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
           << "Empty number: [" << input << "]";
  }

  absl::c_reverse(digits);
  if (digits[0] == 0) digits[0] = 1;
  return digits;
}

absl::StatusOr<absl::InlinedVector<PronAndLexAccent, kMaxCardinalDigits>>
VerbalizeMixedKanjiCardinal(absl::string_view input, PronType pron_type) {
  ABSL_ASSIGN_OR_RETURN(const auto digits, ParseMixedKanjiCardinal(input));
  return UnsafeVerbalizeCardinalFromDigits(digits, /*zero_rei=*/false,
                                           pron_type);
}

absl::StatusOr<absl::InlinedVector<PronAndLexAccent, kMaxCardinalDigits>>
VerbalizeArabicDecimal(absl::string_view number, absl::string_view quantity,
                       bool omit_nil_frac_part,
                       bool omit_trailing_frac_part_zeroes,
                       PronType pron_type) {
  std::size_t dot_pos = number.find('.');
  constexpr std::size_t kDotSize = 1;
  if (dot_pos == absl::string_view::npos ||
      dot_pos == number.size() - kDotSize) {
    return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
           << "Decimal is missing fractional part: " << number;
  }
  return VerbalizeArabicDecimal(
      number.substr(0, dot_pos), number.substr(dot_pos + kDotSize), quantity,
      omit_nil_frac_part, omit_trailing_frac_part_zeroes, pron_type);
}

absl::StatusOr<absl::InlinedVector<PronAndLexAccent, kMaxCardinalDigits>>
VerbalizeMixedKanjiDecimal(absl::string_view number, absl::string_view quantity,
                           bool omit_nil_frac_part,
                           bool omit_trailing_frac_part_zeroes,
                           PronType pron_type) {
  std::size_t dot_pos = number.find('.');
  std::size_t dot_size = 1;
  if (dot_pos == absl::string_view::npos) {
    dot_pos = number.find("・");
    dot_size = 3;
  }
  if (dot_pos == absl::string_view::npos ||
      dot_pos == number.size() - dot_size) {
    return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
           << "Decimal is missing fractional part: " << number;
  }
  return VerbalizeMixedKanjiDecimal(
      number.substr(0, dot_pos), number.substr(dot_pos + dot_size), quantity,
      omit_nil_frac_part, omit_trailing_frac_part_zeroes, pron_type);
}

absl::StatusOr<absl::InlinedVector<PronAndLexAccent, kMaxCardinalDigits>>
VerbalizeMixedKanjiDecimal(absl::string_view int_part,
                           absl::string_view frac_part,
                           absl::string_view quantity, bool omit_nil_frac_part,
                           bool omit_trailing_frac_part_zeroes,
                           PronType pron_type) {
  ABSL_ASSIGN_OR_RETURN(const auto int_digits,
                        ParseMixedKanjiCardinal(int_part));
  ABSL_ASSIGN_OR_RETURN(
      const auto frac_digits,
      ParseDecimalFractionalPart(frac_part, ToDigitArabicOrKanji));
  return VerbalizeDecimalFromDigits(int_digits, frac_digits, quantity,
                                    omit_nil_frac_part,
                                    omit_trailing_frac_part_zeroes, pron_type);
}

absl::StatusOr<absl::InlinedVector<PronAndLexAccent, kMaxCardinalDigits>>
VerbalizeArabicDecimal(absl::string_view int_part, absl::string_view frac_part,
                       absl::string_view quantity, bool omit_nil_frac_part,
                       bool omit_trailing_frac_part_zeroes,
                       PronType pron_type) {
  ABSL_ASSIGN_OR_RETURN(auto int_digits, ParseArabicCardinal(int_part));
  ABSL_ASSIGN_OR_RETURN(auto frac_digits,
                        ParseDecimalFractionalPart(frac_part, ToArabicDigit));
  return VerbalizeDecimalFromDigits(
      std::move(int_digits), std::move(frac_digits), quantity,
      omit_nil_frac_part, omit_trailing_frac_part_zeroes, pron_type);
}

absl::StatusOr<absl::InlinedVector<PronAndLexAccent, kMaxCardinalDigits>>
VerbalizeDecimalFromDigits(DigitsSpan int_part_view, DigitsSpan frac_part_view,
                           absl::string_view quantity, bool omit_nil_frac_part,
                           bool omit_trailing_frac_part_zeroes,
                           PronType pron_type) {
  Digits int_part{int_part_view.begin(), int_part_view.end()};
  Digits frac_part{frac_part_view.begin(), frac_part_view.end()};
  NormalizeQuantity(&int_part, &frac_part, &quantity);
  absl::InlinedVector<PronAndLexAccent, kMaxCardinalDigits> result;

  const bool has_frac_digits =
      omit_nil_frac_part ? !IsEmptyOrAllZero(frac_part) : !frac_part.empty();
  if (!has_frac_digits) {
    if (!quantity.empty())
      ABSL_RETURN_IF_ERROR(MultiplyByQuantity(quantity, &int_part));
    return VerbalizeCardinalFromDigits(int_part, /*zero_rei=*/false, pron_type);
  }

  const bool use_zero_rei = IsEmptyOrAllZero(int_part);
  if (use_zero_rei) {
    result.push_back(pron_type == PronType::kProns ? kZeroRei
                                                   : kZeroReiReading);
  } else {
    ABSL_ASSIGN_OR_RETURN(result, VerbalizeCardinalFromDigits(
                                      int_part, /*zero_rei=*/false, pron_type));
    auto& last = result.back();
    // Apply 10 and 1/8 sandhi, and 2/5 elongation before the dot.
    if (last.pron == "いち") {
      last.pron = "いっ";
    } else if (last.pron == "はち") {
      last.pron = "はっ";
    } else if (last.pron == (pron_type != PronType::kReadings
                                 ? kTen.pron
                                 : kTenReading.pron)) {
      last.pron = "じゅっ";
    } else if (last.pron == "に") {
      last = kTwoLong;
    } else if (last.pron == "ご") {
      last = kFiveLong;
    }
  }

  result.push_back(kDotTenPron);

  const auto digits = omit_trailing_frac_part_zeroes
                          ? RemoveZeroesTail(frac_part)
                          : absl::MakeConstSpan(frac_part);

  result.reserve(result.size() + frac_part.size());
  for (const auto digit : digits) {
    if (digit == 0 && use_zero_rei) {
      result.push_back(pron_type == PronType::kProns ? kZeroRei
                                                     : kZeroReiReading);
    } else {
      result.push_back(pron_type == PronType::kProns
                           ? kDigitsLong[digit]
                           : kDigitsLongReadings[digit]);
    }
  }

  // Use short digit pron in the fractional part if there is only one digit.
  if (digits.size() == 1 && digits[0] != 0) {
    result.back() = pron_type == PronType::kProns
                        ? kDigitsShort[digits[0]]
                        : kDigitsShortReadings[digits[0]];
  }
  const auto last_digit = digits.empty() ? 0 : digits.back();

  if (!quantity.empty()) {
    // Sandhi between last fractional digit and the quantity:
    if (last_digit == 2 || last_digit == 5) {
      result.back() = pron_type == PronType::kProns
                          ? kDigitsShort[last_digit]
                          : kDigitsShortReadings[last_digit];
    } else if (absl::StartsWith(quantity, kHundredKanji) &&
               (last_digit == 3 || last_digit == 6 || last_digit == 8)) {
      result.back() = pron_type == PronType::kProns
                          ? kHundreds[last_digit - 1]
                          : kHundredsReadings[last_digit - 1];
      quantity.remove_prefix(kHundredKanji.size());
    } else if (absl::StartsWith(quantity, kThousandKanji)) {
      if (last_digit == 0) {
        result.back() = kZero;
      } else if (last_digit == 1) {
        result.back() = kThousands[0];
        quantity.remove_prefix(kThousandKanji.size());
      } else if (last_digit == 3 || last_digit == 8) {
        result.back() = pron_type == PronType::kProns
                            ? kThousands[last_digit - 1]
                            : kThousandsReadings[last_digit - 1];
        quantity.remove_prefix(kThousandKanji.size());
      }
    }
    while (!quantity.empty()) {
      std::size_t code_point_len;
      const char32_t code_point = DecodeUtf8(quantity, &code_point_len);
      const int power = ToKanjiPower(code_point);
      if (power == -1) {
        return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
               << "Not a decimal quantity kanji: "
               << quantity.substr(0, code_point_len);
      }
      result.push_back(*GetPowerPron(power, pron_type));
      quantity.remove_prefix(code_point_len);
    }
  }
  return result;
}

absl::StatusOr<absl::InlinedVector<PronAndLexAccent, kMaxCardinalDigits>>
VerbalizeCardinal(std::uint32_t num, PronType pron_type) {
  Digits digits;
  do {
    digits.push_back(num % 10);
  } while (num /= 10);
  absl::c_reverse(digits);
  return VerbalizeCardinalFromDigits(digits, /*zero_rei=*/false, pron_type);
}

}  // namespace mecari
