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

#include <string>
#include <vector>

#include "absl/log/check.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/string_view.h"
#include "gloop/util/task/status_matchers.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "mecari/text.h"
#include "protobuf-matchers/protocol-buffer-matchers.h"

namespace mecari {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

class JapaneseNumericSpansTest : public ::testing::Test {
 protected:
  JapaneseNumericSpansTest() = default;

  std::vector<std::string> NumericSpans(
      absl::string_view input,
      KanjiNumbersMode kanji_numbers_mode = KanjiNumbersMode::kAll) {
    CHECK_OK(text_.Set(input));
    const auto text_slice = TextSlice{text_};
    const auto spans = FindNumericSpans(text_slice, kanji_numbers_mode);
    std::vector<std::string> result;
    result.reserve(spans.size());
    for (const auto& span : spans) {
      result.emplace_back(span.DebugString(text_slice));
    }
    text_.clear();
    return result;
  }

 private:
  Text text_;
};

TEST_F(JapaneseNumericSpansTest, TestEmpty) {
  EXPECT_THAT(NumericSpans(""), IsEmpty());
  EXPECT_THAT(NumericSpans(" "), IsEmpty());
  EXPECT_THAT(NumericSpans("Hello"), IsEmpty());
}

TEST_F(JapaneseNumericSpansTest, TestArabicCardinals) {
  EXPECT_THAT(NumericSpans("0"), ElementsAre("[0] 0"));
  EXPECT_THAT(NumericSpans("1"), ElementsAre("[1] 1"));
  EXPECT_THAT(NumericSpans("10"), ElementsAre("[10] 10"));
  EXPECT_THAT(NumericSpans("10,100"),
              ElementsAre("[10,100] 10100 group_separator=[,]"));
}

TEST_F(JapaneseNumericSpansTest, TestArabicCardinalsWithContext) {
  EXPECT_THAT(NumericSpans("H1B"), ElementsAre("[1] 1"));
}

TEST_F(JapaneseNumericSpansTest, TestNotArabicCardinalWithGroupSeparators) {
  EXPECT_THAT(NumericSpans("1,10,100"),
              ElementsAre("[1] 1", "[10] 10", "[100] 100"));
  EXPECT_THAT(NumericSpans("1,10,100."),
              ElementsAre("[1] 1", "[10] 10", "[100] 100"));
}

TEST_F(JapaneseNumericSpansTest, TestArabicDecimals) {
  EXPECT_THAT(NumericSpans("1.2"),
              ElementsAre("[1] 1 is_decimal_int", "[2] 2 is_decimal_frac"));
  EXPECT_THAT(NumericSpans("1.2."),
              ElementsAre("[1] 1 is_decimal_int", "[2] 2 is_decimal_frac"));
  EXPECT_THAT(NumericSpans("1.2.3"), ElementsAre("[1] 1", "[2] 2", "[3] 3"));
  EXPECT_THAT(NumericSpans("0.05"),
              ElementsAre("[0] 0 is_decimal_int", "[05] 05 is_decimal_frac"));
}

TEST_F(JapaneseNumericSpansTest, TestArabicDecimalFollowedByKanjiDigit) {
  EXPECT_THAT(NumericSpans("18.01二"),
              ElementsAre("[18] 18 is_decimal_int", "[01] 01 is_decimal_frac",
                          "[二] 2 has_kanji_digit"));
}

TEST_F(JapaneseNumericSpansTest,
       TestArabicDecimalWithMiddleDotFollowedByPercent) {
  EXPECT_THAT(NumericSpans("10・2%"),
              ElementsAre("[10] 10 is_decimal_int", "[2] 2 is_decimal_frac"));
}

TEST_F(JapaneseNumericSpansTest, TestCommaSpaceListOfCardinals) {
  EXPECT_THAT(NumericSpans("2, 2000"), ElementsAre("[2] 2", " [2000] 2000"));
}

TEST_F(JapaneseNumericSpansTest, TestListOfCardinalsAndDecimals) {
  EXPECT_THAT(NumericSpans("1,10,100.5"),
              ElementsAre("[1] 1", "[10] 10", "[100] 100 is_decimal_int",
                          "[5] 5 is_decimal_frac"));
}

TEST_F(JapaneseNumericSpansTest, TestListOfArabicDecimals) {
  EXPECT_THAT(NumericSpans("1.2,100.5"),
              ElementsAre("[1] 1 is_decimal_int", "[2] 2 is_decimal_frac",
                          "[100] 100 is_decimal_int", "[5] 5 is_decimal_frac"));
}

TEST_F(JapaneseNumericSpansTest, TestDecimal) {
  EXPECT_THAT(NumericSpans("2.05"),
              ElementsAre("[2] 2 is_decimal_int", "[05] 05 is_decimal_frac"));
}

TEST_F(JapaneseNumericSpansTest, TestDecimalWithQuantity) {
  EXPECT_THAT(NumericSpans("2.5万"),
              ElementsAre("[2] 2 is_decimal_int",
                          "[5万] 5 has_kanji_power is_decimal_frac(万)"));
  EXPECT_THAT(NumericSpans("2.05万"),
              ElementsAre("[2] 2 is_decimal_int",
                          "[05万] 05 has_kanji_power is_decimal_frac(万)"));
}

TEST_F(JapaneseNumericSpansTest, TestDecimalFollowedByInteger) {
  EXPECT_THAT(NumericSpans("2.5 3000"),
              ElementsAre("[2] 2 is_decimal_int", "[5] 5 is_decimal_frac",
                          " [3000] 3000"));
  EXPECT_THAT(NumericSpans("2.5 3,000"),
              ElementsAre("[2] 2 is_decimal_int", "[5] 5 is_decimal_frac",
                          " [3,000] 3000 group_separator=[,]"));
}

TEST_F(JapaneseNumericSpansTest, TestNotArabicDecimals) {
  EXPECT_THAT(NumericSpans("1.2.3"), ElementsAre("[1] 1", "[2] 2", "[3] 3"));
  EXPECT_THAT(NumericSpans(".1.2"), ElementsAre("[1] 1", "[2] 2"));
  EXPECT_THAT(NumericSpans("00.05"), ElementsAre("[00] 00", "[05] 05"));
}

TEST_F(JapaneseNumericSpansTest, TestMixedKanjiCardinalsWithoutGroupSeparator) {
  EXPECT_THAT(NumericSpans("一"), ElementsAre("[一] 1 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("二"), ElementsAre("[二] 2 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("三"), ElementsAre("[三] 3 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("四"), ElementsAre("[四] 4 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("五"), ElementsAre("[五] 5 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("六"), ElementsAre("[六] 6 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("七"), ElementsAre("[七] 7 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("八"), ElementsAre("[八] 8 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("九"), ElementsAre("[九] 9 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("十"), ElementsAre("[十] 10 has_kanji_power"));
  EXPECT_THAT(NumericSpans("十五"),
              ElementsAre("[十五] 15 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("二十"),
              ElementsAre("[二十] 20 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("二十一"),
              ElementsAre("[二十一] 21 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("二十九"),
              ElementsAre("[二十九] 29 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("三十"),
              ElementsAre("[三十] 30 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("三十六"),
              ElementsAre("[三十六] 36 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("四十"),
              ElementsAre("[四十] 40 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("四十八"),
              ElementsAre("[四十八] 48 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("五十"),
              ElementsAre("[五十] 50 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("五十一"),
              ElementsAre("[五十一] 51 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("六十"),
              ElementsAre("[六十] 60 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("六十七"),
              ElementsAre("[六十七] 67 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("七十"),
              ElementsAre("[七十] 70 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("七十三"),
              ElementsAre("[七十三] 73 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("八十"),
              ElementsAre("[八十] 80 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("八十二"),
              ElementsAre("[八十二] 82 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("九十"),
              ElementsAre("[九十] 90 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("九十四"),
              ElementsAre("[九十四] 94 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("百"), ElementsAre("[百] 100 has_kanji_power"));
  EXPECT_THAT(NumericSpans("百三"),
              ElementsAre("[百三] 103 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("百二十七"),
              ElementsAre("[百二十七] 127 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("二百"),
              ElementsAre("[二百] 200 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("二百四十"),
              ElementsAre("[二百四十] 240 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("二百八十九"),
              ElementsAre("[二百八十九] 289 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("五百"),
              ElementsAre("[五百] 500 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("千"), ElementsAre("[千] 1000 has_kanji_power"));
  EXPECT_THAT(NumericSpans("一千"),
              ElementsAre("[一千] 1000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("二千"),
              ElementsAre("[二千] 2000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("一万"),
              ElementsAre("[一万] 10000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("二万"),
              ElementsAre("[二万] 20000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(
      NumericSpans("一万五百五"),
      ElementsAre("[一万五百五] 10505 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(
      NumericSpans("二万千二十四"),
      ElementsAre("[二万千二十四] 21024 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(
      NumericSpans("二万一千二十四"),
      ElementsAre("[二万一千二十四] 21024 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("十万"),
              ElementsAre("[十万] 100000 has_kanji_power"));
  EXPECT_THAT(NumericSpans("二十万"),
              ElementsAre("[二十万] 200000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("十億"),
              ElementsAre("[十億] 1000000000 has_kanji_power"));
  EXPECT_THAT(
      NumericSpans("七千二百万"),
      ElementsAre("[七千二百万] 72000000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(
      NumericSpans("十億一千万千"),
      ElementsAre("[十億一千万千] 1010001000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(
      NumericSpans("十億一千万一千"),
      ElementsAre(
          "[十億一千万一千] 1010001000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(
      NumericSpans("一兆"),
      ElementsAre("[一兆] 1000000000000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("壱万"),
              ElementsAre("[壱万] 10000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("弐万"),
              ElementsAre("[弐万] 20000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("参万"),
              ElementsAre("[参万] 30000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("拾万"),
              ElementsAre("[拾万] 100000 has_kanji_power"));
  EXPECT_THAT(NumericSpans("弐拾万"),
              ElementsAre("[弐拾万] 200000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("参拾万"),
              ElementsAre("[参拾万] 300000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("壱万"),
              ElementsAre("[壱万] 10000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("弐万"),
              ElementsAre("[弐万] 20000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("参万"),
              ElementsAre("[参万] 30000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("拾万"),
              ElementsAre("[拾万] 100000 has_kanji_power"));
  EXPECT_THAT(NumericSpans("弐拾万"),
              ElementsAre("[弐拾万] 200000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("参拾万"),
              ElementsAre("[参拾万] 300000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("1万"), ElementsAre("[1万] 10000 has_kanji_power"));
  EXPECT_THAT(NumericSpans("2万"), ElementsAre("[2万] 20000 has_kanji_power"));
  EXPECT_THAT(NumericSpans("1万505"),
              ElementsAre("[1万505] 10505 has_kanji_power"));
  EXPECT_THAT(NumericSpans("2万1024"),
              ElementsAre("[2万1024] 21024 has_kanji_power"));
  EXPECT_THAT(NumericSpans("10億"),
              ElementsAre("[10億] 1000000000 has_kanji_power"));
  EXPECT_THAT(NumericSpans("100億"),
              ElementsAre("[100億] 10000000000 has_kanji_power"));
  EXPECT_THAT(NumericSpans("10億1000万1000"),
              ElementsAre("[10億1000万1000] 1010001000 has_kanji_power"));
  EXPECT_THAT(NumericSpans("百十九"),
              ElementsAre("[百十九] 119 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("10000000000000000"),
              ElementsAre("[10000000000000000] 10000000000000000"));
}

TEST_F(JapaneseNumericSpansTest, TestKei) {
  // The Kei power (京) is also a character frequently used in normal words.
  // Thus, the kei span must be optional.
  EXPECT_THAT(NumericSpans("1京"),
              ElementsAre("[1] 1", "[1京] 10000000000000000 has_kanji_power"));
  EXPECT_THAT(NumericSpans("〒606-8321京都"),
              ElementsAre("[606] 606", "[8321] 8321",
                          "[8321京] 83210000000000000000 has_kanji_power"));
}

TEST_F(JapaneseNumericSpansTest, TestMixedKanjiCardinalsWithGroupSeparator) {
  EXPECT_THAT(
      NumericSpans("一、〇〇〇"),
      ElementsAre("[一、〇〇〇] 1000 group_separator=[、] has_kanji_digit"));
}

TEST_F(JapaneseNumericSpansTest, TestFraction) {
  EXPECT_THAT(NumericSpans("1,200/2"),
              ElementsAre("[1,200] 1200 group_separator=[,]", "[2] 2"));
}

TEST_F(JapaneseNumericSpansTest, TestNotKanjiCardinals) {
  EXPECT_THAT(NumericSpans("万"), IsEmpty());
  EXPECT_THAT(NumericSpans("兆"), IsEmpty());
  EXPECT_THAT(NumericSpans("億"), IsEmpty());
  EXPECT_THAT(NumericSpans("京"), IsEmpty());
  EXPECT_THAT(NumericSpans("七千二百万万万"), IsEmpty());
}

TEST_F(JapaneseNumericSpansTest,
       TestNotMixedKanjiCardinals_ArabicAfterKanjiDigit) {
  EXPECT_THAT(NumericSpans("三1"),
              ElementsAre("[三] 3 has_kanji_digit", "[1] 1"));
  EXPECT_THAT(NumericSpans("三、100"),
              ElementsAre("[三] 3 has_kanji_digit", "[100] 100"));
}

TEST_F(JapaneseNumericSpansTest, TestSpaceSeparatedDigitGroups) {
  EXPECT_THAT(
      NumericSpans("1 000"),
      ElementsAre("[1] 1", "[1 000] 1000 group_separator=[ ]", " [000] 000"));
  EXPECT_THAT(NumericSpans("1.2 000"),
              ElementsAre("[1] 1 is_decimal_int", "[2] 2 is_decimal_frac",
                          " [000] 000"));
}

TEST_F(JapaneseNumericSpansTest, TestCommaSeparatedNonDigitGroup) {
  EXPECT_THAT(NumericSpans("成りあがり、235、257頁"),
              ElementsAre("[235] 235", "[257] 257"));
}

TEST_F(JapaneseNumericSpansTest, TestAmbiguousConsecutiveDifferentSeparators) {
  EXPECT_THAT(
      NumericSpans("10:20、2018"),
      ElementsAre("[10] 10", "[20] 20",
                  "[20、2018] 202018 group_separator=[、]", "[2018] 2018"));
}

TEST_F(JapaneseNumericSpansTest, TestConsecutiveDashDigitSeparators) {
  // We do not want "5001、650" here to be parsed as grouped because
  // it is surrounded by \d- ... -\d.
  EXPECT_THAT(NumericSpans("650-1234-5001、650-1234-5002"),
              ElementsAre("[650] 650", "[1234] 1234", "[5001] 5001",
                          "[650] 650", "[1234] 1234", "[5002] 5002"));
}

TEST_F(JapaneseNumericSpansTest, TestDecimalWithGroupSeparator) {
  EXPECT_THAT(NumericSpans("123,456.78"),
              ElementsAre("[123,456] 123456 group_separator=[,] is_decimal_int",
                          "[78] 78 is_decimal_frac"));
  EXPECT_THAT(NumericSpans("1,2345.78"),
              ElementsAre("[1,2345] 12345 group_separator=[,] is_decimal_int",
                          "[78] 78 is_decimal_frac"));
}

TEST_F(JapaneseNumericSpansTest, TestSpanDoesNotStartAtDecimalFraction) {
  // [8 104] should not be considered a valid span here.
  EXPECT_THAT(
      NumericSpans("1 99.8 104.3"),
      ElementsAre("[1] 1", " [99] 99 is_decimal_int", "[8] 8 is_decimal_frac",
                  " [104] 104 is_decimal_int", "[3] 3 is_decimal_frac"));

  // [8 100] should not be considered a valid span here.
  EXPECT_THAT(NumericSpans("1 99.8 100"),
              ElementsAre("[1] 1", " [99] 99 is_decimal_int",
                          "[8] 8 is_decimal_frac", " [100] 100"));
}

TEST_F(JapaneseNumericSpansTest, TestNonCardinalKanjiFollowedByArabicCardinal) {
  // 千万億 is a sequence of kanji used in numbers but it is not a valid number.
  EXPECT_THAT(NumericSpans("千万億1885"), ElementsAre("[1885] 1885"));
  EXPECT_THAT(NumericSpans("千万億1885、0000"),
              ElementsAre("[1885、0000] 18850000 group_separator=[、]"));

  // Here we fail to detect 万 as the decimal quantity but that's OK.
  EXPECT_THAT(
      NumericSpans("千万億2.05万"),
      ElementsAre("[2] 2 is_decimal_int",
                  // Ideally: "[05万] 05 has_kanji_power is_decimal_frac(万)"
                  "[05] 05 is_decimal_frac"));
}

TEST_F(JapaneseNumericSpansTest, TestMixedArabicKanjiDecimal) {
  EXPECT_THAT(NumericSpans("700万 160 620.00000"),
              ElementsAre("[700万] 7000000 has_kanji_power", " [160] 160",
                          " [620] 620 is_decimal_int",
                          "[00000] 00000 is_decimal_frac"));
}

TEST_F(JapaneseNumericSpansTest, TestDecimalOku) {
  EXPECT_THAT(NumericSpans("1.05億米ドル"),
              ElementsAre("[1] 1 is_decimal_int",
                          "[05億] 05 has_kanji_power is_decimal_frac(億)"));
  EXPECT_THAT(NumericSpans("1.25億米ドル"),
              ElementsAre("[1] 1 is_decimal_int",
                          "[25億] 25 has_kanji_power is_decimal_frac(億)"));
}

TEST_F(JapaneseNumericSpansTest, TestKanjiNumbersModeNone) {
  constexpr auto kNone = KanjiNumbersMode::kNone;
  EXPECT_THAT(NumericSpans("五人", kNone), IsEmpty());
  EXPECT_THAT(NumericSpans("三百五十五", kNone), IsEmpty());
  EXPECT_THAT(NumericSpans("3千3百円", kNone), ElementsAre("[3] 3", "[3] 3"));
  EXPECT_THAT(NumericSpans("2.5万", kNone),
              ElementsAre("[2] 2 is_decimal_int", "[5] 5 is_decimal_frac"));
  EXPECT_THAT(NumericSpans("12,345", kNone),
              ElementsAre("[12,345] 12345 group_separator=[,]"));
}

TEST_F(JapaneseNumericSpansTest, TestPureSubMyriadOnly) {
  constexpr auto kPure = KanjiNumbersMode::kPureSubMyriadOnly;

  // Pure sub-myriad place-value and positional Kanji numerals.
  EXPECT_THAT(NumericSpans("五人", kPure),
              ElementsAre("[五] 5 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("十", kPure),
              ElementsAre("[十] 10 has_kanji_power"));
  EXPECT_THAT(NumericSpans("十九世紀", kPure),
              ElementsAre("[十九] 19 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("三百五十五", kPure),
              ElementsAre("[三百五十五] 355 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(
      NumericSpans("弐千参百四拾五", kPure),
      ElementsAre("[弐千参百四拾五] 2345 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("一九世紀", kPure),
              ElementsAre("[一九] 19 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("一九四五年", kPure),
              ElementsAre("[一九四五] 1945 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("二〇二六年", kPure),
              ElementsAre("[二〇二六] 2026 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("二〇〇一年", kPure),
              ElementsAre("[二〇〇一] 2001 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("〇三", kPure),
              ElementsAre("[〇三] 03 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("〇〇さん", kPure),
              ElementsAre("[〇〇] 00 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("〇", kPure), ElementsAre("[〇] 0 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("零", kPure), ElementsAre("[零] 0 has_kanji_digit"));

  // Myriad powers are excluded so only sub-myriad blocks are populated.
  EXPECT_THAT(NumericSpans("一万円", kPure),
              ElementsAre("[一] 1 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("三千万", kPure),
              ElementsAre("[三千] 3000 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("二万千二十四", kPure),
              ElementsAre("[二] 2 has_kanji_digit",
                          "[千二十四] 1024 has_kanji_digit has_kanji_power"));
  EXPECT_THAT(NumericSpans("1万円", kPure), ElementsAre("[1] 1"));
  EXPECT_THAT(NumericSpans("万億兆京", kPure), IsEmpty());

  // Mixed Arabic+Kanji spans are never merged, and sub-myriad powers directly
  // after Arabic digits are skipped.
  EXPECT_THAT(NumericSpans("3千3百円", kPure), ElementsAre("[3] 3", "[3] 3"));
  EXPECT_THAT(NumericSpans("3千万", kPure), ElementsAre("[3] 3"));
  EXPECT_THAT(NumericSpans("2.5万", kPure),
              ElementsAre("[2] 2 is_decimal_int", "[5] 5 is_decimal_frac"));
  EXPECT_THAT(NumericSpans("2.5千", kPure),
              ElementsAre("[2] 2 is_decimal_int", "[5] 5 is_decimal_frac"));
  EXPECT_THAT(NumericSpans("三1", kPure),
              ElementsAre("[三] 3 has_kanji_digit", "[1] 1"));
  EXPECT_THAT(NumericSpans("1三", kPure),
              ElementsAre("[1] 1", "[三] 3 has_kanji_digit"));

  // Arabic decimals and digit group separators still work, while Kanji spans
  // are never merged across separators or middle-dots.
  EXPECT_THAT(NumericSpans("12,345", kPure),
              ElementsAre("[12,345] 12345 group_separator=[,]"));
  EXPECT_THAT(NumericSpans("10・2%", kPure),
              ElementsAre("[10] 10 is_decimal_int", "[2] 2 is_decimal_frac"));
  EXPECT_THAT(
      NumericSpans("二・二六事件", kPure),
      ElementsAre("[二] 2 has_kanji_digit", "[二六] 26 has_kanji_digit"));
  EXPECT_THAT(
      NumericSpans("五・一五事件", kPure),
      ElementsAre("[五] 5 has_kanji_digit", "[一五] 15 has_kanji_digit"));
  EXPECT_THAT(
      NumericSpans("一、〇〇〇", kPure),
      ElementsAre("[一] 1 has_kanji_digit", "[〇〇〇] 000 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("1、〇〇〇", kPure),
              ElementsAre("[1] 1", "[〇〇〇] 000 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("一.5", kPure),
              ElementsAre("[一] 1 has_kanji_digit", "[5] 5"));
  EXPECT_THAT(NumericSpans("1.五", kPure),
              ElementsAre("[1] 1", "[五] 5 has_kanji_digit"));
  EXPECT_THAT(NumericSpans("一.12,345", kPure),
              ElementsAre("[一] 1 has_kanji_digit",
                          "[12,345] 12345 group_separator=[,]"));
  EXPECT_THAT(NumericSpans("一、12,345", kPure),
              ElementsAre("[一] 1 has_kanji_digit",
                          "[12,345] 12345 group_separator=[,]"));
  EXPECT_THAT(NumericSpans("1.5 百千", kPure),
              ElementsAre("[1] 1 is_decimal_int", "[5] 5 is_decimal_frac"));
  EXPECT_THAT(NumericSpans("12,345 百千", kPure),
              ElementsAre("[12,345] 12345 group_separator=[,]"));

  // Invalid sub-myriad place-value sequences are dropped.
  EXPECT_THAT(NumericSpans("五六百", kPure), IsEmpty());
  EXPECT_THAT(NumericSpans("一二百", kPure), IsEmpty());
  EXPECT_THAT(NumericSpans("百千", kPure), IsEmpty());
  EXPECT_THAT(NumericSpans("十十", kPure), IsEmpty());
  EXPECT_THAT(NumericSpans("百二三", kPure), IsEmpty());
  EXPECT_THAT(NumericSpans("百〇五", kPure), IsEmpty());
  EXPECT_THAT(NumericSpans("〇十", kPure), IsEmpty());
}

}  // namespace
}  // namespace mecari
