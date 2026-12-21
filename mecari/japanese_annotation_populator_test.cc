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

#include "mecari/japanese_annotation_populator.h"

#include <initializer_list>
#include <optional>
#include <utility>

#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/string_view.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "gloop/util/task/status_matchers.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "mecari/corpus.pb.h"
#include "mecari/japanese_lattice_mecari.h"
#include "mecari/japanese_lattice_mecari_pron_only.h"
#include "mecari/japanese_lattice_populator.h"
#include "mecari/japanese_lattice_populator_resources.h"
#include "mecari/lexicon/builder/japanese_dictionary_builder.h"
#include "mecari/lexicon/japanese_lexicon.h"
#include "mecari/mecab_mozc/japanese_lattice_mecab.h"
#include "mecari/path_constraint.h"
#include "mecari/span.h"
#include "mecari/special_prons.h"
#include "mecari/testing/parse_text_proto.h"
#include "mecari/testing/tokens.h"
#include "protobuf-matchers/protocol-buffer-matchers.h"

namespace mecari {
namespace {
using ::mecari::ParseTextProtoOrDie;

// In this test suite we only populate the lattice from dictionary.

template <typename Lattice>
class JapaneseAnnotationPopulatorTest : public ::testing::Test {
 protected:
  absl::Status BuildDictionary(const JapaneseDictionaryBuilder& builder) {
    dictionary_fbb_.Reset();
    ABSL_ASSIGN_OR_RETURN(const auto dict_data_offset,
                          builder.Build(&dictionary_fbb_));
    ABSL_ASSIGN_OR_RETURN(
        auto dictionary,
        HamlexJapaneseLexicon::From(flatbuffers::GetTemporaryPointer(
            dictionary_fbb_, dict_data_offset)));
    dictionary_.emplace(std::move(dictionary));
    return absl::OkStatus();
  }

  JapaneseAnnotationPopulator<Lattice> BuildAnnotationPopulator(
      Lattice* lattice, const AnnotatedSentence* annotation = nullptr,
      TextDictionary* unknown_tokens = nullptr) {
    current_lattice_populator_.emplace(BuildLatticePopulator(lattice));
    return JapaneseAnnotationPopulator<Lattice>(
        &*current_lattice_populator_, annotation, lattice, nullptr, nullptr);
  }

  JapaneseLatticePopulator<Lattice> BuildLatticePopulator(Lattice* lattice) {
    return JapaneseLatticePopulator<Lattice>(
        JapaneseLatticePopulatorResources{&dictionary_.value()}, lattice);
  }

  absl::Status PopulateLattice(absl::string_view text, Lattice* lattice) {
    ABSL_RETURN_IF_ERROR(lattice->SetText(text));
    return BuildLatticePopulator(lattice).PopulateNodes();
  }

  absl::Status Populate(const AnnotatedSentence& annotation, Lattice* lattice) {
    auto ap = BuildAnnotationPopulator(lattice, &annotation);
    return ap.Populate();
  }

 private:
  std::optional<JapaneseLatticePopulator<Lattice>> current_lattice_populator_;
  std::optional<HamlexJapaneseLexicon> dictionary_;
  flatbuffers::FlatBufferBuilder dictionary_fbb_;
};

template <typename LatticeT>
void InsertNode(LatticeT& lattice, int original_begin, int begin, int end,
                std::initializer_list<absl::string_view> prons) {
  auto* node = lattice.Insert(original_begin, begin, end);
  for (const auto& pron : prons) node->add_pron(pron);
}

TYPED_TEST_SUITE_P(JapaneseAnnotationPopulatorTest);

TYPED_TEST_P(JapaneseAnnotationPopulatorTest, MatchOrInsertFromAnnotationTest) {
  using Lattice = TypeParam;

  JapaneseDictionaryBuilder builder;

  ABSL_EXPECT_OK(builder.Add("羽生", "はぶ"));
  ABSL_EXPECT_OK(builder.Add("羽生", "はにゅう"));
  ABSL_EXPECT_OK(builder.Add("羽", "はね"));
  ABSL_EXPECT_OK(builder.Add("生", "なま"));
  ABSL_EXPECT_OK(builder.Add("生", "き"));
  ABSL_EXPECT_OK(builder.Add("善治", "よしはる"));
  ABSL_EXPECT_OK(builder.Add("結弦", "ゆづる"));
  ABSL_EXPECT_OK(builder.Add("吉田", "よしだ"));
  ABSL_EXPECT_OK(builder.Add("筑波", "つくば"));
  ABSL_EXPECT_OK(builder.Add("山", "やま"));
  ABSL_EXPECT_OK(builder.Add("山", "さん"));

  ABSL_ASSERT_OK(this->BuildDictionary(builder));

  // Format:
  // "surface pron begin end attr"
  // attr 0 => normal node
  // attr 1 => unknown node
  // attr 2 => invalid node
  // attr 3 => unknown and invalid node.

  Lattice lattice;
  {
    const AnnotatedSentence sentence = ParseTextProtoOrDie(R"doc(
      tokens { surface: "羽生" pron_parts { pron: "はにゅう" } }
      tokens { surface: "結弦" pron_parts { pron: "ゆづる" } }
)doc");
    ABSL_ASSERT_OK(this->Populate(sentence, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "羽 はね 0 1 INVALID\n"
              "羽生 はぶ 0 2 INVALID\n"
              "羽生 はにゅう 0 2 ANNOTATION_MATCH\n"
              "生 き 1 2 INVALID\n"
              "生 なま 1 2 INVALID\n"
              "結弦 ゆづる 2 4 ANNOTATION_MATCH\n");
  }

  {
    const AnnotatedSentence sentence = ParseTextProtoOrDie(R"doc(
      tokens { surface: "羽生" pron_parts { pron: "はにゅう" } }
      tokens { surface: "結弦" pron_parts { pron: "ゆづる" } has_preceding_space: true }
)doc");
    ABSL_ASSERT_OK(this->Populate(sentence, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "羽 はね 0 1 INVALID\n"
              "羽生 はぶ 0 2 INVALID\n"
              "羽生 はにゅう 0 2 ANNOTATION_MATCH\n"
              "生 き 1 2 INVALID\n"
              "生 なま 1 2 INVALID\n"
              "結弦 ゆづる 2 5 ANNOTATION_MATCH\n");
  }

  {
    const AnnotatedSentence sentence = ParseTextProtoOrDie(R"doc(
      tokens { surface: "羽" }
      tokens { surface: "生" }
      tokens { surface: "結" }
      tokens { surface: "弦" }
)doc");
    ABSL_ASSERT_OK(this->Populate(sentence, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "羽 はね 0 1\n"
              "羽生 はぶ 0 2 INVALID\n"
              "羽生 はにゅう 0 2 INVALID\n"
              "生 き 1 2\n"
              "生 なま 1 2\n"
              "結弦 ゆづる 2 4 INVALID\n"
              "結 * 2 3 UNK COMPOUND ANNOTATION_INSERTED\n"
              "弦 * 3 4 UNK COMPOUND ANNOTATION_INSERTED\n");
  }

  {
    const AnnotatedSentence sentence = ParseTextProtoOrDie(R"doc(
      tokens { surface: "羽" }
      tokens { surface: "生" }
      tokens { surface: "結弦" pron_parts { pron: "ゆづる" } has_preceding_space: true }
)doc");
    ABSL_ASSERT_OK(this->Populate(sentence, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "羽 はね 0 1\n"
              "羽生 はぶ 0 2 INVALID\n"
              "羽生 はにゅう 0 2 INVALID\n"
              "生 き 1 2\n"
              "生 なま 1 2\n"
              "結弦 ゆづる 2 5 ANNOTATION_MATCH\n");
  }

  {
    const AnnotatedSentence sentence = ParseTextProtoOrDie(R"doc(
      tokens { surface: "羽生結" }
      tokens { surface: "弦" }
)doc");
    ABSL_ASSERT_OK(this->Populate(sentence, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "羽 はね 0 1 INVALID\n"
              "羽生 はぶ 0 2 INVALID\n"
              "羽生 はにゅう 0 2 INVALID\n"
              "羽生結 * 0 3 UNK COMPOUND ANNOTATION_INSERTED\n"
              "生 き 1 2 INVALID\n"
              "生 なま 1 2 INVALID\n"
              "結弦 ゆづる 2 4 INVALID\n"
              "弦 * 3 4 UNK COMPOUND ANNOTATION_INSERTED\n");
  }

  {
    const AnnotatedSentence sentence = ParseTextProtoOrDie(R"doc(
      tokens { surface: "羽生結弦" }
)doc");
    ABSL_ASSERT_OK(this->Populate(sentence, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "羽 はね 0 1 INVALID\n"
              "羽生 はぶ 0 2 INVALID\n"
              "羽生 はにゅう 0 2 INVALID\n"
              "羽生結弦 * 0 4 UNK COMPOUND ANNOTATION_INSERTED\n"
              "生 き 1 2 INVALID\n"
              "生 なま 1 2 INVALID\n"
              "結弦 ゆづる 2 4 INVALID\n");
  }

  {
    const AnnotatedSentence sentence = ParseTextProtoOrDie(R"doc(
      tokens { surface: "羽生" pron_parts { pron: "はねなま" } }
      tokens { surface: "結弦" pron_parts { pron: "むすぶげん" } }
)doc");
    ABSL_ASSERT_OK(this->Populate(sentence, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "羽 はね 0 1 INVALID\n"
              "羽生 はぶ 0 2 INVALID\n"
              "羽生 はにゅう 0 2 INVALID\n"
              "羽生 はねなま 0 2 UNK ANNOTATION_INSERTED\n"
              "生 き 1 2 INVALID\n"
              "生 なま 1 2 INVALID\n"
              "結弦 ゆづる 2 4 INVALID\n"
              "結弦 むすぶげん 2 4 UNK ANNOTATION_INSERTED\n");
  }

  {
    const AnnotatedSentence sentence = ParseTextProtoOrDie(R"doc(
      tokens { surface: "羽生" pron_parts { pron: "はねなま" } token_type: COMPOUND }
      tokens { surface: "結弦" pron_parts { pron: "むすぶげん" } token_type: COMPOUND }
)doc");
    ABSL_ASSERT_OK(this->Populate(sentence, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "羽 はね 0 1 ANNOTATION_MATCH\n"
              "羽生 はぶ 0 2 INVALID\n"
              "羽生 はにゅう 0 2 INVALID\n"
              "生 き 1 2 INVALID\n"
              "生 なま 1 2 ANNOTATION_MATCH\n"
              "結弦 ゆづる 2 4 INVALID\n"
              "結弦 むすぶげん 2 4 UNK PARTIAL ANNOTATION_INSERTED\n");
  }

  {
    Lattice lattice;
    const AnnotatedSentence sentence = ParseTextProtoOrDie(R"doc(
      tokens { surface: "羽生結弦" pron_parts { pron: "はにゅうゆづる" } token_type: COMPOUND }
)doc");
    ABSL_ASSERT_OK(this->Populate(sentence, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "羽 はね 0 1 INVALID\n"
              "羽生 はぶ 0 2 INVALID\n"
              "羽生 はにゅう 0 2 ANNOTATION_MATCH\n"
              "生 き 1 2 INVALID\n"
              "生 なま 1 2 INVALID\n"
              "結弦 ゆづる 2 4 ANNOTATION_MATCH\n");
  }

  {
    Lattice lattice;
    const AnnotatedSentence sentence = ParseTextProtoOrDie(R"doc(
      tokens { surface: "羽生善治" pron_parts { pron: "はぶよしはる" } token_type: COMPOUND }
      tokens { surface: "羽生結弦" pron_parts { pron: "はにゅうゆづる" } token_type: COMPOUND has_preceding_space: true }
)doc");
    ABSL_ASSERT_OK(this->Populate(sentence, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "羽 はね 0 1 INVALID\n"
              "羽生 はぶ 0 2 ANNOTATION_MATCH\n"
              "羽生 はにゅう 0 2 INVALID\n"
              "生 き 1 2 INVALID\n"
              "生 なま 1 2 INVALID\n"
              "善治 よしはる 2 4 ANNOTATION_MATCH\n"
              "羽 はね 4 6 INVALID\n"
              "羽生 はぶ 4 7 INVALID\n"
              "羽生 はにゅう 4 7 ANNOTATION_MATCH\n"
              "生 き 6 7 INVALID\n"
              "生 なま 6 7 INVALID\n"
              "結弦 ゆづる 7 9 ANNOTATION_MATCH\n");
  }

  // Assigns completely irrelevant pron.
  {
    Lattice lattice;
    const AnnotatedSentence sentence = ParseTextProtoOrDie(R"doc(
      tokens { surface: "羽生善治" pron_parts { pron: "しょうぎ" } token_type: COMPOUND }
      tokens { surface: "羽生結弦" pron_parts { pron: "すけーと" } token_type: COMPOUND has_preceding_space: true }
)doc");
    ABSL_ASSERT_OK(this->Populate(sentence, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "羽 はね 0 1 INVALID\n"
              "羽生 はぶ 0 2 INVALID\n"
              "羽生 はにゅう 0 2 INVALID\n"
              "羽生善治 しょうぎ 0 4 UNK COMPOUND PARTIAL ANNOTATION_INSERTED\n"
              "生 き 1 2 INVALID\n"
              "生 なま 1 2 INVALID\n"
              "善治 よしはる 2 4 INVALID\n"
              "羽 はね 4 6 INVALID\n"
              "羽生 はぶ 4 7 INVALID\n"
              "羽生 はにゅう 4 7 INVALID\n"
              "羽生結弦 すけーと 4 9 UNK COMPOUND PARTIAL ANNOTATION_INSERTED\n"
              "生 き 6 7 INVALID\n"
              "生 なま 6 7 INVALID\n"
              "結弦 ゆづる 7 9 INVALID\n");
  }

  {
    const AnnotatedSentence sentence = ParseTextProtoOrDie(R"doc(
      tokens { surface: "吉田山" pron_parts { pron: "よしだやま" } token_type: COMPOUND }
      tokens { surface: "筑波山" pron_parts { pron: "つくばさん" } token_type: COMPOUND has_preceding_space: true }
)doc");
    ABSL_ASSERT_OK(this->Populate(sentence, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "吉田 よしだ 0 2 ANNOTATION_MATCH\n"
              "山 さん 2 3 INVALID\n"
              "山 やま 2 3 ANNOTATION_MATCH\n"
              "筑波 つくば 3 6 ANNOTATION_MATCH\n"
              "山 さん 6 7 ANNOTATION_MATCH\n"
              "山 やま 6 7 INVALID\n");
  }

  {
    const AnnotatedSentence sentence = ParseTextProtoOrDie(R"doc(
      tokens { surface: "吉田山" pron_parts { pron: "よしだやま" } token_type: COMPOUND }
      tokens { surface: "筑波山" pron_parts { pron: "つくばさん" } token_type: COMPOUND }
)doc");
    ABSL_ASSERT_OK(this->Populate(sentence, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "吉田 よしだ 0 2 ANNOTATION_MATCH\n"
              "山 さん 2 3 INVALID\n"
              "山 やま 2 3 ANNOTATION_MATCH\n"
              "筑波 つくば 3 5 ANNOTATION_MATCH\n"
              "山 さん 5 6 ANNOTATION_MATCH\n"
              "山 やま 5 6 INVALID\n");
  }

  {
    const AnnotatedSentence sentence = ParseTextProtoOrDie(R"doc(
      tokens { surface: "吉田山" pron_parts { pron: "よしだやま" } token_type: COMPOUND }
      tokens { surface: "筑波山" pron_parts { pron: "つくばさん" } }
)doc");
    ABSL_ASSERT_OK(this->Populate(sentence, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "吉田 よしだ 0 2 ANNOTATION_MATCH\n"
              "山 さん 2 3 INVALID\n"
              "山 やま 2 3 ANNOTATION_MATCH\n"
              "筑波 つくば 3 5 INVALID\n"
              "筑波山 つくばさん 3 6 UNK COMPOUND ANNOTATION_INSERTED\n"
              "山 さん 5 6 INVALID\n"
              "山 やま 5 6 INVALID\n");
  }

  {
    const AnnotatedSentence sentence = ParseTextProtoOrDie(R"doc(
      tokens { surface: "吉田山" pron_parts { pron: "よしだやま" } token_type: COMPOUND }
      tokens { surface: "筑波山" pron_parts { pron: "つくばやま" } token_type: COMPOUND has_preceding_space: true}
)doc");
    ABSL_ASSERT_OK(this->Populate(sentence, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "吉田 よしだ 0 2 ANNOTATION_MATCH\n"
              "山 さん 2 3 INVALID\n"
              "山 やま 2 3 ANNOTATION_MATCH\n"
              "筑波 つくば 3 6 ANNOTATION_MATCH\n"
              "山 さん 6 7 INVALID\n"
              "山 やま 6 7 ANNOTATION_MATCH\n");
  }

  {
    // Wildcard can match any nodes.
    const AnnotatedSentence sentence = ParseTextProtoOrDie(R"doc(
      tokens { surface: "吉田山" pron_parts { pron: "*やま" } token_type: COMPOUND }
      tokens { surface: "筑波山" pron_parts { pron: "つくば*" } token_type: COMPOUND }
)doc");
    ABSL_ASSERT_OK(this->Populate(sentence, &lattice));
    EXPECT_EQ(lattice.DebugString(),
              "吉田 よしだ 0 2 PARTIAL LITERAL\n"
              "山 さん 2 3 INVALID\n"
              "山 やま 2 3 ANNOTATION_MATCH\n"
              "筑波 つくば 3 5 ANNOTATION_MATCH\n"
              "山 さん 5 6 PARTIAL LITERAL\n"
              "山 やま 5 6 PARTIAL LITERAL\n");
  }

  {
    const AnnotatedSentence sentence = ParseTextProtoOrDie(R"doc(
      tokens { surface: "吉田123山" pron_parts { pron: "よしだ*やま" } token_type: COMPOUND }
)doc");
    ABSL_ASSERT_OK(this->Populate(sentence, &lattice));
    EXPECT_EQ(
        lattice.DebugString(),
        "吉田 よしだ 0 2 ANNOTATION_MATCH\n"
        "123 ひゃく_2 に_1 じゅー_1 さん_0 2 5 UNK PARTIAL LITERAL INTEGER\n"
        "123 いち_2 にー_1 さん_0 2 5 UNK PARTIAL LITERAL DIGITS\n"
        "123 わん_1 つー_1 すりー_2 2 5 UNK PARTIAL LITERAL DIGITS_EN\n"
        "山 さん 5 6 INVALID\n"
        "山 やま 5 6 ANNOTATION_MATCH\n");
  }
}

TYPED_TEST_P(JapaneseAnnotationPopulatorTest, MaybeInsertConstraintNodeTest) {
  using Lattice = TypeParam;

  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(this->BuildDictionary(builder));

  Lattice lattice;
  ABSL_EXPECT_OK(lattice.SetText("abc ABC"));
  InsertNode(lattice, 0, 0, 3, {"ABC"});
  InsertNode(lattice, 0, 0, 1, {"A"});
  InsertNode(lattice, 1, 1, 2, {"B"});
  InsertNode(lattice, 2, 2, 3, {"C"});
  InsertNode(lattice, 3, 4, 7, {"X", "Y", "Z"});  // multiple nodes

  Tokens t;

  auto ap = this->BuildAnnotationPopulator(&lattice);
  ABSL_EXPECT_OK(
      ap.MaybeInsertConstraintNode(Span::Build(0, 0, 3), t.to_token("ABC")));
  ABSL_EXPECT_OK(
      ap.MaybeInsertConstraintNode(Span::Build(0, 0, 1), t.to_token("A")));
  ABSL_EXPECT_OK(
      ap.MaybeInsertConstraintNode(Span::Build(1, 1, 2), t.to_token("B")));
  ABSL_EXPECT_OK(
      ap.MaybeInsertConstraintNode(Span::Build(2, 2, 3), t.to_token("C")));
  ABSL_EXPECT_OK(
      ap.MaybeInsertConstraintNode(Span::Build(3, 4, 7), t.to_token("XYZ")));
  ABSL_EXPECT_OK(
      ap.MaybeInsertConstraintNode(Span::Build(0, 0, 1), t.to_token("")));
  ABSL_EXPECT_OK(
      ap.MaybeInsertConstraintNode(Span::Build(0, 0, 2), t.to_token("AB")));
  ABSL_EXPECT_OK(
      ap.MaybeInsertConstraintNode(Span::Build(1, 1, 3), t.to_token("BBC")));
  ABSL_EXPECT_OK(
      ap.MaybeInsertConstraintNode(Span::Build(0, 0, 3), t.to_token("PQR")));
  ABSL_EXPECT_OK(
      ap.MaybeInsertConstraintNode(Span::Build(0, 0, 1), t.to_token("P")));
  ABSL_EXPECT_OK(
      ap.MaybeInsertConstraintNode(Span::Build(1, 1, 2), t.to_token("Q")));
  ABSL_EXPECT_OK(
      ap.MaybeInsertConstraintNode(Span::Build(2, 2, 3), t.to_token("R")));
  ABSL_EXPECT_OK(
      ap.MaybeInsertConstraintNode(Span::Build(3, 4, 7), t.to_token("PQR")));
  ABSL_EXPECT_OK(
      ap.MaybeInsertConstraintNode(Span::Build(3, 4, 7), t.to_token("")));
  ABSL_EXPECT_OK(
      ap.MaybeInsertConstraintNode(Span::Build(1, 1, 7), t.to_token("")));

  EXPECT_EQ(lattice.DebugString(),
            "abc ABC 0 3 INVALID ANNOTATION_MATCH\n"
            "a A 0 1 INVALID ANNOTATION_MATCH\n"
            "ab AB 0 2 UNK COMPOUND ANNOTATION_INSERTED\n"
            "abc PQR 0 3 UNK ANNOTATION_INSERTED\n"
            "a P 0 1 UNK ANNOTATION_INSERTED\n"
            "b B 1 2 INVALID ANNOTATION_MATCH\n"
            "bc BBC 1 3 UNK COMPOUND ANNOTATION_INSERTED\n"
            "b Q 1 2 UNK ANNOTATION_INSERTED\n"
            "bc ABC * 1 7 UNK COMPOUND ANNOTATION_INSERTED\n"
            "c C 2 3 INVALID ANNOTATION_MATCH\n"
            "c R 2 3 UNK ANNOTATION_INSERTED\n"
            "ABC X Y Z 3 7 INVALID ANNOTATION_MATCH\n"  // multiple nodes.
            "ABC PQR 3 7 UNK ANNOTATION_INSERTED\n");
}

TYPED_TEST_P(JapaneseAnnotationPopulatorTest,
             MaybeInsertConstraintNode_FuzzyMatchTest) {
  using Lattice = TypeParam;

  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(this->BuildDictionary(builder));

  Lattice lattice;
  ABSL_EXPECT_OK(lattice.SetText("せい絶"));

  // There is no node for 絶 by itself, so the only path through this lattice
  // is the full せい絶 node.
  InsertNode(lattice, 0, 0, 1, {"せ"});
  InsertNode(lattice, 0, 0, 2, {"せい"});
  InsertNode(lattice, 0, 0, 3, {"せーぜつ"});
  InsertNode(lattice, 1, 1, 2, {"い"});

  // せいぜつ should fuzzily match せーぜつ.
  Tokens t;
  auto ap = this->BuildAnnotationPopulator(&lattice);
  ABSL_EXPECT_OK(ap.MaybeInsertConstraintNode(Span::Build(0, 0, 3),
                                              t.to_token("せいぜつ")));

  EXPECT_EQ(lattice.DebugString(),
            "せ せ 0 1\n"
            "せい せい 0 2\n"
            "せい絶 せーぜつ 0 3 ANNOTATION_MATCH\n"
            "い い 1 2\n");
}

TYPED_TEST_P(JapaneseAnnotationPopulatorTest, MaybeInsertLiteralNodeTest) {
  using Lattice = TypeParam;

  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(this->BuildDictionary(builder));

  Lattice lattice;
  ABSL_EXPECT_OK(lattice.SetText("axyzb"));
  InsertNode(lattice, 0, 0, 1, {"A"});
  InsertNode(lattice, 1, 1, 2, {"X"});
  InsertNode(lattice, 1, 1, 3, {"XY"});
  InsertNode(lattice, 2, 2, 3, {"Y"});
  InsertNode(lattice, 2, 2, 4, {"YZ"});
  InsertNode(lattice, 3, 3, 4, {"Z"});
  InsertNode(lattice, 4, 4, 5, {"B"});

  Tokens t;
  ABSL_EXPECT_OK(
      this->BuildAnnotationPopulator(&lattice).MaybeInsertLiteralNode(
          Span::Build(1, 1, 4), t.to_token("DUMMY")));

  // Existing nodes for "xyz" become LITERAL nodes.
  EXPECT_EQ(lattice.DebugString(),
            "a A 0 1\n"
            "x X 1 2 PARTIAL LITERAL\n"
            "xy XY 1 3 PARTIAL LITERAL\n"
            "y Y 2 3 PARTIAL LITERAL\n"
            "yz YZ 2 4 PARTIAL LITERAL\n"
            "z Z 3 4 PARTIAL LITERAL\n"
            "b B 4 5\n");
}

TYPED_TEST_P(JapaneseAnnotationPopulatorTest, MaybeInsertCompoundNodeTest) {
  using Lattice = TypeParam;

  JapaneseDictionaryBuilder builder;

  ABSL_EXPECT_OK(builder.Add("これ", "これ"));
  ABSL_EXPECT_OK(builder.Add("です", "です"));
  ABSL_EXPECT_OK(builder.Add("羽生", "はぶ"));
  ABSL_EXPECT_OK(builder.Add("羽生", "はにゅう"));
  ABSL_EXPECT_OK(builder.Add("羽", "はね"));
  ABSL_EXPECT_OK(builder.Add("羽", "は"));
  ABSL_EXPECT_OK(builder.Add("生", "なま"));
  ABSL_EXPECT_OK(builder.Add("生", "き"));
  ABSL_EXPECT_OK(builder.Add("生", "にゅう"));
  ABSL_EXPECT_OK(builder.Add("善治", "よしはる"));
  ABSL_EXPECT_OK(builder.Add("結", "ゆ"));
  ABSL_EXPECT_OK(builder.Add("弦", "づる"));
  ABSL_EXPECT_OK(builder.Add("結弦", "ゆづる"));

  ABSL_ASSERT_OK(this->BuildDictionary(builder));

  Tokens t;
  Lattice lattice;

  {
    ABSL_ASSERT_OK(this->PopulateLattice("これ羽生結弦です", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(2, 2, 6), t.to_token("はにゅうゆづる")));
    EXPECT_EQ(lattice.DebugString(),
              "これ これ 0 2\n"
              "羽 は 2 3 ANNOTATION_MATCH\n"
              "羽 はね 2 3 INVALID\n"
              "羽生 はぶ 2 4 INVALID\n"
              "羽生 はにゅう 2 4 ANNOTATION_MATCH\n"
              "生 き 3 4 INVALID\n"
              "生 なま 3 4 INVALID\n"
              "生 にゅう 3 4 ANNOTATION_MATCH\n"
              "結 ゆ 4 5 ANNOTATION_MATCH\n"
              "結弦 ゆづる 4 6 ANNOTATION_MATCH\n"
              "弦 づる 5 6 ANNOTATION_MATCH\n"
              "です です 6 8\n");
  }

  {
    ABSL_ASSERT_OK(this->PopulateLattice("これ 羽生結弦です", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(2, 3, 7), t.to_token("はにゅうゆづる")));
    EXPECT_EQ(lattice.DebugString(),
              "これ これ 0 2\n"
              "羽 は 2 4 ANNOTATION_MATCH\n"
              "羽 はね 2 4 INVALID\n"
              "羽生 はぶ 2 5 INVALID\n"
              "羽生 はにゅう 2 5 ANNOTATION_MATCH\n"
              "生 き 4 5 INVALID\n"
              "生 なま 4 5 INVALID\n"
              "生 にゅう 4 5 ANNOTATION_MATCH\n"
              "結 ゆ 5 6 ANNOTATION_MATCH\n"
              "結弦 ゆづる 5 7 ANNOTATION_MATCH\n"
              "弦 づる 6 7 ANNOTATION_MATCH\n"
              "です です 7 9\n");
  }

  {
    ABSL_ASSERT_OK(this->PopulateLattice("羽生善治", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 4), t.to_token("はぶよしはる")));
    EXPECT_EQ(lattice.DebugString(),
              "羽 は 0 1 INVALID PARTIALLY_ALIGNED\n"
              "羽 はね 0 1 INVALID\n"
              "羽生 はぶ 0 2 ANNOTATION_MATCH\n"
              "羽生 はにゅう 0 2 INVALID\n"
              "生 き 1 2 INVALID\n"
              "生 なま 1 2 INVALID\n"
              "生 にゅう 1 2 INVALID\n"
              "善治 よしはる 2 4 ANNOTATION_MATCH\n");
  }
}

TYPED_TEST_P(JapaneseAnnotationPopulatorTest, MaybeInsertCompoundNodeSilTest) {
  using Lattice = TypeParam;

  JapaneseDictionaryBuilder builder;

  ABSL_EXPECT_OK(builder.Add(".", "∅"));
  ABSL_EXPECT_OK(builder.Add(".", "sil-s"));
  ABSL_EXPECT_OK(builder.Add(".", "sil-m"));
  ABSL_EXPECT_OK(builder.Add(".", "どっと"));
  ABSL_EXPECT_OK(builder.Add("よ", "よ"));

  ABSL_ASSERT_OK(this->BuildDictionary(builder));

  Tokens t;
  Lattice lattice;

  {
    ABSL_ASSERT_OK(this->PopulateLattice(".よ", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 2), t.to_token("sil-mよ")));
    EXPECT_EQ(lattice.DebugString(),
              ". ∅ 0 1 INVALID PARTIALLY_ALIGNED\n"
              ". sil-m 0 1 ANNOTATION_MATCH\n"
              ". sil-s 0 1 INVALID\n"
              ". どっと 0 1 INVALID\n"
              "よ よ 1 2 ANNOTATION_MATCH\n");
  }

  // "sil" matches any sil.
  {
    ABSL_ASSERT_OK(this->PopulateLattice(".よ", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 2), t.to_token("silよ")));
    EXPECT_EQ(lattice.DebugString(),
              ". ∅ 0 1 INVALID\n"
              ". sil-m 0 1 ANY_SIL ANNOTATION_MATCH\n"
              ". sil-s 0 1 ANY_SIL ANNOTATION_MATCH\n"
              ". どっと 0 1 INVALID\n"
              "よ よ 1 2 ANNOTATION_MATCH\n");
  }

  // COMPOUND "sil" matches a sequence of sils.
  {
    ABSL_ASSERT_OK(this->PopulateLattice("..", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 2), t.to_token("sil")));
    EXPECT_EQ(lattice.DebugString(),
              ". ∅ 0 1 INVALID\n"
              ". sil-m 0 1 ANY_SIL ANNOTATION_MATCH\n"
              ". sil-s 0 1 ANY_SIL ANNOTATION_MATCH\n"
              ". どっと 0 1 INVALID\n"
              ". ∅ 1 2 INVALID\n"
              ". sil-m 1 2 ANY_SIL ANNOTATION_MATCH\n"
              ". sil-s 1 2 ANY_SIL ANNOTATION_MATCH\n"
              ". どっと 1 2 INVALID\n");
  }
}

TYPED_TEST_P(JapaneseAnnotationPopulatorTest,
             MaybeInsertCompoundNodeWithFuzzyMatchTest) {
  using Lattice = TypeParam;

  JapaneseDictionaryBuilder builder;
  ABSL_EXPECT_OK(builder.Add("エヴァ", "えばんげりおん"));
  ABSL_EXPECT_OK(builder.Add("色づく", "いろづく"));
  ABSL_EXPECT_OK(builder.Add("羽生", "はにゅー"));
  ABSL_EXPECT_OK(builder.Add("言う", "ゆー"));
  ABSL_EXPECT_OK(builder.Add("言う", "いう"));
  ABSL_ASSERT_OK(this->BuildDictionary(builder));

  Tokens t;
  Lattice lattice;

  {
    ABSL_EXPECT_OK(this->PopulateLattice("エヴァ", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 3), t.to_token("えゔぁんげりをん")));
    EXPECT_EQ(lattice.DebugString(),
              "エヴァ えばんげりおん 0 3 ANNOTATION_MATCH\n");
  }

  {
    Lattice lattice;
    ABSL_EXPECT_OK(this->PopulateLattice("色づく", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 3), t.to_token("いろずく")));
    EXPECT_EQ(lattice.DebugString(), "色づく いろづく 0 3 ANNOTATION_MATCH\n");
  }

  {
    ABSL_EXPECT_OK(this->PopulateLattice("羽生", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 2), t.to_token("はにゅう")));
    EXPECT_EQ(lattice.DebugString(), "羽生 はにゅー 0 2 ANNOTATION_MATCH\n");
  }

  {
    ABSL_EXPECT_OK(this->PopulateLattice("エヴァ羽生", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 5), t.to_token("えゔぁんげりをんはにゅう")));
    EXPECT_EQ(lattice.DebugString(),
              "エヴァ えばんげりおん 0 3 ANNOTATION_MATCH\n"
              "羽生 はにゅー 3 5 ANNOTATION_MATCH\n");
  }

  // Prefers higher scoring nodes.
  {
    ABSL_EXPECT_OK(this->PopulateLattice("言う言う", &lattice));
    auto ap = this->BuildAnnotationPopulator(&lattice);
    ABSL_EXPECT_OK(
        ap.MaybeInsertCompoundNode(Span::Build(0, 0, 2), t.to_token("いう")));
    ABSL_EXPECT_OK(
        ap.MaybeInsertCompoundNode(Span::Build(2, 2, 4), t.to_token("ゆー")));
    EXPECT_EQ(lattice.DebugString(),
              "言う いう 0 2 ANNOTATION_MATCH\n"
              "言う ゆー 0 2 INVALID\n"
              "言う いう 2 4 INVALID\n"
              "言う ゆー 2 4 ANNOTATION_MATCH\n");
  }
}

TYPED_TEST_P(JapaneseAnnotationPopulatorTest,
             MaybeInsertCompoundNodeSubnodesTest) {
  using Lattice = TypeParam;

  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(this->BuildDictionary(builder));

  Lattice lattice;
  ABSL_EXPECT_OK(lattice.SetText("18時ごろ"));
  InsertNode(lattice, 0, 0, 2, {"じゅー", "はち"});
  InsertNode(lattice, 0, 0, 2, {"いち", "はち"});
  InsertNode(lattice, 0, 0, 2, {"18"});
  InsertNode(lattice, 2, 2, 3, {"じ"});
  InsertNode(lattice, 2, 2, 3, {"とき"});
  InsertNode(lattice, 3, 3, 5, {"ごろ"});

  Tokens t;
  ABSL_EXPECT_OK(
      this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
          Span::Build(0, 0, 5), t.to_token("じゅーはちじごろ")));
  EXPECT_EQ(lattice.DebugString(),
            "18 じゅー はち 0 2 ANNOTATION_MATCH\n"
            "18 いち はち 0 2 INVALID\n"
            "18 18 0 2 INVALID\n"
            "時 じ 2 3 ANNOTATION_MATCH\n"
            "時 とき 2 3 INVALID\n"
            "ごろ ごろ 3 5 ANNOTATION_MATCH\n");
}

TYPED_TEST_P(JapaneseAnnotationPopulatorTest,
             MaybeInsertCompoundNodeIncompleteTest) {
  using Lattice = TypeParam;

  JapaneseDictionaryBuilder builder;

  ABSL_EXPECT_OK(builder.Add("羽生", "はにゅう"));
  ABSL_EXPECT_OK(builder.Add("羽", "は"));
  ABSL_EXPECT_OK(builder.Add("生", "なま"));
  ABSL_EXPECT_OK(builder.Add("生", "なま"));
  ABSL_EXPECT_OK(builder.Add("結", "けつ"));
  ABSL_EXPECT_OK(builder.Add("弦", "つる"));
  ABSL_EXPECT_OK(builder.Add("選手", "せんしゅ"));

  ABSL_ASSERT_OK(this->BuildDictionary(builder));

  Tokens t;
  Lattice lattice;

  {
    ABSL_EXPECT_OK(this->PopulateLattice("羽生結弦選手", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 6), t.to_token("はにゅうゆづるせんしゅ")));
    EXPECT_EQ(lattice.DebugString(),
              "羽 は 0 1 INVALID PARTIALLY_ALIGNED\n"
              "羽生 はにゅう 0 2 INVALID PARTIALLY_ALIGNED\n"
              "羽生結弦選手 はにゅうゆづるせんしゅ 0 6 UNK COMPOUND PARTIAL"
              " ANNOTATION_INSERTED\n"
              "生 なま 1 2 INVALID\n"
              "結 けつ 2 3 INVALID\n"
              "弦 つる 3 4 INVALID\n"
              "選手 せんしゅ 4 6 INVALID\n");
  }

  {
    ABSL_EXPECT_OK(this->PopulateLattice("羽生結弦結選手", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 7), t.to_token("はにゅうゆづるけつせんしゅ")));
    EXPECT_EQ(
        lattice.DebugString(),
        "羽 は 0 1 INVALID PARTIALLY_ALIGNED\n"
        "羽生 はにゅう 0 2 INVALID PARTIALLY_ALIGNED\n"
        "羽生結弦結選手 はにゅうゆづるけつせんしゅ 0 7 UNK COMPOUND PARTIAL"
        " ANNOTATION_INSERTED\n"
        "生 なま 1 2 INVALID\n"
        "結 けつ 2 3 INVALID\n"
        "弦 つる 3 4 INVALID\n"
        "結 けつ 4 5 INVALID\n"
        "選手 せんしゅ 5 7 INVALID\n");
  }

  {
    ABSL_EXPECT_OK(this->PopulateLattice("羽生東京東京東京選手", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 10), t.to_token("はにゅうゆづるせんしゅ")));
    EXPECT_EQ(lattice.DebugString(),
              "羽 は 0 1 INVALID PARTIALLY_ALIGNED\n"
              "羽生 はにゅう 0 2 INVALID PARTIALLY_ALIGNED\n"
              "羽生東京東京東京選手 はにゅうゆづるせんしゅ 0 10"
              " UNK COMPOUND PARTIAL ANNOTATION_INSERTED\n"
              "生 なま 1 2 INVALID\n"
              "東 * 2 3 UNK INVALID PARTIALLY_ALIGNED\n"
              "京 * 3 4 UNK INVALID PARTIALLY_ALIGNED\n"
              "東 * 4 5 UNK INVALID PARTIALLY_ALIGNED\n"
              "京 * 5 6 UNK INVALID PARTIALLY_ALIGNED\n"
              "東 * 6 7 UNK INVALID PARTIALLY_ALIGNED\n"
              "京 * 7 8 UNK INVALID PARTIALLY_ALIGNED\n"
              "選手 せんしゅ 8 10 INVALID\n");
  }

  {
    ABSL_EXPECT_OK(this->PopulateLattice("羽生東京選手", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 6), t.to_token("はにゅうゆづるせんしゅ")));
    EXPECT_EQ(lattice.DebugString(),
              "羽 は 0 1 INVALID PARTIALLY_ALIGNED\n"
              "羽生 はにゅう 0 2 INVALID PARTIALLY_ALIGNED\n"
              "羽生東京選手 はにゅうゆづるせんしゅ 0 6 UNK COMPOUND PARTIAL"
              " ANNOTATION_INSERTED\n"
              "生 なま 1 2 INVALID\n"
              "東 * 2 3 UNK INVALID PARTIALLY_ALIGNED\n"
              "京 * 3 4 UNK INVALID PARTIALLY_ALIGNED\n"
              "選手 せんしゅ 4 6 INVALID\n");
  }
}

TYPED_TEST_P(JapaneseAnnotationPopulatorTest,
             MaybeInsertCompoundNodeDupPrefixTest) {
  using Lattice = TypeParam;

  JapaneseDictionaryBuilder builder;

  ABSL_EXPECT_OK(builder.Add("北", "きた"));
  ABSL_EXPECT_OK(builder.Add("北", "ほく"));
  // This entry shares the prefix with the next token.
  ABSL_EXPECT_OK(builder.Add("北", "きたの"));
  ABSL_EXPECT_OK(builder.Add("農大", "のうだい"));
  ABSL_EXPECT_OK(builder.Add("農", "のう"));
  ABSL_EXPECT_OK(builder.Add("大", "だい"));

  ABSL_ASSERT_OK(this->BuildDictionary(builder));

  Tokens t;
  Lattice lattice;

  {
    ABSL_EXPECT_OK(this->PopulateLattice("北農大", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 3), t.to_token("きたのうだい")));
    EXPECT_EQ(lattice.DebugString(),
              "北 きた 0 1 ANNOTATION_MATCH\n"
              "北 ほく 0 1 INVALID\n"
              "北 きたの 0 1 INVALID PARTIALLY_ALIGNED\n"
              "農 のう 1 2 ANNOTATION_MATCH\n"
              "農大 のうだい 1 3 ANNOTATION_MATCH\n"
              "大 だい 2 3 ANNOTATION_MATCH\n");
  }
}

TYPED_TEST_P(JapaneseAnnotationPopulatorTest,
             MaybeInsertCompoundNodeMatchesEmptyPronTest) {
  using Lattice = TypeParam;

  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(builder.Add("K", "けー"));
  ABSL_ASSERT_OK(builder.Add(".", "sil-m"));
  ABSL_ASSERT_OK(builder.Add(".", "∅"));
  ABSL_ASSERT_OK(builder.Add("1", "わん", {0}));
  ABSL_ASSERT_OK(builder.Add("1", "いち", {2}));

  ABSL_ASSERT_OK(this->BuildDictionary(builder));

  Tokens t;
  Lattice lattice;

  {
    ABSL_EXPECT_OK(this->PopulateLattice("K.1", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 3), t.to_token("けーわん")));
    EXPECT_EQ(lattice.DebugString(),
              "K けー 0 1 ANNOTATION_MATCH\n"
              ". ∅ 1 2 ANNOTATION_MATCH\n"
              ". sil-m 1 2 INVALID\n"
              "1 いち_2 2 3 INVALID INTEGER\n"
              "1 わん_1 2 3 ANNOTATION_MATCH DIGITS_EN\n");
  }

  // Same as above but explicit ∅ in the compound:
  {
    ABSL_EXPECT_OK(this->PopulateLattice("K.1", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 3), t.to_token("けー∅わん")));
    EXPECT_EQ(lattice.DebugString(),
              "K けー 0 1 ANNOTATION_MATCH\n"
              ". ∅ 1 2 ANNOTATION_MATCH\n"
              ". sil-m 1 2 INVALID\n"
              "1 いち_2 2 3 INVALID INTEGER\n"
              "1 わん_1 2 3 ANNOTATION_MATCH DIGITS_EN\n");
  }
}

TYPED_TEST_P(JapaneseAnnotationPopulatorTest,
             MaybeInsertCompoundNodeValidEmptyPronBacktrackingTest) {
  using Lattice = TypeParam;

  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(builder.Add("造作", "ぞーさ"));
  ABSL_ASSERT_OK(builder.Add("造作", "ぞーさく"));
  ABSL_ASSERT_OK(builder.Add("・", "∅"));
  ABSL_ASSERT_OK(builder.Add("内", "ない"));

  ABSL_ASSERT_OK(this->BuildDictionary(builder));

  Tokens t;
  Lattice lattice;

  {
    // {造作・内:ぞーさくない}
    ABSL_EXPECT_OK(this->PopulateLattice("造作・内", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 4), t.to_token("ぞーさくない")));
    EXPECT_EQ(lattice.DebugString(),
              "造作 ぞーさ 0 2 INVALID PARTIALLY_ALIGNED\n"
              "造作 ぞーさく 0 2 ANNOTATION_MATCH\n"
              "・ ∅ 2 3 ANNOTATION_MATCH\n"
              "内 ない 3 4 ANNOTATION_MATCH\n");
  }
}

TYPED_TEST_P(JapaneseAnnotationPopulatorTest,
             MaybeInsertCompoundNodeMatchesStarNodeMatchesEmptyPronTest) {
  using Lattice = TypeParam;

  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(builder.Add("a", "えー"));
  ABSL_ASSERT_OK(builder.Add("b", "びー"));

  ABSL_ASSERT_OK(this->BuildDictionary(builder));

  Tokens t;
  Lattice lattice;

  {
    // {a・b:えーびー}
    ABSL_EXPECT_OK(this->PopulateLattice("a・b", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 3), t.to_token("えーびー")));
    EXPECT_EQ(lattice.DebugString(),
              "a えー 0 1 ANNOTATION_MATCH\n"
              "・ ∅ 1 2 UNK ANNOTATION_MATCH\n"
              "b びー 2 3 ANNOTATION_MATCH\n");
  }

  // Same as above but explicit ∅ in the compound:
  {
    ABSL_EXPECT_OK(this->PopulateLattice("a・b", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 3), t.to_token("えー∅びー")));
    EXPECT_EQ(lattice.DebugString(),
              "a えー 0 1 ANNOTATION_MATCH\n"
              "・ ∅ 1 2 UNK ANNOTATION_MATCH\n"
              "b びー 2 3 ANNOTATION_MATCH\n");
  }

  // Standalone explicit ∅ on a * OOV node (e.g. †{}):
  {
    ABSL_EXPECT_OK(this->PopulateLattice("†", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 1), t.to_token("∅")));
    EXPECT_EQ(lattice.DebugString(), "† ∅ 0 1 UNK ANNOTATION_MATCH\n");
  }

  // Trailing explicit ∅ on a * OOV node:
  {
    ABSL_EXPECT_OK(this->PopulateLattice("a・", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 2), t.to_token("えー∅")));
    EXPECT_EQ(lattice.DebugString(),
              "a えー 0 1 ANNOTATION_MATCH\n"
              "・ ∅ 1 2 UNK ANNOTATION_MATCH\n");
  }

  // Accented compound with explicit ∅ on a * OOV node:
  {
    ABSL_EXPECT_OK(this->PopulateLattice("a・b", &lattice));
    const Token accented = ParseTextProtoOrDie(R"pb(
      pron_parts {
        pron: "えー∅びー"
        accent { begin_group: true type: 3 }
      }
    )pb");
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 3), t.to_token(accented)));
    EXPECT_EQ(lattice.DebugString(),
              "a えー 0 1 ANNOTATION_MATCH\n"
              "・ ∅ 1 2 UNK ANNOTATION_MATCH\n"
              "b びー 2 3 ANNOTATION_MATCH\n");
  }
}

TYPED_TEST_P(JapaneseAnnotationPopulatorTest,
             MaybeInsertCompoundNodeWithStarSuffixTest) {
  using Lattice = TypeParam;

  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(builder.Add("hello", "はろー"));
  ABSL_ASSERT_OK(builder.Add("hello", "はろ"));
  ABSL_ASSERT_OK(builder.Add(".", "sil-m"));
  ABSL_ASSERT_OK(builder.Add(".", "∅"));

  ABSL_ASSERT_OK(this->BuildDictionary(builder));

  Tokens t;
  Lattice lattice;

  // {hello:はろ} node should be invalid with the "はろー*" constraint.
  {
    ABSL_EXPECT_OK(this->PopulateLattice("hello.", &lattice));
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MaybeInsertCompoundNode(
            Span::Build(0, 0, 6), t.to_token("はろー*")));
    EXPECT_EQ(lattice.DebugString(),
              "hello はろ 0 5 INVALID PARTIALLY_ALIGNED\n"
              "hello はろー 0 5 ANNOTATION_MATCH\n"
              ". ∅ 5 6 PARTIAL LITERAL\n"
              ". sil-m 5 6 PARTIAL LITERAL\n");
  }
}

TYPED_TEST_P(JapaneseAnnotationPopulatorTest, MatchCompoundPreferTagsTest) {
  using Lattice = TypeParam;

  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(builder.AddWithTags("!", "かんたんふ", {Token::TAG_VERBATIM}));
  ABSL_ASSERT_OK(builder.Add("!", "sil-m"));
  ABSL_ASSERT_OK(builder.Add(".", "sil-m"));
  ABSL_ASSERT_OK(builder.Add(".", "∅"));

  ABSL_ASSERT_OK(this->BuildDictionary(builder));

  Lattice lattice;

  {
    ABSL_EXPECT_OK(this->PopulateLattice("!.", &lattice));
    Token token;
    token.set_surface("!.");
    token.set_token_type(Token::COMPOUND_PREFER_TAGS);
    token.add_tags(Token::TAG_VERBATIM);
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice).MatchCompoundPreferTags(
            Span::Build(0, 0, 2), token));
    EXPECT_EQ(lattice.DebugString(),
              "! sil-m 0 1 INVALID\n"
              "! かんたんふ 0 1\n"
              ". ∅ 1 2\n"
              ". sil-m 1 2\n");
  }
}

TYPED_TEST_P(JapaneseAnnotationPopulatorTest,
             MatchCompoundPreferTagsLeadingWhitespaceTest) {
  using Lattice = TypeParam;

  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(builder.Add("2", "に"));
  ABSL_ASSERT_OK(builder.Add("A", "あ"));
  ABSL_ASSERT_OK(builder.AddWithTags("A", "えー", {Token::TAG_VERBATIM}));

  ABSL_ASSERT_OK(this->BuildDictionary(builder));

  Lattice lattice;
  {
    AnnotatedSentence annotation;
    {
      Token& two = *annotation.add_tokens();
      two.set_surface("2");
      two.set_token_type(Token::COMPOUND);
    }
    {
      Token& a = *annotation.add_tokens();
      a.set_surface("A");
      a.set_token_type(Token::COMPOUND_PREFER_TAGS);
      a.add_tags(Token::TAG_VERBATIM);
      a.set_has_preceding_space(true);
    }
    ABSL_EXPECT_OK(
        this->BuildAnnotationPopulator(&lattice, &annotation).Populate());
    EXPECT_EQ(lattice.DebugString(),
              "2 に_1 0 1 INTEGER\n"
              "2 にー_1 0 1 UNK DIGITS\n"
              "2 つー_1 0 1 UNK DIGITS_EN\n"
              "A あ 1 3 INVALID\n"
              "A えー 1 3\n");
  }
}

TEST(SentenceHasConstraintTest, Basic) {
  AnnotatedSentence s;
  EXPECT_TRUE(SentenceHasConstraint(s));

  // No pron:
  auto* token = s.add_tokens();
  token->set_surface("test");
  token->set_token_type(Token::COMPOUND);
  EXPECT_FALSE(SentenceHasConstraint(s));

  // Empty pron:
  auto* pron_part = token->add_pron_parts();
  EXPECT_FALSE(SentenceHasConstraint(s));

  // Unknown (*) pron:
  pron_part->set_pron(kUnkPron);
  EXPECT_FALSE(SentenceHasConstraint(s));

  pron_part->set_pron("test");
  EXPECT_TRUE(SentenceHasConstraint(s));

  auto* token2 = s.add_tokens();
  token2->set_surface("test");
  token2->set_token_type(Token::COMPOUND);
  EXPECT_TRUE(SentenceHasConstraint(s));

  // Still valid even if the first token has no/empty/unknown pron.
  pron_part->set_pron(kUnkPron);
  EXPECT_TRUE(SentenceHasConstraint(s));

  pron_part->clear_pron();
  EXPECT_TRUE(SentenceHasConstraint(s));

  token->clear_pron_parts();
  EXPECT_TRUE(SentenceHasConstraint(s));
}

REGISTER_TYPED_TEST_SUITE_P(
    JapaneseAnnotationPopulatorTest, MatchOrInsertFromAnnotationTest,
    MaybeInsertConstraintNodeTest, MaybeInsertConstraintNode_FuzzyMatchTest,
    MaybeInsertLiteralNodeTest, MaybeInsertCompoundNodeTest,
    MaybeInsertCompoundNodeSilTest, MaybeInsertCompoundNodeWithFuzzyMatchTest,
    MaybeInsertCompoundNodeSubnodesTest, MaybeInsertCompoundNodeIncompleteTest,
    MaybeInsertCompoundNodeDupPrefixTest,
    MaybeInsertCompoundNodeMatchesEmptyPronTest,
    MaybeInsertCompoundNodeValidEmptyPronBacktrackingTest,
    MaybeInsertCompoundNodeMatchesStarNodeMatchesEmptyPronTest,
    MaybeInsertCompoundNodeWithStarSuffixTest, MatchCompoundPreferTagsTest,
    MatchCompoundPreferTagsLeadingWhitespaceTest);

INSTANTIATE_TYPED_TEST_SUITE_P(Mecab, JapaneseAnnotationPopulatorTest,
                               JapaneseLatticeMecab);

INSTANTIATE_TYPED_TEST_SUITE_P(Mecari, JapaneseAnnotationPopulatorTest,
                               JapaneseLatticeMecari);

INSTANTIATE_TYPED_TEST_SUITE_P(MecariPronOnly, JapaneseAnnotationPopulatorTest,
                               JapaneseLatticeMecariPronOnly);

}  // namespace
}  // namespace mecari
