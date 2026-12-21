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

#include "mecari/japanese_feature_extractor.h"

#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <ostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "absl/status/status_matchers.h"
#include "absl/strings/escaping.h"
#include "absl/strings/string_view.h"
#include "absl/types/span.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "flatbuffers/vector.h"
#include "gloop/util/task/status_matchers.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "marisa/base.h"
#include "marisa/iostream.h"
#include "marisa/keyset.h"
#include "mecari/japanese_feature_extractor_config.lite.fbs.h"
#include "mecari/japanese_lattice_mecari.h"
#include "mecari/japanese_node_mecari.h"
#include "mecari/semiotic/japanese_semiotic_type.h"
#include "protobuf-matchers/protocol-buffer-matchers.h"
#include "subako_nlp/structured_perceptron/feature.h"
#include "subako_nlp/structured_perceptron/feature_indexer.lite.fbs.h"
#include "subako_nlp/structured_perceptron/mutable_feature_indexer.h"

namespace mecari {

std::ostream& operator<<(std::ostream& out,
                         const subako_nlp::DebugFeature& feature) {
  return out << "\"" << absl::Utf8SafeCEscape(feature.key) << "\"";
}

namespace {

using ::testing::ElementsAreArray;
using ::testing::Eq;
using ::testing::Field;

flatbuffers::Offset<flatbuffers::Vector<std::uint8_t>> BuildTrie(
    flatbuffers::FlatBufferBuilder* fbb,
    std::initializer_list<absl::string_view> strings) {
  marisa::Trie trie;
  marisa::Keyset keyset;
  for (const auto& str : strings) keyset.push_back(str);
  trie.build(keyset, MARISA_MIN_NUM_TRIES);
  std::ostringstream out;
  marisa::write(out, trie);
  const std::string data = std::move(out).str();
  // Marisa requires 8-byte alignment because it stores 64-bit
  // integers for vector lengths.
  fbb->ForceVectorAlignment(data.size(), sizeof(std::uint8_t), 8);
  return fbb->CreateVector(reinterpret_cast<const std::uint8_t*>(data.data()),
                           data.size());
}

auto DebugFeatureVectorKeyEq(absl::string_view key) {
  return Field("key", &subako_nlp::DebugFeature::key, Eq(key));
}

auto DebugFeatureVectorKeysEq(
    const std::initializer_list<absl::string_view> keys) {
  std::vector<decltype(DebugFeatureVectorKeyEq(""))> element_matchers;
  element_matchers.reserve(keys.size());
  for (const auto key : keys)
    element_matchers.push_back(DebugFeatureVectorKeyEq(key));
  return ElementsAreArray(element_matchers);
}

TEST(JapaneseFeatureExtractorTest, BasicTest) {
  JapaneseLatticeMecari lattice;
  ABSL_EXPECT_OK(lattice.SetText("aあいう愛012"));

  subako_nlp::MutableFeatureIndexer fi{
      subako_nlp::FeatureIndexerHashFunction::XXHASH32};

  flatbuffers::FlatBufferBuilder config_fbb;
  const auto* fe_config = flatbuffers::GetTemporaryPointer(
      config_fbb,
      CreateJapaneseFeatureExtractorConfig(
          config_fbb, /*left_context_width=*/2,
          /*salient_dash_tokens_trie=*/BuildTrie(&config_fbb, {"町"}),
          /*version=*/1));

  JapaneseFeatureExtractor fe(&fi, fe_config);
  ABSL_EXPECT_OK(fe.status());

  const auto global_analysis = fe.AnalyzeLattice(&lattice);
  for (int b = 0; b < lattice.size() - 1; ++b) {
    for (int e = b + 1; e < lattice.size(); ++e) {
      auto* node = lattice.Insert(b, e);
      ABSL_EXPECT_OK(fe.PopulateFeatureVector(global_analysis, &lattice, node));
    }
  }

  auto* wvec = fi.mutable_weight_vector();
  for (auto& w : *wvec) w = 1.0;

  flatbuffers::FlatBufferBuilder fi_fbb;
  ABSL_EXPECT_OK(fi.Save(fi_fbb));
}

TEST(JapaneseFeatureExtractorTest, CollectOnlyTest) {
  JapaneseLatticeMecari lattice;
  ABSL_EXPECT_OK(lattice.SetText("aあいう愛012"));

  subako_nlp::MutableFeatureIndexer fi{
      subako_nlp::FeatureIndexerHashFunction::XXHASH32};

  flatbuffers::FlatBufferBuilder config_fbb;
  const auto* fe_config = flatbuffers::GetTemporaryPointer(
      config_fbb,
      CreateJapaneseFeatureExtractorConfig(
          config_fbb, /*left_context_width=*/2,
          /*salient_dash_tokens_trie=*/BuildTrie(&config_fbb, {"町"}),
          /*version=*/1));

  JapaneseFeatureExtractor fe(&fi, fe_config);
  ABSL_EXPECT_OK(fe.status());
  fe.set_collect_only(true);

  const auto global_analysis = fe.AnalyzeLattice(&lattice);
  std::vector<JapaneseNodeMecari*> nodes;
  for (int b = 0; b < lattice.size() - 1; ++b) {
    for (int e = b + 1; e < lattice.size(); ++e) {
      auto* node = lattice.Insert(b, e);
      ABSL_EXPECT_OK(fe.PopulateFeatureVector(global_analysis, &lattice, node));
      EXPECT_TRUE(node->feature_vector.empty());
      nodes.push_back(node);
    }
  }

  // Feature indexer collected features despite feature_vector not being
  // allocated.
  EXPECT_GT(fi.size(), 0);

  // Now disable collect_only and populate feature vectors.
  fe.set_collect_only(false);
  for (auto* node : nodes) {
    ABSL_EXPECT_OK(fe.PopulateFeatureVector(global_analysis, &lattice, node));
    EXPECT_FALSE(node->feature_vector.empty());
  }
}

TEST(JapaneseFeatureExtractorTest, DashFeatures) {
  JapaneseLatticeMecari lattice{/*debug=*/true};
  ABSL_EXPECT_OK(lattice.SetText("a市丁目市4-5ファクスb"));

  subako_nlp::MutableFeatureIndexer fi{
      subako_nlp::FeatureIndexerHashFunction::XXHASH32};

  flatbuffers::FlatBufferBuilder config_fbb;
  const auto* fe_config = flatbuffers::GetTemporaryPointer(
      config_fbb, CreateJapaneseFeatureExtractorConfig(
                      config_fbb, /*left_context_width=*/2,
                      /*salient_dash_tokens_trie=*/
                      BuildTrie(&config_fbb, {"市", "丁目", "ファクス"}),
                      /*version=*/1));

  JapaneseFeatureExtractor fe(&fi, fe_config);
  ABSL_ASSERT_OK(fe.status());

  for (int b = 0; b < lattice.size() - 1; ++b)
    for (int e = b + 1; e < lattice.size(); ++e) lattice.Insert(b, e);

  auto& dash_node = *lattice.begin_nodes(6)[0];

  const auto global_analysis = fe.AnalyzeLattice(&lattice);
  JapaneseFeatureExtractor::TransientBuffer buf;
  buf.dfvec = lattice.mutable_debug_feature_vector(&dash_node);
  fe.PopulateDashFeatures(global_analysis, &lattice, &dash_node, &buf);

  EXPECT_THAT(
      *lattice.debug_feature_vector(&dash_node),
      DebugFeatureVectorKeysEq({"SALIENT:>=-32:市:-/", "SALIENT:>=-32:丁目:-/",
                                "SALIENT:<=16:ファクス:-/"}));
}

TEST(JapaneseFeatureExtractorTest, ContextLetterFeatures) {
  subako_nlp::MutableFeatureIndexer fi{
      subako_nlp::FeatureIndexerHashFunction::XXHASH32};

  flatbuffers::FlatBufferBuilder config_fbb;
  const auto* fe_config = flatbuffers::GetTemporaryPointer(
      config_fbb,
      CreateJapaneseFeatureExtractorConfig(config_fbb, /*left_context_width=*/2,
                                           /*salient_dash_tokens_trie=*/
                                           BuildTrie(&config_fbb, {"市"}),
                                           /*version=*/1));

  JapaneseFeatureExtractor fe(&fi, fe_config);
  ABSL_ASSERT_OK(fe.status());

  JapaneseLatticeMecari lattice{/*debug=*/true};
  ABSL_EXPECT_OK(lattice.SetText("-a市4-5フb="));
  for (int b = 0; b < lattice.size() - 1; ++b)
    for (int e = b + 1; e < lattice.size(); ++e) lattice.Insert(b, e);

  const auto global_analysis = fe.AnalyzeLattice(&lattice);
  const auto& nearest_letters = global_analysis.nearest_letters;
  JapaneseFeatureExtractor::TransientBuffer buf;

  {
    auto& node = *lattice.begin_nodes(1)[0];  // a
    buf.dfvec = lattice.mutable_debug_feature_vector(&node);
    buf.dfvec->clear();
    fe.PopulateContextLetterFeatures(nearest_letters, &lattice, &node, &buf);

    EXPECT_THAT(*lattice.debug_feature_vector(&node),
                DebugFeatureVectorKeysEq({"RIGHT_LETTER_CATEGORY:C/a/"}));
  }

  {
    auto& node = *lattice.begin_nodes(3)[0];  // 4
    node.semiotic_type = JapaneseSemioticType::INTEGER;
    buf.dfvec = lattice.mutable_debug_feature_vector(&node);
    buf.dfvec->clear();
    fe.PopulateContextLetterFeatures(nearest_letters, &lattice, &node, &buf);

    EXPECT_THAT(
        *lattice.debug_feature_vector(&node),
        DebugFeatureVectorKeysEq({"LEFT_LETTER:市/INTEGER_OR_DIGIT",
                                  "LEFT_LETTER_CATEGORY:C/INTEGER_OR_DIGIT",
                                  "RIGHT_LETTER:フ/INTEGER_OR_DIGIT",
                                  "RIGHT_LETTER_CATEGORY:G/INTEGER_OR_DIGIT"}));
  }

  {
    auto& node = *lattice.begin_nodes(4)[0];  // -
    buf.dfvec = lattice.mutable_debug_feature_vector(&node);
    buf.dfvec->clear();
    fe.PopulateContextLetterFeatures(nearest_letters, &lattice, &node, &buf);

    EXPECT_THAT(*lattice.debug_feature_vector(&node),
                DebugFeatureVectorKeysEq(
                    {"LEFT_LETTER:市/-/", "LEFT_LETTER_CATEGORY:C/-/",
                     "RIGHT_LETTER:フ/-/", "RIGHT_LETTER_CATEGORY:G/-/"}));
  }

  {
    auto& node = *lattice.begin_nodes(5)[0];  // 5
    buf.dfvec = lattice.mutable_debug_feature_vector(&node);
    buf.dfvec->clear();
    fe.PopulateContextLetterFeatures(nearest_letters, &lattice, &node, &buf);

    // Not a symbol or punctuation, no semiotic type set, immediately followed
    // by a letter, therefore RIGHT_LETTER is not populated.
    EXPECT_THAT(*lattice.debug_feature_vector(&node),
                DebugFeatureVectorKeysEq({"LEFT_LETTER:市/5/",
                                          "LEFT_LETTER_CATEGORY:C/5/",
                                          "RIGHT_LETTER_CATEGORY:G/5/"}));
  }
}

}  // namespace
}  // namespace mecari
