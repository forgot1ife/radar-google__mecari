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
#include <string>
#include <utility>
#include <vector>

#include "absl/container/inlined_vector.h"
#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/string_view.h"
#include "gloop/util/task/status_matchers.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "mecari/japanese_pron_and_lex_accent.h"
#include "mecari/pron_type.h"
#include "protobuf-matchers/protocol-buffer-matchers.h"

namespace mecari {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::ElementsAre;
using ::testing::Not;
using ::testing::Test;

template <typename C>
std::vector<absl::string_view> Readings(const C& verbalization) {
  std::vector<absl::string_view> result;
  result.reserve(verbalization.size());
  for (const auto& part : verbalization) {
    result.push_back(part.pron);
  }
  return result;
}

template <std::size_t N>
absl::StatusOr<std::vector<absl::string_view>> Readings(
    const absl::StatusOr<absl::InlinedVector<PronAndLexAccent, N>>&
        verbalization_statusor) {
  if (!verbalization_statusor.ok()) return verbalization_statusor.status();
  return Readings(verbalization_statusor.value());
}

class ArabicCardinalTest : public testing::TestWithParam<bool> {
 protected:
  std::vector<absl::string_view> CardinalReadings(
      absl::string_view input, PronType pron_type = PronType::kProns) {
    auto status_or = GetParam() ? VerbalizeArabicCardinal(input, pron_type)
                                : VerbalizeMixedKanjiCardinal(input, pron_type);
    if (!status_or.ok()) {
      LOG(WARNING) << status_or.status();
      return {};
    }
    return Readings(status_or.value());
  }
};

INSTANTIATE_TEST_SUITE_P(VerbalizeArabicCardinal, ArabicCardinalTest,
                         testing::Values(true));
INSTANTIATE_TEST_SUITE_P(VerbalizeMixedKanjiCardinal, ArabicCardinalTest,
                         testing::Values(false));

TEST_P(ArabicCardinalTest, Readings) {
  EXPECT_THAT(CardinalReadings("0"), ElementsAre("ぜろ"));
  EXPECT_THAT(CardinalReadings("1"), ElementsAre("いち"));
  EXPECT_THAT(CardinalReadings("2"), ElementsAre("に"));
  EXPECT_THAT(CardinalReadings("3"), ElementsAre("さん"));
  EXPECT_THAT(CardinalReadings("4"), ElementsAre("よん"));
  EXPECT_THAT(CardinalReadings("5"), ElementsAre("ご"));
  EXPECT_THAT(CardinalReadings("6"), ElementsAre("ろく"));
  EXPECT_THAT(CardinalReadings("7"), ElementsAre("なな"));
  EXPECT_THAT(CardinalReadings("8"), ElementsAre("はち"));
  EXPECT_THAT(CardinalReadings("9"), ElementsAre("きゅー"));
  EXPECT_THAT(CardinalReadings("9", PronType::kReadings),
              ElementsAre("きゅう"));
  EXPECT_THAT(CardinalReadings("9", PronType::kTenji), ElementsAre("きゅー"));
  EXPECT_THAT(CardinalReadings("10"), ElementsAre("じゅー"));
  EXPECT_THAT(CardinalReadings("10", PronType::kReadings),
              ElementsAre("じゅう"));
  EXPECT_THAT(CardinalReadings("10", PronType::kTenji), ElementsAre("じゅー"));
  EXPECT_THAT(CardinalReadings("19", PronType::kTenji),
              ElementsAre("じゅー", "きゅー"));
  EXPECT_THAT(CardinalReadings("11"), ElementsAre("じゅー", "いち"));
  EXPECT_THAT(CardinalReadings("12"), ElementsAre("じゅー", "に"));
  EXPECT_THAT(CardinalReadings("13"), ElementsAre("じゅー", "さん"));
  EXPECT_THAT(CardinalReadings("14"), ElementsAre("じゅー", "よん"));
  EXPECT_THAT(CardinalReadings("15"), ElementsAre("じゅー", "ご"));
  EXPECT_THAT(CardinalReadings("16"), ElementsAre("じゅー", "ろく"));
  EXPECT_THAT(CardinalReadings("17"), ElementsAre("じゅー", "なな"));
  EXPECT_THAT(CardinalReadings("18"), ElementsAre("じゅー", "はち"));
  EXPECT_THAT(CardinalReadings("19"), ElementsAre("じゅー", "きゅー"));
  EXPECT_THAT(CardinalReadings("20"), ElementsAre("に", "じゅー"));
  EXPECT_THAT(CardinalReadings("21"), ElementsAre("に", "じゅー", "いち"));
  EXPECT_THAT(CardinalReadings("32"), ElementsAre("さん", "じゅー", "に"));
  EXPECT_THAT(CardinalReadings("43"), ElementsAre("よん", "じゅー", "さん"));
  EXPECT_THAT(CardinalReadings("54"), ElementsAre("ご", "じゅー", "よん"));
  EXPECT_THAT(CardinalReadings("65"), ElementsAre("ろく", "じゅー", "ご"));
  EXPECT_THAT(CardinalReadings("76"), ElementsAre("なな", "じゅー", "ろく"));
  EXPECT_THAT(CardinalReadings("87"), ElementsAre("はち", "じゅー", "なな"));
  EXPECT_THAT(CardinalReadings("98"), ElementsAre("きゅー", "じゅー", "はち"));
  EXPECT_THAT(CardinalReadings("100"), ElementsAre("ひゃく"));
  EXPECT_THAT(CardinalReadings("101"), ElementsAre("ひゃく", "いち"));
  EXPECT_THAT(CardinalReadings("102"), ElementsAre("ひゃく", "に"));
  EXPECT_THAT(CardinalReadings("110"), ElementsAre("ひゃく", "じゅー"));
  EXPECT_THAT(CardinalReadings("112"), ElementsAre("ひゃく", "じゅー", "に"));
  EXPECT_THAT(CardinalReadings("120"), ElementsAre("ひゃく", "に", "じゅー"));
  EXPECT_THAT(CardinalReadings("128"),
              ElementsAre("ひゃく", "に", "じゅー", "はち"));
  EXPECT_THAT(CardinalReadings("300"), ElementsAre("さんびゃく"));
  EXPECT_THAT(CardinalReadings("1000"), ElementsAre("せん"));
  EXPECT_THAT(CardinalReadings("2013"),
              ElementsAre("にせん", "じゅー", "さん"));
  EXPECT_THAT(CardinalReadings("2013", PronType::kReadings),
              ElementsAre("にせん", "じゅう", "さん"));
  EXPECT_THAT(CardinalReadings("10000"), ElementsAre("いち", "まん"));
  EXPECT_THAT(CardinalReadings("12000"), ElementsAre("いち", "まん", "にせん"));
  EXPECT_THAT(CardinalReadings("21000"), ElementsAre("に", "まん", "いっせん"));
  EXPECT_THAT(CardinalReadings("100000"), ElementsAre("じゅー", "まん"));
  EXPECT_THAT(CardinalReadings("100100"),
              ElementsAre("じゅー", "まん", "ひゃく"));
  EXPECT_THAT(CardinalReadings("101000"),
              ElementsAre("じゅー", "まん", "いっせん"));
  EXPECT_THAT(CardinalReadings("1000000"), ElementsAre("ひゃく", "まん"));
  EXPECT_THAT(CardinalReadings("2000000"), ElementsAre("にひゃく", "まん"));
  EXPECT_THAT(CardinalReadings("10000000"), ElementsAre("いっせん", "まん"));
  EXPECT_THAT(CardinalReadings("900000000"), ElementsAre("きゅー", "おく"));
  EXPECT_THAT(CardinalReadings("901000000"),
              ElementsAre("きゅー", "おく", "ひゃく", "まん"));
  EXPECT_THAT(CardinalReadings("987654321"),
              ElementsAre("きゅー", "おく", "はっせん", "ななひゃく", "ろく",
                          "じゅー", "ご", "まん", "よんせん", "さんびゃく",
                          "に", "じゅー", "いち"));
  EXPECT_THAT(CardinalReadings("1000000000"), ElementsAre("じゅー", "おく"));
  EXPECT_THAT(CardinalReadings("2000000000"),
              ElementsAre("に", "じゅー", "おく"));
  EXPECT_THAT(CardinalReadings("9876543291"),
              ElementsAre("きゅー", "じゅー", "はち", "おく", "ななせん",
                          "ろっぴゃく", "ご", "じゅー", "よん", "まん",
                          "さんぜん", "にひゃく", "きゅー", "じゅー", "いち"));
  EXPECT_THAT(CardinalReadings("10000000000"), ElementsAre("ひゃく", "おく"));
  EXPECT_THAT(CardinalReadings("100000000000"),
              ElementsAre("いっせん", "おく"));
  EXPECT_THAT(CardinalReadings("100000000001"),
              ElementsAre("いっせん", "おく", "いち"));
  EXPECT_THAT(CardinalReadings("101000000000"),
              ElementsAre("せん", "じゅー", "おく"));
  EXPECT_THAT(CardinalReadings("102000000000"),
              ElementsAre("せん", "に", "じゅー", "おく"));
  EXPECT_THAT(CardinalReadings("1000000000000"), ElementsAre("いっちょー"));
  EXPECT_THAT(CardinalReadings("10000000000000"), ElementsAre("じゅっちょー"));
  EXPECT_THAT(CardinalReadings("5000000000000000"),
              ElementsAre("ごせん", "ちょー"));
  EXPECT_THAT(CardinalReadings("10000000000000000"), ElementsAre("いっけー"));
  EXPECT_THAT(CardinalReadings("20000000000000000"), ElementsAre("にけー"));
  EXPECT_THAT(CardinalReadings("30000000000000000"), ElementsAre("さんけー"));
  EXPECT_THAT(CardinalReadings("40000000000000000"), ElementsAre("よんけー"));
  EXPECT_THAT(CardinalReadings("50000000000000000"), ElementsAre("ごけー"));
  EXPECT_THAT(CardinalReadings("60000000000000000"), ElementsAre("ろっけー"));
  EXPECT_THAT(CardinalReadings("70000000000000000"), ElementsAre("ななけー"));
  EXPECT_THAT(CardinalReadings("80000000000000000"), ElementsAre("はっけー"));
  EXPECT_THAT(CardinalReadings("90000000000000000"), ElementsAre("きゅーけー"));
  EXPECT_THAT(CardinalReadings("100000000000000000"),
              ElementsAre("じゅっけー"));
  EXPECT_THAT(CardinalReadings("1000000000000000000"),
              ElementsAre("ひゃっ", "けー"));
  EXPECT_THAT(CardinalReadings("2000000000000000000"),
              ElementsAre("にひゃっ", "けー"));
  EXPECT_THAT(CardinalReadings("3000000000000000000"),
              ElementsAre("さんびゃっ", "けー"));
  EXPECT_THAT(CardinalReadings("30000000000000000000"),
              ElementsAre("さんぜん", "けー"));
}

TEST_P(ArabicCardinalTest, SenIssen) {
  EXPECT_THAT(CardinalReadings("1000"), ElementsAre("せん"));
  EXPECT_THAT(CardinalReadings("1500"), ElementsAre("せん", "ごひゃく"));
  EXPECT_THAT(CardinalReadings("11000"),
              ElementsAre("いち", "まん", "いっせん"));
  EXPECT_THAT(CardinalReadings("21000"), ElementsAre("に", "まん", "いっせん"));
  EXPECT_THAT(CardinalReadings("21001"),
              ElementsAre("に", "まん", "せん", "いち"));
  EXPECT_THAT(CardinalReadings("21010"),
              ElementsAre("に", "まん", "せん", "じゅー"));
  EXPECT_THAT(CardinalReadings("21500"),
              ElementsAre("に", "まん", "せん", "ごひゃく"));
  EXPECT_THAT(CardinalReadings("121000"),
              ElementsAre("じゅー", "に", "まん", "いっせん"));
  EXPECT_THAT(CardinalReadings("121500"),
              ElementsAre("じゅー", "に", "まん", "せん", "ごひゃく"));
  EXPECT_THAT(CardinalReadings("100001000"),
              ElementsAre("いち", "おく", "いっせん"));
  EXPECT_THAT(CardinalReadings("10000000"), ElementsAre("いっせん", "まん"));
  EXPECT_THAT(CardinalReadings("10000001"),
              ElementsAre("いっせん", "まん", "いち"));
  EXPECT_THAT(CardinalReadings("10000010"),
              ElementsAre("いっせん", "まん", "じゅー"));
  EXPECT_THAT(CardinalReadings("10000100"),
              ElementsAre("いっせん", "まん", "ひゃく"));
  EXPECT_THAT(CardinalReadings("10001000"),
              ElementsAre("いっせん", "まん", "いっせん"));
  EXPECT_THAT(CardinalReadings("10001500"),
              ElementsAre("いっせん", "まん", "せん", "ごひゃく"));
  EXPECT_THAT(CardinalReadings("10010000"),
              ElementsAre("せん", "いち", "まん"));
  EXPECT_THAT(CardinalReadings("10100000"),
              ElementsAre("せん", "じゅー", "まん"));
  EXPECT_THAT(CardinalReadings("11000000"),
              ElementsAre("せん", "ひゃく", "まん"));
  EXPECT_THAT(CardinalReadings("17000000"),
              ElementsAre("せん", "ななひゃく", "まん"));
  EXPECT_THAT(CardinalReadings("100000000000"),
              ElementsAre("いっせん", "おく"));
  EXPECT_THAT(CardinalReadings("100000000001"),
              ElementsAre("いっせん", "おく", "いち"));
  EXPECT_THAT(CardinalReadings("100000000010"),
              ElementsAre("いっせん", "おく", "じゅー"));
  EXPECT_THAT(CardinalReadings("100000000100"),
              ElementsAre("いっせん", "おく", "ひゃく"));
  EXPECT_THAT(CardinalReadings("100000001000"),
              ElementsAre("いっせん", "おく", "いっせん"));
  EXPECT_THAT(CardinalReadings("100000001500"),
              ElementsAre("いっせん", "おく", "せん", "ごひゃく"));
  EXPECT_THAT(CardinalReadings("100000010000"),
              ElementsAre("いっせん", "おく", "いち", "まん"));
  EXPECT_THAT(CardinalReadings("100000100000"),
              ElementsAre("いっせん", "おく", "じゅー", "まん"));
  EXPECT_THAT(CardinalReadings("100001000000"),
              ElementsAre("いっせん", "おく", "ひゃく", "まん"));
  EXPECT_THAT(CardinalReadings("100010000000"),
              ElementsAre("いっせん", "おく", "いっせん", "まん"));
  EXPECT_THAT(CardinalReadings("100100000000"),
              ElementsAre("せん", "いち", "おく"));
  EXPECT_THAT(CardinalReadings("101000000000"),
              ElementsAre("せん", "じゅー", "おく"));
  EXPECT_THAT(CardinalReadings("110000000000"),
              ElementsAre("せん", "ひゃく", "おく"));
}

std::string ParseMixedKanjiCardinalStr(absl::string_view input) {
  auto status_or = ParseMixedKanjiCardinal(input);
  if (!status_or.ok()) return "";
  const auto digits = std::move(status_or).value();
  std::string result;
  result.reserve(digits.size());
  for (auto digit : digits) result.push_back('0' + digit);
  return result;
}

TEST(JapaneseUtilTest, ParseMixedKanjiCardinal) {
  EXPECT_EQ(ParseMixedKanjiCardinalStr("一"), "1");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("二"), "2");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("三"), "3");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("四"), "4");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("五"), "5");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("六"), "6");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("七"), "7");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("八"), "8");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("九"), "9");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("十"), "10");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("十五"), "15");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("二十"), "20");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("二十一"), "21");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("二十九"), "29");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("三十"), "30");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("三十六"), "36");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("四十"), "40");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("四十八"), "48");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("五十"), "50");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("五十一"), "51");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("六十"), "60");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("六十七"), "67");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("七十"), "70");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("七十三"), "73");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("八十"), "80");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("八十二"), "82");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("九十"), "90");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("九十四"), "94");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("百"), "100");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("百三"), "103");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("百二十七"), "127");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("二百"), "200");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("二百四十"), "240");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("二百八十九"), "289");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("五百"), "500");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("千"), "1000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("一千"), "1000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("二千"), "2000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("一万"), "10000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("二万"), "20000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("一万五百五"), "10505");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("二万千二十四"), "21024");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("二万一千二十四"), "21024");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("十万"), "100000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("二十万"), "200000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("十億"), "1000000000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("十億一千万千"), "1010001000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("十億一千万一千"), "1010001000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("一兆"), "1000000000000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("壱万"), "10000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("弐万"), "20000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("参万"), "30000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("拾万"), "100000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("弐拾万"), "200000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("参拾万"), "300000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("壱万"), "10000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("弐万"), "20000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("参万"), "30000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("拾万"), "100000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("弐拾万"), "200000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("参拾万"), "300000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("1万"), "10000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("2万"), "20000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("1万505"), "10505");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("2万1024"), "21024");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("10億"), "1000000000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("100億"), "10000000000");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("10億1000万1000"), "1010001000");

  // Numbers cannot starts with kanji powers >4.
  EXPECT_EQ(ParseMixedKanjiCardinalStr("万"), "");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("兆"), "");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("億"), "");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("京"), "");

  // Numbers without Kanji
  constexpr std::array<absl::string_view, 61> kArabicNumbers{
      "0",
      "1",
      "2",
      "3",
      "4",
      "5",
      "6",
      "7",
      "8",
      "9",
      "10",
      "11",
      "12",
      "13",
      "14",
      "15",
      "16",
      "17",
      "18",
      "19",
      "20",
      "21",
      "32",
      "43",
      "54",
      "65",
      "76",
      "87",
      "98",
      "100",
      "101",
      "102",
      "110",
      "112",
      "120",
      "128",
      "300",
      "1000",
      "10000",
      "12000",
      "21000",
      "100000",
      "100100",
      "101000",
      "1000000",
      "2000000",
      "10000000",
      "900000000",
      "901000000",
      "987654321",
      "1000000000",
      "2000000000",
      "9876543291",
      "10000000000",
      "100000000000",
      "100000000001",
      "101000000000",
      "102000000000",
      "1000000000000",
      "10000000000000",
      "5000000000000000"};
  for (const absl::string_view num : kArabicNumbers) {
    EXPECT_EQ(ParseMixedKanjiCardinalStr(num), num);
  }
}

TEST(JaaneseUtilTest, ParseMixedKanjiCardinal_Invalid) {
  EXPECT_THAT(ParseMixedKanjiCardinal(""), Not(IsOk()));
  EXPECT_THAT(ParseMixedKanjiCardinal(" "), Not(IsOk()));
  EXPECT_THAT(ParseMixedKanjiCardinal("`"), Not(IsOk()));
  EXPECT_THAT(ParseMixedKanjiCardinal(",,,"), Not(IsOk()));
}

TEST(JapaneseUtilTest, HundredTeen_b143533097) {
  EXPECT_EQ(ParseMixedKanjiCardinalStr("百十九"), "119");
  EXPECT_EQ(ParseMixedKanjiCardinalStr("百十一"), "111");
}

TEST(JapaneseUtilTest, MixedKanjiThousandsIssen) {
  EXPECT_THAT(Readings(VerbalizeMixedKanjiCardinal("121千", PronType::kProns)),
              IsOkAndHolds(ElementsAre("じゅー", "に", "まん", "いっせん")));
  EXPECT_THAT(
      Readings(VerbalizeMixedKanjiCardinal("121千", PronType::kReadings)),
      IsOkAndHolds(ElementsAre("じゅう", "に", "まん", "いっせん")));
}

class ArabicDecimalTest : public testing::TestWithParam<bool> {
 protected:
  std::vector<absl::string_view> DecimalReadings(
      absl::string_view input, absl::string_view quantity = "") {
    auto status_or =
        GetParam()
            ? VerbalizeArabicDecimal(
                  input, quantity, /*omit_nil_frac_part=*/false,
                  /*omit_trailing_frac_part_zeroes=*/false, PronType::kProns)
            : VerbalizeMixedKanjiDecimal(
                  input, quantity, /*omit_nil_frac_part=*/false,
                  /*omit_trailing_frac_part_zeroes=*/false, PronType::kProns);
    CheckStatus(status_or.status());
    return Readings(status_or.value());
  }

 private:
  void CheckStatus(const absl::Status& status) const { ABSL_ASSERT_OK(status); }
};

INSTANTIATE_TEST_SUITE_P(VerbalizeArabicDecimal, ArabicDecimalTest,
                         testing::Values(true));
INSTANTIATE_TEST_SUITE_P(VerbalizeMixedKanjiDecimal, ArabicDecimalTest,
                         testing::Values(false));

TEST_P(ArabicDecimalTest, Readings) {
  EXPECT_THAT(DecimalReadings("1.5"), ElementsAre("いっ", "てん", "ご"));
  EXPECT_THAT(DecimalReadings("4.9"), ElementsAre("よん", "てん", "きゅー"));
  EXPECT_THAT(DecimalReadings("9.0"), ElementsAre("きゅー", "てん", "ぜろ"));
  EXPECT_THAT(DecimalReadings("8.5"), ElementsAre("はっ", "てん", "ご"));
  EXPECT_THAT(DecimalReadings("8.58"),
              ElementsAre("はっ", "てん", "ごー", "はち"));
  EXPECT_THAT(DecimalReadings("8.582"),
              ElementsAre("はっ", "てん", "ごー", "はち", "にー"));
  EXPECT_THAT(DecimalReadings("8.5820"),
              ElementsAre("はっ", "てん", "ごー", "はち", "にー", "ぜろ"));
  EXPECT_THAT(
      DecimalReadings("8.58208"),
      ElementsAre("はっ", "てん", "ごー", "はち", "にー", "ぜろ", "はち"));
  EXPECT_THAT(DecimalReadings("3.3"), ElementsAre("さん", "てん", "さん"));
  EXPECT_THAT(DecimalReadings("6.5"), ElementsAre("ろく", "てん", "ご"));
  EXPECT_THAT(DecimalReadings("6.56"),
              ElementsAre("ろく", "てん", "ごー", "ろく"));
  EXPECT_THAT(DecimalReadings("6.562"),
              ElementsAre("ろく", "てん", "ごー", "ろく", "にー"));
  EXPECT_THAT(DecimalReadings("6.5621"),
              ElementsAre("ろく", "てん", "ごー", "ろく", "にー", "いち"));
  EXPECT_THAT(
      DecimalReadings("6.56212"),
      ElementsAre("ろく", "てん", "ごー", "ろく", "にー", "いち", "にー"));
  EXPECT_THAT(DecimalReadings("0.010"),
              ElementsAre("れー", "てん", "れー", "いち", "れー"));
  EXPECT_THAT(DecimalReadings("0.9"), ElementsAre("れー", "てん", "きゅー"));
  EXPECT_THAT(DecimalReadings("205.52"),
              ElementsAre("にひゃく", "ごー", "てん", "ごー", "にー"));
  EXPECT_THAT(DecimalReadings("52.2"),
              ElementsAre("ご", "じゅー", "にー", "てん", "に"));
  EXPECT_THAT(DecimalReadings("4.9", "兆"),
              ElementsAre("よん", "てん", "きゅー", "ちょー"));
  EXPECT_THAT(DecimalReadings("3.01", "億"),
              ElementsAre("さん", "てん", "ぜろ", "いち", "おく"));
  EXPECT_THAT(DecimalReadings("518.5", "万"),
              ElementsAre("ごひゃく", "じゅー", "はっ", "てん", "ご", "まん"));
  EXPECT_THAT(DecimalReadings("9.2", "千"),
              ElementsAre("きゅー", "てん", "に", "せん"));
  EXPECT_THAT(DecimalReadings("11.1", "千"),
              ElementsAre("じゅー", "いっ", "てん", "いっせん"));
  EXPECT_THAT(DecimalReadings("10.4", "千"),
              ElementsAre("じゅっ", "てん", "よん", "せん"));
}

TEST_P(ArabicDecimalTest, QuantityMillion) {
  EXPECT_THAT(DecimalReadings("3.2", "百万"),
              ElementsAre("さんびゃく", "に", "じゅー", "まん"));
  EXPECT_THAT(DecimalReadings("9.2", "百万"),
              ElementsAre("きゅーひゃく", "に", "じゅー", "まん"));
  EXPECT_THAT(DecimalReadings("9.3", "百万"),
              ElementsAre("きゅーひゃく", "さん", "じゅー", "まん"));
  EXPECT_THAT(DecimalReadings("9.6", "百万"),
              ElementsAre("きゅーひゃく", "ろく", "じゅー", "まん"));
  EXPECT_THAT(DecimalReadings("9.8", "百万"),
              ElementsAre("きゅーひゃく", "はち", "じゅー", "まん"));
  EXPECT_THAT(DecimalReadings("200.0", "百万"), ElementsAre("に", "おく"));
  EXPECT_THAT(DecimalReadings("201.5", "百万"),
              ElementsAre("に", "おく", "ひゃく", "ご", "じゅー", "まん"));
}

TEST_P(ArabicDecimalTest, QuantityTenMillion) {
  EXPECT_THAT(DecimalReadings("9.1", "千万"),
              ElementsAre("きゅーせん", "ひゃく", "まん"));
  EXPECT_THAT(DecimalReadings("9.2", "千万"),
              ElementsAre("きゅーせん", "にひゃく", "まん"));
  EXPECT_THAT(DecimalReadings("9.3", "千万"),
              ElementsAre("きゅーせん", "さんびゃく", "まん"));
  EXPECT_THAT(DecimalReadings("9.8", "千万"),
              ElementsAre("きゅーせん", "はっぴゃく", "まん"));
  EXPECT_THAT(DecimalReadings("11.8", "千万"),
              ElementsAre("いち", "おく", "せん", "はっぴゃく", "まん"));
  EXPECT_THAT(DecimalReadings("30.0", "千万"), ElementsAre("さん", "おく"));
  EXPECT_THAT(DecimalReadings("33.5", "千万"),
              ElementsAre("さん", "おく", "さんぜん", "ごひゃく", "まん"));
}

TEST_P(ArabicDecimalTest, QuantityTenQuadrillion) {
  EXPECT_THAT(DecimalReadings("9.1", "京"),
              ElementsAre("きゅー", "てん", "いち", "けー"));
}

TEST_P(ArabicDecimalTest, QuantityBillion) {
  EXPECT_THAT(DecimalReadings("3.2", "十億"),
              ElementsAre("さん", "じゅー", "に", "おく"));
}

TEST(VerbalizedMixedKanjiDecimal, Readings) {
  EXPECT_THAT(
      Readings(VerbalizeMixedKanjiDecimal(
                   "0.0", /*quantity=*/"",
                   /*omit_nil_frac_part=*/false,
                   /*omit_trailing_frac_part_zeroes=*/false, PronType::kProns)
                   .value()),
      ElementsAre("れー", "てん", "れー"));
  EXPECT_THAT(
      Readings(VerbalizeMixedKanjiDecimal(
                   "3万.9",
                   /*quantity=*/"",
                   /*omit_nil_frac_part=*/false,
                   /*omit_trailing_frac_part_zeroes=*/false, PronType::kProns)
                   .value()),
      ElementsAre("さん", "まん", "てん", "きゅー"));
}

TEST(VerbalizeArabicDecimal, ZeroOmission) {
  EXPECT_THAT(Readings(VerbalizeArabicDecimal(
                  "3.00", /*quantity=*/"",
                  /*omit_nil_frac_part=*/true,
                  /*omit_trailing_frac_part_zeroes=*/false, PronType::kProns)),
              IsOkAndHolds(ElementsAre("さん")));
  EXPECT_THAT(Readings(VerbalizeArabicDecimal(
                  "3.00", "",
                  /*omit_nil_frac_part=*/true,
                  /*omit_trailing_frac_part_zeroes=*/true, PronType::kProns)),
              IsOkAndHolds(ElementsAre("さん")));
  EXPECT_THAT(Readings(VerbalizeArabicDecimal(
                  "3.00", "",
                  /*omit_nil_frac_part=*/false,
                  /*omit_trailing_frac_part_zeroes=*/true, PronType::kProns)),
              IsOkAndHolds(ElementsAre("さん", "てん", "ぜろ")));
  EXPECT_THAT(Readings(VerbalizeArabicDecimal(
                  "3.00", "",
                  /*omit_nil_frac_part=*/false,
                  /*omit_trailing_frac_part_zeroes=*/false, PronType::kProns)),
              IsOkAndHolds(ElementsAre("さん", "てん", "ぜろ", "ぜろ")));
  EXPECT_THAT(Readings(VerbalizeArabicDecimal(
                  "3.100", "",
                  /*omit_nil_frac_part=*/true,
                  /*omit_trailing_frac_part_zeroes=*/true, PronType::kProns)),
              IsOkAndHolds(ElementsAre("さん", "てん", "いち")));
}

TEST(VerbalizeArabicDecimal, TenjiDigitNine) {
  EXPECT_THAT(Readings(VerbalizeArabicDecimal(
                  "1.9", "",
                  /*omit_nil_frac_part=*/false,
                  /*omit_trailing_frac_part_zeroes=*/false, PronType::kTenji)),
              IsOkAndHolds(ElementsAre("いっ", "てん", "きゅー")));
  EXPECT_THAT(Readings(VerbalizeArabicDecimal(
                  "0.09", "",
                  /*omit_nil_frac_part=*/false,
                  /*omit_trailing_frac_part_zeroes=*/false, PronType::kTenji)),
              IsOkAndHolds(ElementsAre("れい", "てん", "れい", "きゅー")));
  EXPECT_THAT(Readings(VerbalizeArabicDecimal(
                  "1.29", "",
                  /*omit_nil_frac_part=*/false,
                  /*omit_trailing_frac_part_zeroes=*/false, PronType::kTenji)),
              IsOkAndHolds(ElementsAre("いっ", "てん", "にー", "きゅー")));
  EXPECT_THAT(Readings(VerbalizeArabicDecimal(
                  "1.92", "",
                  /*omit_nil_frac_part=*/false,
                  /*omit_trailing_frac_part_zeroes=*/false, PronType::kTenji)),
              IsOkAndHolds(ElementsAre("いっ", "てん", "きゅー", "にー")));
}

}  // namespace
}  // namespace mecari
