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

#include <initializer_list>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "absl/status/status_matchers.h"
#include "absl/strings/string_view.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "gloop/util/task/status_matchers.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "mecari/base_japanese_lattice.h"
#include "mecari/base_japanese_node.h"
#include "mecari/char_category/japanese_char_categories.h"
#include "mecari/corpus.pb.h"
#include "mecari/japanese_lattice_populator_resources.h"
#include "mecari/lexicon/builder/japanese_dictionary_builder.h"
#include "mecari/lexicon/builder/japanese_lexicon_builder.h"
#include "mecari/lexicon/japanese_lexicon.h"
#include "mecari/pron_type.h"
#include "mecari/span.h"
#include "mecari/testing/mock_japanese_transliterator.h"
#include "protobuf-matchers/protocol-buffer-matchers.h"
#include "subako_nlp/unicode/unicode_string.h"

namespace mecari {
namespace {

using Node = BaseJapaneseNode<BaseJapaneseSubNode>;
using Allocator = BaseJapaneseLatticeAllocator<Node>;
class Lattice : public BaseJapaneseLattice<Lattice, Node, Allocator> {};

class JapaneseLatticePopulatorTest : public ::testing::Test {
 protected:
  void BuildDictionary(const JapaneseDictionaryBuilder& builder) {
    dictionary_fbb_.Reset();
    const auto dict_data_offset = builder.Build(&dictionary_fbb_).value();
    dictionary_.emplace(
        HamlexJapaneseLexicon::From(
            flatbuffers::GetTemporaryPointer(dictionary_fbb_, dict_data_offset))
            .value());
  }

  JapaneseLatticePopulator<Lattice> MakePopulator(
      Lattice* lattice, PronType pron_type = PronType::kProns) {
    return JapaneseLatticePopulator<Lattice>(
        JapaneseLatticePopulatorResources{
            &*dictionary_,
            /*suffix_word_verbalizer=*/nullptr,
            /*monetary_data=*/nullptr,
            /*time_zone_data=*/nullptr, mock_transliterator_.get(), pron_type},
        lattice);
  }

  void MockTransliterations(
      std::initializer_list<std::pair<absl::string_view,
                                      std::initializer_list<absl::string_view>>>
          transliterations) {
    mock_transliterator_ =
        std::make_unique<MockTransliterator>(transliterations);
  }

 private:
  std::optional<HamlexJapaneseLexicon> dictionary_;
  std::unique_ptr<MockTransliterator> mock_transliterator_ =
      std::make_unique<MockTransliterator>();
  flatbuffers::FlatBufferBuilder dictionary_fbb_;
};

TEST_F(JapaneseLatticePopulatorTest, IsValidNodeTest) {
  Lattice lattice;
  JapaneseLatticePopulator<Lattice> populator(
      JapaneseLatticePopulatorResources{}, &lattice);

  ABSL_ASSERT_OK(lattice.SetText(""));
  populator.PopulateValidBoundaries();

  ABSL_ASSERT_OK(lattice.SetText("新橋10"));
  populator.PopulateValidBoundaries();
  EXPECT_TRUE(populator.IsValidNode(Span::Build(0, 0, 1)));   // 新
  EXPECT_TRUE(populator.IsValidNode(Span::Build(0, 0, 2)));   // 新橋
  EXPECT_FALSE(populator.IsValidNode(Span::Build(2, 2, 3)));  // 1
  EXPECT_TRUE(populator.IsValidNode(Span::Build(2, 2, 4)));   // 10

  ABSL_ASSERT_OK(lattice.SetText("BlockAttack"));
  populator.PopulateValidBoundaries();
  EXPECT_TRUE(populator.IsValidNode(Span::Build(0, 0, 5)));   // Block
  EXPECT_TRUE(populator.IsValidNode(Span::Build(5, 5, 11)));  // Attack
  EXPECT_TRUE(populator.IsValidNode(Span::Build(0, 0, 11)));  // BlockAttack

  ABSL_ASSERT_OK(lattice.SetText("5²"));
  populator.PopulateValidBoundaries();
  EXPECT_TRUE(populator.IsValidNode(Span::Build(0, 0, 1)));  // 5
  EXPECT_TRUE(populator.IsValidNode(Span::Build(1, 1, 2)));  // ²

  ABSL_ASSERT_OK(lattice.SetText(".."));
  populator.PopulateValidBoundaries();
  EXPECT_TRUE(populator.IsValidNode(Span::Build(0, 0, 1)));  // .
  EXPECT_TRUE(populator.IsValidNode(Span::Build(1, 1, 2)));  // .

  ABSL_ASSERT_OK(lattice.SetText("Ab"));
  populator.PopulateValidBoundaries();
  EXPECT_FALSE(populator.IsValidNode(Span::Build(0, 0, 1)));  // A
  EXPECT_FALSE(populator.IsValidNode(Span::Build(1, 1, 2)));  // b

  ABSL_ASSERT_OK(lattice.SetText("helloworld"));
  lattice.SetBoundaryConstraint(5, Lattice::BOUNDARY_SPLIT);
  populator.PopulateValidBoundaries();
  EXPECT_FALSE(populator.IsValidNode(Span::Build(0, 0, 1)));  // h
  EXPECT_FALSE(populator.IsValidNode(Span::Build(0, 0, 4)));  // hell
  EXPECT_TRUE(populator.IsValidNode(Span::Build(0, 0, 5)));   // hello
  EXPECT_FALSE(populator.IsValidNode(Span::Build(5, 5, 7)));  // ow
  EXPECT_TRUE(populator.IsValidNode(Span::Build(5, 5, 10)));  // world

  // Boundary between decimal digits of different scripts is allowed.
  ABSL_ASSERT_OK(lattice.SetText("૨5"));
  populator.PopulateValidBoundaries();
  EXPECT_TRUE(populator.IsValidNode(Span::Build(0, 0, 1)));
  EXPECT_TRUE(populator.IsValidNode(Span::Build(1, 1, 2)));

  ABSL_ASSERT_OK(lattice.SetText("きょうと"));
  populator.PopulateValidBoundaries();
  EXPECT_TRUE(populator.IsValidNode(Span::Build(0, 0, 2)));   // きょ
  EXPECT_FALSE(populator.IsValidNode(Span::Build(0, 0, 1)));  // き
  EXPECT_FALSE(populator.IsValidNode(Span::Build(1, 1, 3)));  // ょう

  ABSL_ASSERT_OK(lattice.SetText("キョウト"));
  populator.PopulateValidBoundaries();
  EXPECT_TRUE(populator.IsValidNode(Span::Build(0, 0, 2)));   // キョ
  EXPECT_FALSE(populator.IsValidNode(Span::Build(0, 0, 1)));  // キ
  EXPECT_FALSE(populator.IsValidNode(Span::Build(1, 1, 3)));  // ョウ

  // "き" => "ョ" is valid.
  ABSL_ASSERT_OK(lattice.SetText("きョウト"));
  populator.PopulateValidBoundaries();
  EXPECT_TRUE(populator.IsValidNode(Span::Build(0, 0, 2)));  // きョ
  EXPECT_TRUE(populator.IsValidNode(Span::Build(0, 0, 1)));  // き
  EXPECT_TRUE(populator.IsValidNode(Span::Build(1, 1, 3)));  // ョウ

  ABSL_ASSERT_OK(lattice.SetText("き ょうと"));
  populator.PopulateValidBoundaries();
  EXPECT_TRUE(populator.IsValidNode(Span::Build(0, 0, 1)));  // き
  EXPECT_TRUE(populator.IsValidNode(Span::Build(1, 2, 4)));  // _ょう

  ABSL_ASSERT_OK(lattice.SetText("ょう"));
  populator.PopulateValidBoundaries();
  EXPECT_TRUE(populator.IsValidNode(Span::Build(0, 0, 2)));  // ょう
}

TEST_F(JapaneseLatticePopulatorTest, Populate) {
  MockTransliterator mock_transliterator({});

  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(builder.Add("a", "あ"));
  BuildDictionary(builder);

  Lattice lattice;
  ABSL_ASSERT_OK(lattice.SetText("aぉぃ"));
  ABSL_ASSERT_OK(MakePopulator(&lattice).PopulateNodes());
  EXPECT_EQ(lattice.DebugString(),
            "a あ 0 1\n"
            "ぉぃ ぉぃ 1 3 UNK\n");

  ABSL_ASSERT_OK(lattice.SetText("ぉゖぉ"));
  ABSL_ASSERT_OK(MakePopulator(&lattice).PopulateNodes());
  EXPECT_EQ(lattice.DebugString(),
            "ぉ ぉ 0 1 UNK\n"
            "ゖぉ けぉ 1 3 UNK\n");
}

TEST_F(JapaneseLatticePopulatorTest, RemoveInvalidGeminateEdges) {
  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(builder.Add("ニツ", "にっ"));
  ABSL_ASSERT_OK(builder.Add("ニ", "に"));
  ABSL_ASSERT_OK(builder.Add("池", "ち"));
  ABSL_ASSERT_OK(builder.Add("池", "いけ"));
  // ツ{つ} will be populated by fallback.
  BuildDictionary(builder);

  {
    Lattice lattice;
    ABSL_ASSERT_OK(lattice.SetText("ニツ池"));
    auto populator = MakePopulator(&lattice);
    ABSL_ASSERT_OK(populator.PopulateNodes());
    ABSL_ASSERT_OK(populator.PostProcess());
    EXPECT_EQ(lattice.DebugString(),
              "ニ に 0 1\n"
              "ニツ にっ 0 2\n"
              "ツ つ 1 2 UNK\n"
              "池 ち 2 3\n"
              "池 いけ 2 3 <- ツ つ\n");
  }

  // Sentence-final geminate
  {
    Lattice lattice;
    ABSL_ASSERT_OK(lattice.SetText("ニツ"));
    auto populator = MakePopulator(&lattice);
    ABSL_ASSERT_OK(populator.PopulateNodes());
    ABSL_ASSERT_OK(populator.PostProcess());
    EXPECT_EQ(lattice.DebugString(),
              "ニ に 0 1\n"
              "ツ つ 1 2 UNK\n");
  }
}

TEST_F(JapaneseLatticePopulatorTest,
       RemoveInvalidGeminateEdges_SurfaceGeminate) {
  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(builder.Add("ニッ", "にっ"));
  ABSL_ASSERT_OK(builder.Add("ニッ", "にー"));
  BuildDictionary(builder);

  // Geminate indicated in text is not removed
  Lattice lattice;
  ABSL_ASSERT_OK(lattice.SetText("ニッ"));
  auto populator = MakePopulator(&lattice);
  ABSL_ASSERT_OK(populator.PopulateNodes());
  ABSL_ASSERT_OK(populator.PostProcess());
  EXPECT_EQ(lattice.DebugString(),
            "ニッ にっ 0 2\n"
            "ニッ にー 0 2\n");
}

TEST_F(JapaneseLatticePopulatorTest,
       RemoveInvalidGeminateEdgesPreservesPassthroughNode) {
  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(builder.Add("あっ", "あっ"));
  ABSL_ASSERT_OK(builder.Add("-", "∅"));
  ABSL_ASSERT_OK(builder.Add("あ", "あ"));
  BuildDictionary(builder);

  // Mid-sentence passthrough node ending in っ before a vowel-initial node.
  {
    Lattice lattice;
    ABSL_ASSERT_OK(lattice.SetText("あっ-あ"));
    auto populator = MakePopulator(&lattice);
    ABSL_ASSERT_OK(populator.PopulateNodes());
    for (auto& node : lattice.each_begin_node_in(0, 3)) {
      if (node.end() <= 3) node.add_attribute(Node::INVALID_NODE);
    }
    Node* passthrough = lattice.Insert(Span::Build(0, 0, 3));
    passthrough->add_attribute(Node::PASSTHROUGH_NODE | Node::PARTIAL_NODE |
                               Node::LITERAL_NODE | Node::UNK_NODE);
    passthrough->add_pron("あっ");

    ABSL_ASSERT_OK(populator.PostProcess());
    ASSERT_EQ(lattice.begin_nodes(3).size(), 1);
    EXPECT_TRUE(lattice.has_edge(passthrough, lattice.begin_nodes(3)[0]));
  }

  // Sentence-final passthrough node ending in っ.
  {
    Lattice lattice;
    ABSL_ASSERT_OK(lattice.SetText("あっ-"));
    auto populator = MakePopulator(&lattice);
    ABSL_ASSERT_OK(populator.PopulateNodes());
    for (auto& node : lattice.each_begin_node_in(0, 3)) {
      if (node.end() <= 3) node.add_attribute(Node::INVALID_NODE);
    }
    Node* passthrough = lattice.Insert(Span::Build(0, 0, 3));
    passthrough->add_attribute(Node::PASSTHROUGH_NODE | Node::PARTIAL_NODE |
                               Node::LITERAL_NODE | Node::UNK_NODE);
    passthrough->add_pron("あっ");

    ABSL_ASSERT_OK(populator.PostProcess());
    bool found_passthrough = false;
    for (const Node* node : lattice.end_nodes(3)) {
      if (node == passthrough) found_passthrough = true;
    }
    EXPECT_TRUE(found_passthrough);
  }
}

TEST_F(JapaneseLatticePopulatorTest,
       RemoveInvalidGeminateEdgesIgnoresInvalidNodes) {
  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(builder.Add("ニツ", "にっ"));
  ABSL_ASSERT_OK(builder.Add("ニ", "に"));
  ABSL_ASSERT_OK(builder.Add("池", "いけ"));
  BuildDictionary(builder);

  // When the only non-geminate alternative at a boundary is INVALID_NODE, do
  // not sever the edge from the sole valid geminate node.
  {
    Lattice lattice;
    ABSL_ASSERT_OK(lattice.SetText("ニツ池"));
    auto populator = MakePopulator(&lattice);
    ABSL_ASSERT_OK(populator.PopulateNodes());
    for (Node* node : lattice.end_nodes(2)) {
      if (node->concat_pron() != "にっ") {
        node->add_attribute(Node::INVALID_NODE);
      }
    }
    ABSL_ASSERT_OK(populator.PostProcess());
    EXPECT_EQ(lattice.DebugString(),
              "ニ に 0 1\n"
              "ニツ にっ 0 2\n"
              "ツ つ 1 2 UNK INVALID\n"
              "池 いけ 2 3\n");
  }

  // Sentence-final: when the only non-geminate alternative is INVALID_NODE, do
  // not delete the sole valid geminate node.
  {
    Lattice lattice;
    ABSL_ASSERT_OK(lattice.SetText("ニツ"));
    auto populator = MakePopulator(&lattice);
    ABSL_ASSERT_OK(populator.PopulateNodes());
    for (Node* node : lattice.end_nodes(2)) {
      if (node->concat_pron() != "にっ") {
        node->add_attribute(Node::INVALID_NODE);
      }
    }
    ABSL_ASSERT_OK(populator.PostProcess());
    EXPECT_EQ(lattice.DebugString(),
              "ニ に 0 1\n"
              "ニツ にっ 0 2\n"
              "ツ つ 1 2 UNK INVALID\n");
  }
}

TEST_F(JapaneseLatticePopulatorTest, CaseFoldedMatch) {
  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(builder.Add("IT", "いっと"));
  ABSL_ASSERT_OK(builder.Add("it's", "いっつ"));
  ABSL_ASSERT_OK(builder.Add("'", "くぉーと"));
  ABSL_ASSERT_OK(builder.Add("s", "えす"));
  BuildDictionary(builder);

  // The existence of "IT" in the dictionary shouldn't prevent "it's" from
  // matching.
  Lattice lattice;
  ABSL_ASSERT_OK(lattice.SetText("IT'S"));
  ABSL_ASSERT_OK(MakePopulator(&lattice).PopulateNodes());
  EXPECT_EQ(lattice.DebugString(),
            "IT いっと 0 2\n"
            "IT'S いっつ 0 4\n"
            "' くぉーと 2 3\n"
            "S えす 3 4\n");
}

TEST_F(JapaneseLatticePopulatorTest, QuoteOOv) {
  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(builder.Add("L", "える"));
  ABSL_ASSERT_OK(builder.Add("'", "くぉーと"));
  ABSL_ASSERT_OK(builder.Add("Innocent", "いのせんと"));
  BuildDictionary(builder);

  MockTransliterations({{"L'Innocent", {"りのせんと"}}});

  // Transliteration should happen because the unknown span is case-sensitive
  // and contains a single quote (').
  Lattice lattice;
  ABSL_ASSERT_OK(lattice.SetText("L'Innocent"));
  ABSL_ASSERT_OK(MakePopulator(&lattice).PopulateNodes());
  EXPECT_EQ(lattice.DebugString(),
            "L える 0 1\n"
            "L'Innocent りのせんと_3 0 10 UNK ASWD\n"
            "' くぉーと 1 2\n"
            "Innocent いのせんと 2 10\n");
}

TEST_F(JapaneseLatticePopulatorTest, IterationMark) {
  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(builder.Add("山", "やま"));
  ABSL_ASSERT_OK(builder.Add("山", "さん"));
  ABSL_ASSERT_OK(builder.Add("々", "∅"));
  BuildDictionary(builder);

  Lattice lattice;
  ABSL_ASSERT_OK(lattice.SetText("山々"));
  ABSL_ASSERT_OK(MakePopulator(&lattice).PopulateNodes());
  EXPECT_EQ(lattice.DebugString(),
            "山 さん 0 1\n"
            "山 やま 0 1\n"
            "々 ∅ 1 2\n"
            "々 さん 1 2 <- 山 さん\n"
            "々 やま 1 2 <- 山 やま\n");
}

TEST_F(JapaneseLatticePopulatorTest, LseqInUrl) {
  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(builder.Add("google", "ぐーぐる"));
  ABSL_ASSERT_OK(builder.Add(".", "どっと"));
  ABSL_ASSERT_OK(builder.Add("com", "こむ"));
  ABSL_ASSERT_OK(builder.Add("/", "すらっしゅ"));
  BuildDictionary(builder);

  Lattice lattice;
  ABSL_ASSERT_OK(lattice.SetText("google.com/abcdefghijklmnop"));
  MockTransliterations({{"abcdefghijklmnop", {"あああ"}}});
  ABSL_ASSERT_OK(MakePopulator(&lattice).PopulateNodes());
  EXPECT_EQ(lattice.DebugString(),
            "google ぐーぐる 0 6\n"
            ". どっと 6 7\n"
            "com こむ 7 10\n"
            "/ すらっしゅ 10 11\n"
            "abcdefghijklmnop あああ_1 11 27 UNK ASWD\n"
            "abcdefghijklmnop えー_1 びー_1 しー_1 でぃー_1 いー_1 えふ_1"
            " じー_1 えいち_1 あい_1 じぇー_1 けー_1 える_1 えむ_1 えぬ_1"
            " おー_1 ぴー_1 11 27 UNK LSEQ\n");
}

TEST_F(JapaneseLatticePopulatorTest, GeminateFollowing) {
  // Tests that っ is allowed to be at the start of the following word.
  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(builder.Add("こんにちは", "こんにちわ"));
  ABSL_ASSERT_OK(builder.Add("こんにち", "こんにち"));
  ABSL_ASSERT_OK(builder.Add("は", "は"));
  ABSL_ASSERT_OK(builder.Add("って", "って"));
  BuildDictionary(builder);

  Lattice lattice;
  ABSL_ASSERT_OK(lattice.SetText("こんにちはって"));
  ABSL_ASSERT_OK(MakePopulator(&lattice).PopulateNodes());

  EXPECT_EQ(lattice.DebugString(),
            "こんにち こんにち 0 4\n"
            "こんにちは こんにちわ 0 5\n"
            "は は 4 5\n"
            "って って 5 7\n");
}

TEST_F(JapaneseLatticePopulatorTest, Bug_238859141_1) {
  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(builder.Add("ツ", "つ"));
  ABSL_ASSERT_OK(builder.Add("y", "わい"));
  ABSL_ASSERT_OK(builder.Add("4", "よん"));
  BuildDictionary(builder);

  MockTransliterations({{"ży", {"じー"}}, {"૮૨", {}}});

  Lattice lattice;
  ABSL_ASSERT_OK(lattice.SetText("ツ y૮૨4ży"));
  ABSL_ASSERT_OK(MakePopulator(&lattice).PopulateNodes());

  // It is OK to change the expectation here if the valid boundary mechanism
  // changes. What we're testing here is:
  //
  // 1. This does not cause an infinite loop.
  // 2. A traversable lattice is produced.
  EXPECT_EQ(lattice.DebugString(),
            "ツ つ 0 1\n"
            "y わい 1 3\n"
            "૮૨ * 3 5 UNK\n"
            "4 よん_1 5 6 INTEGER\n"
            "4 ふぉー_1 5 6 UNK DIGITS_EN\n"
            "ży じー_1 6 8 UNK ASWD\n");
}

TEST_F(JapaneseLatticePopulatorTest, Bug_238859141_2) {
  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(builder.Add("o", "おー"));
  BuildDictionary(builder);

  MockTransliterations({{"٩", {}}, {"๑", {}}, {"۶", {}}});

  Lattice lattice;
  ABSL_ASSERT_OK(lattice.SetText("٩ ๑ o ๑ ۶"));
  ABSL_ASSERT_OK(MakePopulator(&lattice).PopulateNodes());

  // It is OK to change the expectation here if the valid boundary mechanism
  // changes. What we're testing here is:
  //
  // 1. This does not cause an infinite loop.
  // 2. A traversable lattice is produced.
  EXPECT_EQ(lattice.DebugString(),
            "٩ * 0 1 UNK\n"
            "๑ * 1 3 UNK\n"
            "o おー 3 5\n"
            "๑ * 5 7 UNK\n"
            "۶ * 7 9 UNK\n");
}

TEST(ShouldAttemptTransliterationTest, BasicTest) {
  ABSL_ASSERT_OK_AND_ASSIGN(subako_nlp::UnicodeString text,
                            subako_nlp::UnicodeString::FromUTF8("ABC 123"));
  JapaneseCharacterCategories categories{text};
  EXPECT_TRUE(ShouldAttemptTransliteration(categories, 0, 3));
  EXPECT_FALSE(ShouldAttemptTransliteration(categories, 4, 7));
}

TEST_F(JapaneseLatticePopulatorTest, MakeConnected_SimpleTest) {
  Lattice lattice;
  ABSL_ASSERT_OK_AND_ASSIGN(
      const HamlexJapaneseLexicon lexicon,
      BuildHamlexJapaneseLexicon(mecari::TextDictionary::default_instance()));
  JapaneseLatticePopulator<Lattice> populator(
      JapaneseLatticePopulatorResources{&lexicon}, &lattice);
  ABSL_ASSERT_OK(lattice.SetText("ABC"));
  // Force a split before "C"
  lattice.SetBoundaryConstraint(2, Lattice::BOUNDARY_SPLIT);
  populator.PopulateValidBoundaries();
  lattice.Insert(0, 2)->set_pron("あーびー");  // AB

  ABSL_ASSERT_OK(populator.MakeTraversable());
  EXPECT_EQ(lattice.DebugString(),
            "AB あーびー 0 2\n"
            "C しー_1 2 3 UNK LSEQ\n");
}

TEST_F(JapaneseLatticePopulatorTest,
       MakeConnected_ExplicitlyAllowedBoundaryTest) {
  Lattice lattice;
  ABSL_ASSERT_OK_AND_ASSIGN(
      const HamlexJapaneseLexicon lexicon,
      BuildHamlexJapaneseLexicon(mecari::TextDictionary::default_instance()));
  JapaneseLatticePopulator<Lattice> populator(
      JapaneseLatticePopulatorResources{&lexicon}, &lattice);
  ABSL_ASSERT_OK(lattice.SetText("ABC"));
  // Force a split before "C"
  lattice.SetBoundaryConstraint(2, Lattice::BOUNDARY_SPLIT);
  populator.PopulateValidBoundaries();
  lattice.Insert(0, 2)->set_pron("あーびー");  // BC
  lattice.Insert(1, 3)->set_pron("びーしー");  // AB

  // MakeTraversable should insert the A node.
  ABSL_ASSERT_OK(populator.MakeTraversable());
  EXPECT_EQ(lattice.DebugString(),
            "AB あーびー 0 2\n"
            "BC びーしー 1 3\n"
            "C しー_1 2 3 UNK LSEQ\n");
}

TEST_F(JapaneseLatticePopulatorTest, NoOovForPossessiveS) {
  Lattice lattice;
  TextDictionary dictionary;
  {
    Token& entry = *dictionary.add_entries();
    entry.set_surface("john");
    entry.add_pron_parts()->set_pron("じょん");
  }
  {
    Token& entry = *dictionary.add_entries();
    entry.set_surface("'s");
    entry.add_pron_parts()->set_pron("ず");
  }
  ABSL_ASSERT_OK_AND_ASSIGN(const HamlexJapaneseLexicon lexicon,
                            BuildHamlexJapaneseLexicon(dictionary));
  JapaneseLatticePopulator<Lattice> populator(
      JapaneseLatticePopulatorResources{&lexicon}, &lattice);
  ABSL_ASSERT_OK(lattice.SetText("john's"));
  ABSL_ASSERT_OK(populator.PopulateNodes());
  EXPECT_EQ(lattice.DebugString(),
            "john じょん 0 4\n"
            "'s ず 4 6\n");
}

TEST_F(JapaneseLatticePopulatorTest, MakeConnected_ExpandsBoundaryTest) {
  Lattice lattice;
  ABSL_ASSERT_OK_AND_ASSIGN(
      const HamlexJapaneseLexicon lexicon,
      BuildHamlexJapaneseLexicon(mecari::TextDictionary::default_instance()));
  JapaneseLatticePopulator<Lattice> populator(
      JapaneseLatticePopulatorResources{&lexicon}, &lattice);
  ABSL_ASSERT_OK(lattice.SetText("ABC"));
  populator.PopulateValidBoundaries();
  lattice.Insert(0, 2)->set_pron("あーびー");  // AB
  lattice.Insert(1, 3)->set_pron("びーしー");  // BC

  ASSERT_EQ(lattice.DebugString(),
            "AB あーびー 0 2\n"
            "BC びーしー 1 3\n");
  // PopulateFallback does not insert any nodes because A|B is not a valid
  // boundary.
  ABSL_ASSERT_OK(populator.PopulateFallback());
  ASSERT_EQ(lattice.DebugString(),
            "AB あーびー 0 2\n"
            "BC びーしー 1 3\n");

  // The only node allowed by IsValidNode here is the entire "ABC".
  ABSL_ASSERT_OK(populator.MakeTraversable());
  EXPECT_EQ(lattice.DebugString(),
            "AB あーびー 0 2\n"
            "ABC えー_1 びー_1 しー_1 0 3 UNK LSEQ\n"
            "BC びーしー 1 3\n");
}

TEST_F(JapaneseLatticePopulatorTest, MakeConnected_WhitespaceTest) {
  Lattice lattice;
  ABSL_ASSERT_OK_AND_ASSIGN(
      const HamlexJapaneseLexicon lexicon,
      BuildHamlexJapaneseLexicon(mecari::TextDictionary::default_instance()));
  JapaneseLatticePopulator<Lattice> populator(
      JapaneseLatticePopulatorResources{&lexicon}, &lattice);
  ABSL_ASSERT_OK(lattice.SetText("AB C"));
  populator.PopulateValidBoundaries();
  lattice.Insert(0, 2)->set_pron("あーびー");  // AB
  lattice.Insert(1, 4)->set_pron("びーしー");  // B C

  ABSL_ASSERT_OK(populator.MakeTraversable());
  EXPECT_EQ(lattice.DebugString(),
            "AB あーびー 0 2\n"
            "B C びーしー 1 4\n"
            "C しー_1 2 4 UNK LSEQ\n");
}

TEST_F(JapaneseLatticePopulatorTest, FindUnknownNodeTest) {
  using V = std::vector<absl::string_view>;
  auto extract_unks = [](absl::string_view v) {
    Lattice lattice;
    ABSL_EXPECT_OK(lattice.SetText(v));
    V results;
    for (Span cur; (cur = JapaneseLatticePopulator<Lattice>::FindUnknownNode(
                        lattice, cur.end))
                       .found();) {
      results.push_back(lattice.slice(cur.begin, cur.end));
    }
    return results;
  };

  EXPECT_EQ(V({"ABC", "アイウ"}), extract_unks("ABCアイウ大阪あいう"));
  EXPECT_EQ(V({"グーグル", "ABC"}), extract_unks("グーグルABC"));
  EXPECT_EQ(V({"ヤフー", "ABC"}), extract_unks("ヤフーABC"));
  EXPECT_EQ(V({"ク", "ゲ"}), extract_unks("ク・ゲ"));
  EXPECT_EQ(V({"0", "123", "F", "123"}), extract_unks("+0.123F123あいう"));
  EXPECT_EQ(V({"0123", "F", "123"}), extract_unks("0123F123あいう"));
  EXPECT_EQ(V({"2", "300"}), extract_unks("これは2,300円です"));
  EXPECT_EQ(V({"Google", "com"}), extract_unks("Google.com"));
  EXPECT_EQ(V({"I'm"}), extract_unks("I'm"));
  EXPECT_EQ(V({"I", "don't"}), extract_unks("I don't"));
  EXPECT_EQ(V({"O'Sullivan's"}), extract_unks("O'Sullivan's"));
  EXPECT_EQ(V({"L'Oreal"}), extract_unks("L'Oreal"));
  EXPECT_EQ(V({"Mac'n'cheese"}), extract_unks("Mac'n'cheese"));
  EXPECT_EQ(V({"they're"}), extract_unks("they're"));
  EXPECT_EQ(V({"she'd"}), extract_unks("she'd"));
  EXPECT_EQ(V({"you've"}), extract_unks("you've"));
  EXPECT_EQ(V({"y'all's"}), extract_unks("y'all's"));
  EXPECT_EQ(V({"D'Artagnan"}), extract_unks("D'Artagnan"));
  EXPECT_EQ(V({"he'll"}), extract_unks("he'll"));
  EXPECT_EQ(V({"John"}), extract_unks("'John'"));
  EXPECT_EQ(V({"shouldn't've"}), extract_unks("shouldn't've"));
  EXPECT_EQ(V({"hawai'i"}), extract_unks("hawai'i"));
  EXPECT_EQ(V({"🇯🇵", "🏴󠁧󠁢󠁥󠁮󠁧󠁿", "🚬⃠", "👱",
               "👱🏻‍♀️🏻"}),
            extract_unks(
                // Emoji flag sequence
                "🇯🇵"
                // Emoji tag sequence
                "🏴󠁧󠁢󠁥󠁮󠁧󠁿"
                // Combining marks
                "🚬⃠"
                // Emoji with skin color modifier
                "👱"
                // Emoji ZWJ sequence
                "👱🏻‍♀️🏻"));

  // Foreign scripts:
  EXPECT_EQ(V({"γεια", "Привет"}), extract_unks("γειαПривет"));

  // Foreign script with some SCRIPT_INHERITED code points:
  EXPECT_EQ(V({"العَرَبِيَّة"}), extract_unks("العَرَبِيَّة"));
}

TEST_F(JapaneseLatticePopulatorTest, TenjiPopulatesPureSubMyriadKanjiOnly) {
  JapaneseDictionaryBuilder builder;
  ABSL_ASSERT_OK(builder.Add("千", "せん"));
  ABSL_ASSERT_OK(builder.Add("百", "ひゃく"));
  ABSL_ASSERT_OK(builder.Add("万", "まん"));
  ABSL_ASSERT_OK(builder.Add("円", "えん"));
  ABSL_ASSERT_OK(builder.Add("一", "いち"));
  ABSL_ASSERT_OK(builder.Add("二", "に"));
  ABSL_ASSERT_OK(builder.Add("〇", "ぜろ"));
  ABSL_ASSERT_OK(builder.Add("六", "ろく"));
  ABSL_ASSERT_OK(builder.Add("年", "ねん"));
  BuildDictionary(builder);

  // Mixed Arabic+Kanji powers stay split (千 and 百 are not semiotic nodes).
  {
    Lattice lattice;
    ABSL_ASSERT_OK(lattice.SetText("3千3百円"));
    ABSL_ASSERT_OK(MakePopulator(&lattice, PronType::kTenji).PopulateNodes());
    EXPECT_EQ(lattice.DebugString(),
              "3 さん_0 0 1 UNK INTEGER\n"
              "千 せん 1 2\n"
              "3 さん_0 2 3 UNK INTEGER\n"
              "百 ひゃく 3 4\n"
              "円 えん 4 5\n");
  }

  // Myriad power 万 stays outside the semiotic span.
  {
    Lattice lattice;
    ABSL_ASSERT_OK(lattice.SetText("一万円"));
    ABSL_ASSERT_OK(MakePopulator(&lattice, PronType::kTenji).PopulateNodes());
    EXPECT_EQ(lattice.DebugString(),
              "一 いち_2 0 1 INTEGER\n"
              "万 まん 1 2\n"
              "円 えん 2 3\n");
  }

  // Pure sub-myriad positional Kanji years get semiotic INTEGER/DIGITS* nodes.
  {
    Lattice lattice;
    ABSL_ASSERT_OK(lattice.SetText("二〇二六年"));
    ABSL_ASSERT_OK(MakePopulator(&lattice, PronType::kTenji).PopulateNodes());
    EXPECT_EQ(lattice.DebugString(),
              "二 に 0 1\n"
              "二〇二六 にせん_2 に_1 じゅー_1 ろく_2 0 4 UNK INTEGER\n"
              "二〇二六 にー_1 ぜろ_1 にー_1 ろく_2 0 4 UNK DIGITS\n"
              "二〇二六 にー_1 れい_1 にー_1 ろく_2 0 4 UNK DIGITS_ZERO_REI\n"
              "二〇二六 にー_1 まる_0 にー_1 ろく_2 0 4 UNK DIGITS_ZERO_MARU\n"
              "〇 ぜろ 1 2\n"
              "二 に 2 3\n"
              "六 ろく 3 4\n"
              "年 ねん 4 5\n");
  }
}

}  // namespace
}  // namespace mecari
