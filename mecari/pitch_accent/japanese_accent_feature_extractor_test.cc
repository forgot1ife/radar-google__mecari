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

#include "mecari/pitch_accent/japanese_accent_feature_extractor.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "absl/status/status_matchers.h"
#include "absl/strings/string_view.h"
#include "absl/types/span.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "gloop/util/task/status_matchers.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "mecari/japanese_moras.h"
#include "mecari/japanese_node_mecari.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor.lite.fbs.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor_config.lite.fbs.h"
#include "mecari/pitch_accent/japanese_accent_state.h"
#include "mecari/subnodes_iterator.h"
#include "protobuf-matchers/protocol-buffer-matchers.h"
#include "subako_nlp/structured_perceptron/feature_indexer.lite.fbs.h"
#include "subako_nlp/structured_perceptron/mutable_feature_indexer.h"

namespace mecari {
namespace {

using Node = JapaneseNodeMecari;

using ::testing::ElementsAre;

TEST(GetLeftSurfacesTest, BasicTest) {
  Node node0("A");
  Node node1("B");
  Node node2("C");
  std::vector<Node*> nodes = {&node0, &node1, &node2};
  EXPECT_THAT(GetLeftSurfaces<2>(nodes, 0), ElementsAre("", ""));
  EXPECT_THAT(GetLeftSurfaces<2>(nodes, 1), ElementsAre("A", ""));
  EXPECT_THAT(GetLeftSurfaces<2>(nodes, 2), ElementsAre("B", "A"));
}

TEST(GetRightSurfacesTest, BasicTest) {
  Node node0("A");
  Node node1("B");
  Node node2("C");
  std::vector<Node*> nodes = {&node0, &node1, &node2};
  EXPECT_THAT(GetRightSurfaces<2>(nodes, 0), ElementsAre("B", "C"));
  EXPECT_THAT(GetRightSurfaces<2>(nodes, 1), ElementsAre("C", ""));
  EXPECT_THAT(GetRightSurfaces<2>(nodes, 2), ElementsAre("", ""));
}

TEST(GetLeftPronsTest, BasicTest) {
  Node node0;
  node0.set_prons({{"a"}, {"b"}});
  Node node1;
  node1.set_prons({{"c"}, {"d"}, {"e"}});
  Node node2;
  node2.set_prons({{"f"}});
  std::vector<Node*> nodes = {&node0, &node1, &node2};
  EXPECT_THAT(GetLeftProns<2>(nodes, 0, 0), ElementsAre("sil", "sil"));
  EXPECT_THAT(GetLeftProns<2>(nodes, 1, 0), ElementsAre("b", "a"));
  EXPECT_THAT(GetLeftProns<2>(nodes, 1, 1), ElementsAre("c", "b"));
  EXPECT_THAT(GetLeftProns<2>(nodes, 2, 0), ElementsAre("e", "d"));
  EXPECT_THAT(GetLeftProns<4>(nodes, 2, 0), ElementsAre("e", "d", "c", "b"));
}

TEST(GetRightPronsTest, BasicTest) {
  Node node0;
  node0.set_prons({{"a"}, {"b"}});
  Node node1;
  node1.set_prons({{"c"}, {"d"}, {"e"}});
  Node node2;
  node2.set_prons({{"f"}});
  std::vector<Node*> nodes = {&node0, &node1, &node2};
  EXPECT_THAT(GetRightProns<2>(nodes, 0, 0), ElementsAre("b", "c"));
  EXPECT_THAT(GetRightProns<2>(nodes, 0, 1), ElementsAre("c", "d"));
  EXPECT_THAT(GetRightProns<2>(nodes, 1, 0), ElementsAre("d", "e"));
  EXPECT_THAT(GetRightProns<2>(nodes, 1, 2), ElementsAre("f", "sil"));
}

TEST(JapaneseAccentFeatureExtractorTest, ExtractEdgeFeatures) {
  using FE = JapaneseAccentFeatureExtractor;
  Node node0("あ");
  node0.set_prons({{"あ"}});
  node0.subnodes[0].set_pron("あ");
  const uint8_t lex0[] = {1};
  node0.subnodes[0].set_lex_accent_type(absl::MakeConstSpan(lex0));

  Node node1("い");
  node1.set_prons({{"い"}});
  node1.subnodes[0].set_pron("い");
  const uint8_t lex1[] = {0};
  node1.subnodes[0].set_lex_accent_type(absl::MakeConstSpan(lex1));

  std::vector<Node*> nodes = {&node0, &node1};
  auto subnodes = MakeSubNodesRange(absl::MakeConstSpan(nodes));
  auto it_from = subnodes.begin();
  auto it_to = subnodes.begin();
  ++it_to;

  FE::EdgeFeatures ef;
  FE::ExtractEdgeFeatures(it_from, JapaneseAccentState(1), it_to,
                          JapaneseAccentState(0), ef);
  EXPECT_THAT(ef, ElementsAre("1:0", "1/1:1/0", "1/1/1:1/0/0"));
}

TEST(JapaneseAccentFeatureExtractorTest,
     ScoreEdgeMatchesUncachedAcrossCachedAndUncachedRegimes) {
  using FE = JapaneseAccentFeatureExtractor;

  auto make_node = [](absl::string_view pron,
                      absl::Span<const uint8_t> lex_accents) {
    Node node(pron);
    node.set_prons({{pron}});
    node.subnodes[0].set_pron(pron);
    node.subnodes[0].set_lex_accent_type(lex_accents);
    return node;
  };

  // Cover mora counts within and beyond kMaxCachedLexMoras (5) and
  // kMaxCachedMoras (7).
  const uint8_t lex_1[] = {0, 1};
  const uint8_t lex_5[] = {0, 5};
  const uint8_t lex_6[] = {1, 6};
  const uint8_t lex_8[] = {0, 8};
  Node node_1m = make_node("あ", lex_1);
  Node node_5m = make_node("あいうえお", lex_5);
  Node node_6m = make_node("あいうえおか", lex_6);
  Node node_8m = make_node("あいうえおかきく", lex_8);

  const std::vector<const Node::value_type*> subnodes = {
      &node_1m.subnodes[0],
      &node_5m.subnodes[0],
      &node_6m.subnodes[0],
      &node_8m.subnodes[0],
  };
  const std::vector<JapaneseAccentState> states = {
      JapaneseAccentState(/*phrase_start=*/false, /*type=*/0),
      JapaneseAccentState(/*phrase_start=*/true, /*type=*/1),
      JapaneseAccentState::AfterDownPitch(),
      JapaneseAccentState::Null(),
  };

  subako_nlp::MutableFeatureIndexer mutable_fi(
      subako_nlp::FeatureIndexerHashFunction::XXHASH32);
  FE::EdgeFeatures ef;
  for (const auto* from_sub : subnodes) {
    for (JapaneseAccentState from_state : states) {
      for (const auto* to_sub : subnodes) {
        for (JapaneseAccentState to_state : states) {
          FE::ExtractEdgeFeatures(*from_sub, from_state, *to_sub, to_state, ef);
          for (const std::string& feature : ef) {
            const auto id = mutable_fi.id(feature);
            (*mutable_fi.mutable_weight_vector())[id] =
                1.0f + 0.125f * static_cast<float>(id);
          }
        }
      }
    }
  }

  flatbuffers::FlatBufferBuilder fbb;
  const auto config_offset =
      CreateJapaneseAccentFeatureExtractorConfig(fbb, FE::kLatestVersion);
  ABSL_ASSERT_OK_AND_ASSIGN(const auto fi_offset, mutable_fi.Save(fbb));
  fbb.Finish(
      CreateJapaneseAccentFeatureExtractorData(fbb, config_offset, fi_offset));
  const auto* data = flatbuffers::GetRoot<JapaneseAccentFeatureExtractorData>(
      fbb.GetBufferPointer());

  // `uncached_fe` has no `EdgeWeightCache` (uses `ScoreFeature` fallback).
  // `cached_fe` initializes `EdgeWeightCache` from `data`.
  FE uncached_fe(&mutable_fi, data->config(),
                 /*suffix_word_verbalizer=*/nullptr);
  FE cached_fe(data, /*suffix_word_verbalizer=*/nullptr);

  for (const auto* from_sub : subnodes) {
    const size_t from_moras = LengthInMora(from_sub->pron());
    for (JapaneseAccentState from_state : states) {
      for (const auto* to_sub : subnodes) {
        const size_t to_moras = LengthInMora(to_sub->pron());
        for (JapaneseAccentState to_state : states) {
          FE::ExtractEdgeFeatures(*from_sub, from_state, *to_sub, to_state, ef);
          float expected_score = 0.0f;
          for (const std::string& feature : ef) {
            expected_score += mutable_fi.GetWeight(mutable_fi.id(feature));
          }
          EXPECT_GT(expected_score, 0.0f);

          const float uncached_score = uncached_fe.ScoreEdge(
              *from_sub, from_moras, from_state, *to_sub, to_moras, to_state);
          const float cached_score = cached_fe.ScoreEdge(
              *from_sub, from_moras, from_state, *to_sub, to_moras, to_state);
          EXPECT_FLOAT_EQ(uncached_score, expected_score);
          EXPECT_FLOAT_EQ(cached_score, expected_score);
        }
      }
    }
  }
}

}  // namespace
}  // namespace mecari
