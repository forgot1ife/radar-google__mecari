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

#include "mecari/counter_suffix/japanese_apply_number_suffix.h"

#include <string>

#include "absl/status/status_matchers.h"
#include "absl/strings/string_view.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "gloop/util/task/status_matchers.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "mecari/base_japanese_lattice.h"
#include "mecari/base_japanese_node.h"
#include "mecari/counter_suffix/suffix_word_map_builder.h"
#include "mecari/counter_suffix/suffix_word_verbalizer.h"
#include "mecari/counter_suffix/suffix_word_verbalizer.lite.fbs.h"
#include "mecari/counter_suffix/suffix_word_verbalizer_rules.pb.h"
#include "mecari/counter_suffix/suffix_word_verbalizer_rules_proto_to_fb.h"
#include "mecari/pron_type.h"
#include "mecari/semiotic/japanese_semiotic_type.h"
#include "mecari/testing/parse_text_proto.h"
#include "protobuf-matchers/protocol-buffer-matchers.h"

namespace mecari {
namespace {

using ::mecari::ParseTextProtoOrDie;
using ::mecari::counter_suffix::SuffixWordMapBuilder;
using ::mecari::counter_suffix::SuffixWordVerbalizer;

using Node = BaseJapaneseNode<BaseJapaneseSubNode>;
using Allocator = BaseJapaneseLatticeAllocator<Node>;
class Lattice : public BaseJapaneseLattice<Lattice, Node, Allocator> {};

Node* InsertNode(
    Lattice* lattice, int begin, int end, absl::string_view pron,
    JapaneseSemioticType semiotic_type = JapaneseSemioticType::NONE) {
  Node* node = lattice->Insert(begin, end);
  node->semiotic_type = semiotic_type;
  node->set_pron(pron);
  return node;
}

class JapaneseApplyNumberSuffixTest : public ::testing::Test {
 protected:
  const counter_suffix::SuffixWordVerbalizerData* BuildData(
      const SuffixWordMapBuilder& map_builder,
      const counter_suffix::fbsproto::SuffixWordVerbalizerRules& rules,
      PronType pron_type = PronType::kProns) {
    const auto fb_map = map_builder.BuildFlatBuffer(&fbb_);
    const auto fb_rules =
        counter_suffix::ToFlatBuffer(&fbb_, rules, pron_type).value();
    fbb_.Finish(
        counter_suffix::CreateSuffixWordVerbalizerData(fbb_, fb_map, fb_rules));
    return flatbuffers::GetRoot<counter_suffix::SuffixWordVerbalizerData>(
        fbb_.GetBufferPointer());
  }

  flatbuffers::FlatBufferBuilder fbb_;
};

TEST_F(JapaneseApplyNumberSuffixTest, BasicNumPronModified) {
  counter_suffix::fbsproto::SuffixWordVerbalizerRules rules =
      ParseTextProtoOrDie(R"pb(
        exception_rule {
          suf: "キロ"
          num {
            eq: 6
            pron { num: "ろっ" }
          }
        }
      )pb");
  SuffixWordMapBuilder map_builder{PronType::kProns};
  map_builder.Add("キロ", "きろ", "", "", "");
  const SuffixWordVerbalizer verbalizer(BuildData(map_builder, rules));
  ABSL_ASSERT_OK(verbalizer.status());

  Lattice lattice;
  ABSL_ASSERT_OK(lattice.SetText("6キロ"));
  InsertNode(&lattice, 0, 1, "ろく", JapaneseSemioticType::INTEGER);
  InsertNode(&lattice, 1, 3, "きろ");
  ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kProns, &lattice));
  EXPECT_EQ(lattice.DebugString(),
            "6 ろく 0 1 INTEGER\n"
            "6 ろっ 0 1 COUNTER_SANDHI_NUM INTEGER\n"
            "キロ きろ 1 3\n");
}

TEST_F(JapaneseApplyNumberSuffixTest, NaniPronModified) {
  counter_suffix::fbsproto::SuffixWordVerbalizerRules rules =
      ParseTextProtoOrDie(R"pb(
        unidic_category_rule {
          category: "ハ半濁"
          category: "ヒ半濁"
          category: "フ半濁"
          category: "フ混合"
          category: "ヘ半濁"
          num_pron { val: ICHI sokuon: true suf: DEVOICE }
          num_pron { val: SAN suf: DEVOICE }
          num_pron { val: YON suf: DEVOICE }
          num_pron { val: ROKU sokuon: true suf: DEVOICE }
          num_pron { val: HACHI sokuon: true suf: DEVOICE }
          num_pron { val: JYUU sokuon: true suf: DEVOICE }
          num_pron { val: HYAKU sokuon: true suf: DEVOICE }
          num_pron { val: SEN suf: DEVOICE }
          num_pron { val: NANI replace: "なん" suf: DEVOICE }
        }
      )pb");
  SuffixWordMapBuilder map_builder{PronType::kProns};
  map_builder.Add("分", "ふん", "フ混合", "", "");
  const SuffixWordVerbalizer verbalizer(BuildData(map_builder, rules));
  ABSL_ASSERT_OK(verbalizer.status());

  Lattice lattice;
  ABSL_ASSERT_OK(lattice.SetText("何分"));
  InsertNode(&lattice, 0, 1, "なに");
  InsertNode(&lattice, 1, 2, "ふん");
  ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kProns, &lattice));
  EXPECT_EQ(lattice.DebugString(),
            "何 なに 0 1\n"
            "何 なん 0 1 COUNTER_SANDHI_NUM\n"
            "分 ふん 1 2 <- 何 なに\n"
            "分 ぷん 1 2 COUNTER_SANDHI_SUF <- 何 なん\n");
}

TEST_F(JapaneseApplyNumberSuffixTest, NumPronModifiedMatchingExists) {
  counter_suffix::fbsproto::SuffixWordVerbalizerRules rules =
      ParseTextProtoOrDie(R"pb(
        exception_rule {
          suf: "キロ"
          num {
            eq: 6
            pron { num: "ろっ" }
          }
        }
      )pb");
  SuffixWordMapBuilder map_builder{PronType::kProns};
  map_builder.Add("キロ", "きろ", "", "", "");
  const SuffixWordVerbalizer verbalizer(BuildData(map_builder, rules));
  ABSL_ASSERT_OK(verbalizer.status());

  Lattice lattice;
  ABSL_ASSERT_OK(lattice.SetText("6キロ"));
  InsertNode(&lattice, 0, 1, "ろく", JapaneseSemioticType::INTEGER);
  InsertNode(&lattice, 1, 3, "きろ");

  // Existing node that is same as a sandhi-modified one.
  // After applying sandhi, no new nodes should be inserted and this node should
  // have the INTEGER semiotic type.
  InsertNode(&lattice, 0, 1, "ろっ");

  ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kProns, &lattice));
  EXPECT_EQ(lattice.DebugString(),
            "6 ろく 0 1 INTEGER\n"
            "6 ろっ 0 1 COUNTER_SANDHI_NUM INTEGER\n"
            "キロ きろ 1 3\n");
}

TEST_F(JapaneseApplyNumberSuffixTest, BasicNumPronAndSuffixModified) {
  counter_suffix::fbsproto::SuffixWordVerbalizerRules rules =
      ParseTextProtoOrDie(R"pb(
        exception_rule {
          suf: "本"
          num {
            eq: 1
            pron { num: "いっ" suf: "ぽん" }
          }
        }
      )pb");
  SuffixWordMapBuilder map_builder{PronType::kProns};
  map_builder.Add("本", "ほん", "", "", "");
  const SuffixWordVerbalizer verbalizer(BuildData(map_builder, rules));
  ABSL_ASSERT_OK(verbalizer.status());

  Lattice lattice;
  ABSL_ASSERT_OK(lattice.SetText("1本"));
  InsertNode(&lattice, 0, 1, "いち", JapaneseSemioticType::INTEGER);
  InsertNode(&lattice, 1, 2, "ほん");
  ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kProns, &lattice));
  EXPECT_EQ(lattice.DebugString(),
            "1 いち 0 1 INTEGER\n"
            "1 いっ 0 1 COUNTER_SANDHI_NUM INTEGER\n"
            "本 ほん 1 2 <- 1 いち\n"
            "本 ぽん 1 2 COUNTER_SANDHI_SUF <- 1 いっ\n");
}

TEST_F(JapaneseApplyNumberSuffixTest, NumPronAndSuffixModifiedAndNonSandhiNum) {
  counter_suffix::fbsproto::SuffixWordVerbalizerRules rules =
      ParseTextProtoOrDie(R"pb(
        unidic_category_rule {
          category: "ホ混合"
          num_pron { val: ICHI sokuon: true suf: DEVOICE }
        }
      )pb");
  SuffixWordMapBuilder map_builder{PronType::kProns};
  map_builder.Add("本", "ほん", "ホ混合", "", "");
  const SuffixWordVerbalizer verbalizer(BuildData(map_builder, rules));
  ABSL_ASSERT_OK(verbalizer.status());

  Lattice lattice;
  ABSL_ASSERT_OK(lattice.SetText("1本"));
  InsertNode(&lattice, 0, 1, "いち", JapaneseSemioticType::INTEGER);
  InsertNode(&lattice, 0, 1, "わん", JapaneseSemioticType::INTEGER);
  InsertNode(&lattice, 1, 2, "ほん");
  ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kProns, &lattice));
  EXPECT_EQ(lattice.DebugString(),
            "1 いち 0 1 INTEGER\n"
            "1 わん 0 1 INTEGER\n"
            "1 いっ 0 1 COUNTER_SANDHI_NUM INTEGER\n"
            "本 ほん 1 2 <- 1 いち | 1 わん\n"
            "本 ぽん 1 2 COUNTER_SANDHI_SUF <- 1 いっ\n");
}

TEST_F(JapaneseApplyNumberSuffixTest, UnidicSufPronNormalization) {
  counter_suffix::fbsproto::SuffixWordVerbalizerRules rules =
      ParseTextProtoOrDie(R"pb(
        unidic_category_rule {
          category: "ヘ混合"
          num_pron { val: ICHI sokuon: true suf: DEVOICE }
        }
      )pb");
  SuffixWordMapBuilder map_builder{PronType::kProns};
  map_builder.Add("編", "へん", "ヘ混合", "", "");
  const SuffixWordVerbalizer verbalizer(BuildData(map_builder, rules));
  ABSL_ASSERT_OK(verbalizer.status());

  Lattice lattice;

  // In this example, "いっ" comes from the dictionary.
  // 1(いっ) + 編(へん) should not be matched because いっ initially
  // does not have semiotic type INTEGER.
  {
    ABSL_ASSERT_OK(lattice.SetText("1編"));
    InsertNode(&lattice, 0, 1, "いち", JapaneseSemioticType::INTEGER);
    InsertNode(&lattice, 0, 1, "いっ");
    InsertNode(&lattice, 0, 1, "ひと");
    InsertNode(&lattice, 1, 2, "へん");
    InsertNode(&lattice, 1, 2, "ぺん");
    ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kProns, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "1 いち 0 1 INTEGER\n"
              "1 いっ 0 1 COUNTER_SANDHI_NUM INTEGER\n"
              "1 ひと 0 1\n"
              "編 へん 1 2\n"
              "編 ぺん 1 2 COUNTER_SANDHI_SUF\n");
  }

  // Here, "じゅー いっ" is not present from the dictionary, so
  // so it is restricted by sandhi.
  {
    ABSL_ASSERT_OK(lattice.SetText("11編"));
    InsertNode(&lattice, 0, 2, "じゅー いち", JapaneseSemioticType::INTEGER);
    InsertNode(&lattice, 0, 2, "いち いち", JapaneseSemioticType::DIGITS);
    InsertNode(&lattice, 0, 2, "わん わん", JapaneseSemioticType::DIGITS_EN);
    InsertNode(&lattice, 2, 3, "へん");
    InsertNode(&lattice, 2, 3, "ぺん");
    ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kProns, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "11 じゅー いち 0 2 INTEGER\n"
              "11 いち いち 0 2 DIGITS\n"
              "11 わん わん 0 2 DIGITS_EN\n"
              "11 じゅー いっ 0 2 COUNTER_SANDHI_NUM INTEGER\n"
              "編 へん 2 3"
              " <- 11 じゅー いち | 11 いち いち | 11 わん わん\n"
              "編 ぺん 2 3 COUNTER_SANDHI_SUF\n");
  }
}

TEST_F(JapaneseApplyNumberSuffixTest,
       NumPronAndSuffixWithMultiplePronsModified) {
  counter_suffix::fbsproto::SuffixWordVerbalizerRules rules =
      ParseTextProtoOrDie(R"pb(
        unidic_category_rule {
          category: "ホ混合"
          num_pron { val: ICHI sokuon: true suf: DEVOICE }
        }
      )pb");
  SuffixWordMapBuilder map_builder{PronType::kProns};
  map_builder.Add("本", "ほん", "ホ混合", "", "");
  const SuffixWordVerbalizer verbalizer(BuildData(map_builder, rules));
  ABSL_ASSERT_OK(verbalizer.status());

  Lattice lattice;
  ABSL_ASSERT_OK(lattice.SetText("1本"));
  InsertNode(&lattice, 0, 1, "いち", JapaneseSemioticType::INTEGER);
  InsertNode(&lattice, 1, 2, "ほん");
  InsertNode(&lattice, 1, 2, "ぽん");
  ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kProns, &lattice));
  EXPECT_EQ(lattice.DebugString(),
            "1 いち 0 1 INTEGER\n"
            "1 いっ 0 1 COUNTER_SANDHI_NUM INTEGER\n"
            "本 ほん 1 2 <- 1 いち\n"
            "本 ぽん 1 2 COUNTER_SANDHI_SUF\n");
}

TEST_F(JapaneseApplyNumberSuffixTest, NonSuffix) {
  counter_suffix::fbsproto::SuffixWordVerbalizerRules rules =
      ParseTextProtoOrDie(R"pb(
        general_category_rule {
          category: DEFAULT_9
          num_pron { val: ICHI sokuon: true suf: DEVOICE }
        }
      )pb");
  SuffixWordMapBuilder map_builder{PronType::kProns};
  map_builder.Add("本", "ほん", "", "", "");
  const SuffixWordVerbalizer verbalizer(BuildData(map_builder, rules));
  ABSL_ASSERT_OK(verbalizer.status());

  // 世界一早く
  Lattice lattice;
  ABSL_ASSERT_OK(lattice.SetText("一早く"));
  InsertNode(&lattice, 0, 1, "いち", JapaneseSemioticType::INTEGER);
  InsertNode(&lattice, 1, 3, "はやく");

  const std::string before_number_suffix = lattice.DebugString();
  ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kProns, &lattice));
  EXPECT_EQ(lattice.DebugString(), before_number_suffix);
}

TEST_F(JapaneseApplyNumberSuffixTest, FractionNumPronModified) {
  counter_suffix::fbsproto::SuffixWordVerbalizerRules rules =
      ParseTextProtoOrDie(R"pb(
        general_category_rule {
          category: KILO
          num_pron { val: ROKU sokuon: true }
        }
      )pb");
  SuffixWordMapBuilder map_builder{PronType::kProns};
  map_builder.Add("キロ", "きろ", "", "", "");
  const SuffixWordVerbalizer verbalizer(BuildData(map_builder, rules));
  ABSL_ASSERT_OK(verbalizer.status());

  Lattice lattice;
  ABSL_ASSERT_OK(lattice.SetText("1 6/11キロ"));
  InsertNode(&lattice, 0, 6, "いち と じゅー いち ぶん の ろく",
             JapaneseSemioticType::FRACTION);
  InsertNode(&lattice, 6, 8, "きろ");
  ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kProns, &lattice));
  EXPECT_EQ(lattice.DebugString(),
            "1 6/11 いち と じゅー いち ぶん の ろく 0 6 FRACTION\n"
            "1 6/11 いち と じゅー いち ぶん の ろっ 0 6 COUNTER_SANDHI_NUM"
            " FRACTION\n"
            "キロ きろ 6 8\n");
}

TEST_F(JapaneseApplyNumberSuffixTest, TenjiExceptionRuleSufWithPron) {
  counter_suffix::fbsproto::SuffixWordVerbalizerRules rules =
      ParseTextProtoOrDie(R"pb(
        exception_rule {
          suf: "円"
          last_digit {
            eq: 4
            pron { num: "よ" }
          }
        }
        exception_rule {
          suf: "串"
          suf_with_pron { suf: "巻" pron: "まき" }
          num {
            eq: 1
            pron { num: "ひと" }
          }
        }
      )pb");
  SuffixWordMapBuilder map_builder{PronType::kTenji};
  map_builder.Add("巻", "まき", "", "", "");
  const SuffixWordVerbalizer verbalizer(
      BuildData(map_builder, rules, PronType::kTenji));
  ABSL_ASSERT_OK(verbalizer.status());

  Lattice lattice;
  ABSL_ASSERT_OK(lattice.SetText("1巻"));
  InsertNode(&lattice, 0, 1, "いち", JapaneseSemioticType::INTEGER);
  InsertNode(&lattice, 1, 2, "まき");
  ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kTenji, &lattice));
  EXPECT_EQ(lattice.DebugString(),
            "1 いち 0 1 INTEGER\n"
            "1 ひと 0 1 COUNTER_SANDHI_NUM INTEGER\n"
            "巻 まき 1 2\n");
}

TEST_F(JapaneseApplyNumberSuffixTest, TenjiKanjiPowerAndSemioticSandhi) {
  counter_suffix::fbsproto::SuffixWordVerbalizerRules rules =
      ParseTextProtoOrDie(R"pb(
        unidic_category_rule {
          category: "ホ混合"
          num_pron { val: SAN suf: VOICE }
          num_pron { val: JYUU sokuon: true suf: DEVOICE }
          num_pron { val: HYAKU sokuon: true suf: DEVOICE }
          num_pron { val: SEN suf: VOICE }
          num_pron { val: MAN suf: VOICE }
        }
        unidic_category_rule {
          category: "ハ半濁"
          num_pron { val: SEN suf: DEVOICE }
        }
      )pb");
  SuffixWordMapBuilder map_builder{PronType::kTenji};
  map_builder.Add("本", "ほん", "ホ混合", "", "");
  map_builder.Add("発", "はつ", "ハ半濁", "", "");
  const SuffixWordVerbalizer verbalizer(
      BuildData(map_builder, rules, PronType::kTenji));
  ABSL_ASSERT_OK(verbalizer.status());

  // Non-semiotic Kanji power nodes (e.g. `十` in `2十本`, `百` in `3百本`,
  // `千` in `2千本`/`3千本`/`3千発`, `万` in `一万本`) still trigger counter
  // sandhi in Tenji mode.
  {
    Lattice lattice;
    ABSL_ASSERT_OK(lattice.SetText("2十本"));
    InsertNode(&lattice, 0, 1, "に", JapaneseSemioticType::INTEGER);
    InsertNode(&lattice, 1, 2, "じゅー");
    InsertNode(&lattice, 2, 3, "ほん");
    ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kTenji, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "2 に 0 1 INTEGER\n"
              "十 じゅー 1 2\n"
              "十 じゅっ 1 2 COUNTER_SANDHI_NUM\n"
              "本 ほん 2 3 <- 十 じゅー\n"
              "本 ぽん 2 3 COUNTER_SANDHI_SUF <- 十 じゅっ\n");
  }
  {
    Lattice lattice;
    ABSL_ASSERT_OK(lattice.SetText("3百本"));
    InsertNode(&lattice, 0, 1, "さん", JapaneseSemioticType::INTEGER);
    InsertNode(&lattice, 1, 2, "びゃく");
    InsertNode(&lattice, 2, 3, "ほん");
    ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kTenji, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "3 さん 0 1 INTEGER\n"
              "百 びゃく 1 2\n"
              "百 びゃっ 1 2 COUNTER_SANDHI_NUM\n"
              "本 ほん 2 3 <- 百 びゃく\n"
              "本 ぽん 2 3 COUNTER_SANDHI_SUF <- 百 びゃっ\n");
  }
  {
    Lattice lattice;
    ABSL_ASSERT_OK(lattice.SetText("2千本"));
    InsertNode(&lattice, 0, 1, "に", JapaneseSemioticType::INTEGER);
    InsertNode(&lattice, 1, 2, "せん");
    InsertNode(&lattice, 2, 3, "ほん");
    ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kTenji, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "2 に 0 1 INTEGER\n"
              "千 せん 1 2\n"
              "本 ほん 2 3\n"
              "本 ぼん 2 3 COUNTER_SANDHI_SUF\n");
  }
  {
    Lattice lattice;
    ABSL_ASSERT_OK(lattice.SetText("3千本"));
    InsertNode(&lattice, 0, 1, "さん", JapaneseSemioticType::INTEGER);
    InsertNode(&lattice, 1, 2, "ぜん");
    InsertNode(&lattice, 2, 3, "ほん");
    ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kTenji, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "3 さん 0 1 INTEGER\n"
              "千 ぜん 1 2\n"
              "本 ほん 2 3\n"
              "本 ぼん 2 3 COUNTER_SANDHI_SUF\n");
  }
  {
    Lattice lattice;
    ABSL_ASSERT_OK(lattice.SetText("3千発"));
    InsertNode(&lattice, 0, 1, "さん", JapaneseSemioticType::INTEGER);
    InsertNode(&lattice, 1, 2, "ぜん");
    InsertNode(&lattice, 2, 3, "はつ");
    ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kTenji, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "3 さん 0 1 INTEGER\n"
              "千 ぜん 1 2\n"
              "発 はつ 2 3\n"
              "発 ぱつ 2 3 COUNTER_SANDHI_SUF\n");
  }
  {
    Lattice lattice;
    ABSL_ASSERT_OK(lattice.SetText("3000本"));
    InsertNode(&lattice, 0, 4, "さんぜん", JapaneseSemioticType::INTEGER);
    InsertNode(&lattice, 4, 5, "ほん");
    ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kTenji, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "3000 さんぜん 0 4 INTEGER\n"
              "本 ほん 4 5\n"
              "本 ぼん 4 5 COUNTER_SANDHI_SUF\n");
  }
  {
    Lattice lattice;
    ABSL_ASSERT_OK(lattice.SetText("一万本"));
    InsertNode(&lattice, 0, 1, "いち", JapaneseSemioticType::INTEGER);
    InsertNode(&lattice, 1, 2, "まん");
    InsertNode(&lattice, 2, 3, "ほん");
    ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kTenji, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "一 いち 0 1 INTEGER\n"
              "万 まん 1 2\n"
              "本 ほん 2 3\n"
              "本 ぼん 2 3 COUNTER_SANDHI_SUF\n");
  }

  // Non-semiotic single Kanji digit nodes no longer trigger the fallback (pure
  // sub-myriad Kanji digits are populated as semiotic INTEGER nodes instead).
  {
    Lattice lattice;
    ABSL_ASSERT_OK(lattice.SetText("三本"));
    InsertNode(&lattice, 0, 1, "さん");
    InsertNode(&lattice, 1, 2, "ほん");
    ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kTenji, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "三 さん 0 1\n"
              "本 ほん 1 2\n");
  }
  {
    Lattice lattice;
    ABSL_ASSERT_OK(lattice.SetText("三本"));
    InsertNode(&lattice, 0, 1, "さん", JapaneseSemioticType::INTEGER);
    InsertNode(&lattice, 1, 2, "ほん");
    ABSL_ASSERT_OK(ApplyNumberSuffix(verbalizer, PronType::kTenji, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "三 さん 0 1 INTEGER\n"
              "本 ほん 1 2\n"
              "本 ぼん 1 2 COUNTER_SANDHI_SUF\n");
  }
}

}  // namespace
}  // namespace mecari
