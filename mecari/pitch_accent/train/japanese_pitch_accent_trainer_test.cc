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

#include "mecari/pitch_accent/train/japanese_pitch_accent_trainer.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "absl/log/check.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "absl/types/span.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "flatbuffers/vector.h"
#include "gloop/util/task/status_matchers.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "mecari/corpus.pb.h"
#include "mecari/counter_suffix/suffix_word_map.lite.fbs.h"
#include "mecari/counter_suffix/suffix_word_verbalizer.h"
#include "mecari/counter_suffix/suffix_word_verbalizer.lite.fbs.h"
#include "mecari/counter_suffix/suffix_word_verbalizer_rules.lite.fbs.h"
#include "mecari/japanese_lattice_mecari.h"
#include "mecari/japanese_lattice_populator_resources.h"
#include "mecari/japanese_model.pb.h"
#include "mecari/japanese_node_mecari.h"
#include "mecari/lexicon/builder/japanese_dictionary_builder.h"
#include "mecari/lexicon/japanese_lexicon.h"
#include "mecari/lexicon/japanese_lexicon_data.lite.fbs.h"
#include "mecari/pitch_accent/accent_label.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor.lite.fbs.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor_config.lite.fbs.h"
#include "mecari/pitch_accent/japanese_accent_label.h"
#include "mecari/pitch_accent/japanese_accent_state.h"
#include "mecari/pitch_accent/japanese_analyzer_with_linear_accent_scorer.h"
#include "mecari/pitch_accent/train/japanese_analyzer_with_linear_accent_scorer_for_train.h"
#include "mecari/pron_type.h"
#include "mecari/subnodes_iterator.h"
#include "mecari/testing/parse_text_proto.h"
#include "protobuf-matchers/protocol-buffer-matchers.h"
#include "subako_nlp/structured_perceptron/feature.h"
#include "subako_nlp/structured_perceptron/feature_indexer.h"
#include "subako_nlp/structured_perceptron/feature_indexer.lite.fbs.h"
#include "subako_nlp/structured_perceptron/mutable_feature_indexer.h"
#include "subako_nlp/structured_perceptron/trainer/optimizer_params.pb.h"

namespace mecari::japanese {
namespace {

using ::absl_testing::IsOk;

flatbuffers::FlatBufferBuilder MakeFeatureExtractorConfig() {
  flatbuffers::FlatBufferBuilder fbb;
  fbb.Finish(CreateJapaneseAccentFeatureExtractorConfig(
      fbb, /*version=*/JapaneseAccentFeatureExtractor::kLatestVersion));
  return fbb;
}

class JapanesePitchAccentTrainerTest : public ::testing::Test {
 protected:
  void SetUp() override {
    config_fbb_ = MakeFeatureExtractorConfig();
    const JapaneseAccentFeatureExtractorConfig* config =
        flatbuffers::GetRoot<JapaneseAccentFeatureExtractorConfig>(
            config_fbb_.GetBufferPointer());
    indexer_ = std::make_unique<subako_nlp::MutableFeatureIndexer>(
        subako_nlp::FeatureIndexerHashFunction::XXHASH32);
    feature_extractor_ = std::make_unique<JapaneseAccentFeatureExtractor>(
        indexer_.get(), config, /*suffix_word_verbalizer=*/nullptr);
    analyzer_ = std::make_unique<
        JapaneseAnalyzerWithLinearAccentScorerForTrain<JapaneseLatticeMecari>>(
        JapaneseLatticePopulatorResources{}, feature_extractor_.get());
  }

  flatbuffers::FlatBufferBuilder config_fbb_;
  std::unique_ptr<subako_nlp::MutableFeatureIndexer> indexer_;
  std::unique_ptr<JapaneseAccentFeatureExtractor> feature_extractor_;
  std::unique_ptr<
      JapaneseAnalyzerWithLinearAccentScorerForTrain<JapaneseLatticeMecari>>
      analyzer_;
};

// Gives a subnode a fresh AccentLabel with `num_labels` allowed
// (sentinel-backed, empty) feature vector slots and sets the oracle accent to
// `(oracle_phrase_start, oracle_type)`.
void GiveSubnodeAccentLabel(JapaneseNodeMecari::value_type* subnode,
                            JapaneseLatticeMecari* lattice, int num_labels,
                            bool oracle_phrase_start = true,
                            int oracle_type = 0) {
  auto* al = lattice->mutable_allocator()->New<AccentLabel>();
  auto& fvs = *al->mutable_feature_vectors();
  fvs.resize(num_labels);
  for (auto& fv : fvs) {
    fv = AllowedSentinelSpan();
  }
  al->set_oracle_accent(oracle_phrase_start, oracle_type);
  subnode->accent_label = al;
}

TEST_F(JapanesePitchAccentTrainerTest,
       NullsBetweenLabeledSubnodes_NullSubnodesUntouched) {
  analyzer_->ConfigureForTest();

  JapaneseLatticeMecari lattice;
  CHECK_OK(lattice.SetText("てすと"));

  // Node 0: subnode[0] = no label (null), subnode[1] = labeled.
  auto* node0 = lattice.Insert(0, 3);
  node0->set_prons({{"て"}, {"す"}});
  node0->subnodes[0].set_pron("て");
  node0->subnodes[1].set_pron("す");
  GiveSubnodeAccentLabel(&node0->subnodes[1], &lattice, /*num_labels=*/4);

  // Node 1: subnode[0] = no label (null), subnode[1] = labeled.
  auto* node1 = lattice.Insert(0, 3);
  node1->set_prons({{"と"}, {"sil-s"}});
  node1->subnodes[0].set_pron("と");
  node1->subnodes[1].set_pron("sil-s");
  GiveSubnodeAccentLabel(&node1->subnodes[1], &lattice, /*num_labels=*/4);

  std::vector<JapaneseNodeMecari*> nodes = {node0, node1};

  EXPECT_THAT(analyzer_->PredictEachAccent(&lattice, nodes,
                                           /*diagnostics=*/nullptr),
              IsOk());

  // Null subnodes (no accent_label) must remain untouched.
  EXPECT_EQ(node0->subnodes[0].accent_label, nullptr);
  EXPECT_EQ(node1->subnodes[0].accent_label, nullptr);

  // Labeled subnodes must receive a predicted accent.
  ASSERT_NE(node0->subnodes[1].accent_label, nullptr);
  EXPECT_TRUE(node0->subnodes[1].accent_label->has_predicted_accent());
  ASSERT_NE(node1->subnodes[1].accent_label, nullptr);
  EXPECT_TRUE(node1->subnodes[1].accent_label->has_predicted_accent());
}

// Verifies that when two labeled subnodes are directly adjacent (no null
// subnodes between them), exactly the a→b edge feature is indexed.
TEST_F(JapanesePitchAccentTrainerTest,
       AdjacentLabeledSubnodes_EdgeFeaturesIndexed) {
  analyzer_->ConfigureForTest();

  JapaneseLatticeMecari lattice;
  CHECK_OK(lattice.SetText("あい"));

  // node_a: one labeled subnode with pron "あ".
  auto* node_a = lattice.Insert(0, 1);
  node_a->set_prons({{"あ"}});
  node_a->subnodes[0].set_pron("あ");
  GiveSubnodeAccentLabel(&node_a->subnodes[0], &lattice, /*num_labels=*/4,
                         /*oracle_phrase_start=*/true, /*oracle_type=*/0);

  // node_b: one labeled subnode with pron "い".
  auto* node_b = lattice.Insert(0, 1);
  node_b->set_prons({{"い"}});
  node_b->subnodes[0].set_pron("い");
  GiveSubnodeAccentLabel(&node_b->subnodes[0], &lattice, /*num_labels=*/4,
                         /*oracle_phrase_start=*/false, /*oracle_type=*/0);

  std::vector<JapaneseNodeMecari*> nodes = {node_a, node_b};
  EXPECT_THAT(analyzer_->PredictEachAccent(&lattice, nodes,
                                           /*diagnostics=*/nullptr),
              IsOk());

  // Compute the expected a→b edge feature string directly.
  const auto subnodes = MakeSubNodesRange(absl::MakeConstSpan(nodes));
  auto it_a = subnodes.begin();
  auto it_b = subnodes.begin();
  ++it_b;
  JapaneseAccentFeatureExtractor::EdgeFeatures ef;
  // state_id for (phrase_start=true, type=0, is_after=false) is 1.
  const JapaneseAccentState state_a(/*phrase_start=*/true, /*type=*/0,
                                    /*is_after_down_pitch=*/false);
  // state_id for (phrase_start=false, type=0, is_after=false) is 0.
  const JapaneseAccentState state_b(/*phrase_start=*/false, /*type=*/0,
                                    /*is_after_down_pitch=*/false);
  analyzer_->accent_feature_extractor()->ExtractEdgeFeatures(it_a, state_a,
                                                             it_b, state_b, ef);
  const std::string expected_ab_feature = ef[0];

  // MutableFeatureIndexer::id() inserts unseen features and grows size(), so
  // pre-existing features have IDs < size_before and leave size() unchanged.
  const size_t size_before = indexer_->size();
  EXPECT_LT(indexer_->id(expected_ab_feature), size_before)
      << "Expected a→b edge feature to be indexed: " << expected_ab_feature;

  // Non-oracle valid candidate transitions must ALSO be indexed so that
  // the perceptron can penalize false-positive transitions.
  const JapaneseAccentState state_b_cand(/*phrase_start=*/true, /*type=*/0,
                                         /*is_after_down_pitch=*/false);
  analyzer_->accent_feature_extractor()->ExtractEdgeFeatures(
      it_a, state_a, it_b, state_b_cand, ef);
  const std::string candidate_ab_feature = ef[0];
  EXPECT_LT(indexer_->id(candidate_ab_feature), size_before)
      << "Expected non-oracle valid candidate edge feature to be indexed: "
      << candidate_ab_feature;
  EXPECT_EQ(indexer_->size(), size_before);
}

// Verifies that when null subnodes (e.g. a pause) sit between labeled subnodes
// a and b:
//   * The direct a→b edge feature is NOT indexed.
//   * The a→null[0] and null[-1]→b edge features ARE indexed.
TEST_F(JapanesePitchAccentTrainerTest,
       NullsBetweenLabeledSubnodes_AToNullAndNullToBEdgeFeaturesIndexed) {
  analyzer_->ConfigureForTest();

  JapaneseLatticeMecari lattice;
  CHECK_OK(lattice.SetText("あsilい"));

  // node_a: labeled "あ".
  auto* node_a = lattice.Insert(0, 1);
  node_a->set_prons({{"あ"}});
  node_a->subnodes[0].set_pron("あ");
  GiveSubnodeAccentLabel(&node_a->subnodes[0], &lattice, /*num_labels=*/4,
                         /*oracle_phrase_start=*/true, /*oracle_type=*/0);

  // node_sil: null subnode — no accent_label (simulates a pause).
  auto* node_sil = lattice.Insert(0, 1);
  node_sil->set_prons({{"sil"}});
  node_sil->subnodes[0].set_pron("sil");
  // accent_label is intentionally left nullptr.

  // node_b: labeled "い".
  auto* node_b = lattice.Insert(0, 1);
  node_b->set_prons({{"い"}});
  node_b->subnodes[0].set_pron("い");
  GiveSubnodeAccentLabel(&node_b->subnodes[0], &lattice, /*num_labels=*/4,
                         /*oracle_phrase_start=*/true, /*oracle_type=*/0);

  std::vector<JapaneseNodeMecari*> nodes = {node_a, node_sil, node_b};
  EXPECT_THAT(analyzer_->PredictEachAccent(&lattice, nodes,
                                           /*diagnostics=*/nullptr),
              IsOk());

  // Build iterator positions for computing expected feature strings.
  const auto subnodes = MakeSubNodesRange(absl::MakeConstSpan(nodes));
  auto it_a = subnodes.begin();    // points at node_a->subnodes[0]
  auto it_sil = subnodes.begin();  // points at node_sil->subnodes[0]
  ++it_sil;
  auto it_b = subnodes.begin();  // points at node_b->subnodes[0]
  ++it_b;
  ++it_b;

  const JapaneseAccentState state_a(/*phrase_start=*/true, /*type=*/0,
                                    /*is_after_down_pitch=*/false);
  const JapaneseAccentState state_b(/*phrase_start=*/true, /*type=*/0,
                                    /*is_after_down_pitch=*/false);
  using FE = JapaneseAccentFeatureExtractor;
  FE::EdgeFeatures ef;

  // a→null edge feature.
  analyzer_->accent_feature_extractor()->ExtractEdgeFeatures(
      it_a, state_a, it_sil, JapaneseAccentState::Null(), ef);
  const std::string expected_a_null_feature = ef[0];

  // null→b edge feature.
  analyzer_->accent_feature_extractor()->ExtractEdgeFeatures(
      it_sil, JapaneseAccentState::Null(), it_b, state_b, ef);
  const std::string expected_null_b_feature = ef[0];

  // Direct a→b edge feature (must NOT be indexed).
  analyzer_->accent_feature_extractor()->ExtractEdgeFeatures(it_a, state_a,
                                                             it_b, state_b, ef);
  const std::string direct_ab_feature = ef[0];

  // MutableFeatureIndexer::id() inserts unseen features and grows size(), so
  // pre-existing features have IDs < size_before and leave size() unchanged.
  const size_t size_before = indexer_->size();
  EXPECT_LT(indexer_->id(expected_a_null_feature), size_before)
      << "Expected a→null edge feature to be indexed: "
      << expected_a_null_feature;
  EXPECT_LT(indexer_->id(expected_null_b_feature), size_before)
      << "Expected null→b edge feature to be indexed: "
      << expected_null_b_feature;
  EXPECT_EQ(indexer_->size(), size_before);

  // The direct a→b feature must NOT have been indexed prior to this lookup.
  EXPECT_EQ(indexer_->id(direct_ab_feature), size_before)
      << "Expected direct a→b edge feature not to be indexed: "
      << direct_ab_feature;
}

TEST_F(JapanesePitchAccentTrainerTest, ManyMatchingTransitionsTerminates) {
  analyzer_->ConfigureForTrain();

  JapaneseLatticeMecari lattice;
  CHECK_OK(lattice.SetText("ながいぶん"));

  const std::vector<std::string> prons = {"な", "が", "い", "ぶ", "ん"};
  std::vector<JapaneseNodeMecari*> nodes;
  for (const auto& pron : prons) {
    auto* node = lattice.Insert(0, 5);
    node->set_prons({{pron}});
    node->subnodes[0].set_pron(pron);
    // Oracle = (phrase_start=true, type=0) for all.
    GiveSubnodeAccentLabel(&node->subnodes[0], &lattice, /*num_labels=*/4,
                           /*oracle_phrase_start=*/true, /*oracle_type=*/0);
    nodes.push_back(node);
  }

  // Must terminate.  Bug 3 would cause an infinite loop here.
  EXPECT_THAT(analyzer_->PredictEachAccent(&lattice, nodes,
                                           /*diagnostics=*/nullptr),
              IsOk());

  for (auto* node : nodes) {
    ASSERT_NE(node->subnodes[0].accent_label, nullptr);
    EXPECT_TRUE(node->subnodes[0].accent_label->has_predicted_accent())
        << "Each subnode must have a predicted accent";
  }
}

TEST_F(JapanesePitchAccentTrainerTest, AllSubnodesLabelled_AllGetPredictions) {
  analyzer_->ConfigureForTest();

  JapaneseLatticeMecari lattice;
  CHECK_OK(lattice.SetText("あいう"));

  std::vector<JapaneseNodeMecari*> nodes;
  for (const absl::string_view pron : {"あ", "い", "う"}) {
    auto* node = lattice.Insert(0, 3);
    node->set_prons({{pron}});
    node->subnodes[0].set_pron(pron);
    GiveSubnodeAccentLabel(&node->subnodes[0], &lattice, /*num_labels=*/4);
    nodes.push_back(node);
  }

  EXPECT_THAT(analyzer_->PredictEachAccent(&lattice, nodes,
                                           /*diagnostics=*/nullptr),
              IsOk());

  for (auto* node : nodes) {
    ASSERT_NE(node->subnodes[0].accent_label, nullptr);
    EXPECT_TRUE(node->subnodes[0].accent_label->has_predicted_accent());
  }
}

TEST_F(JapanesePitchAccentTrainerTest, DecodeEdgesSkipsUnannotatedSubnodes) {
  JapaneseLatticeMecari lattice;
  CHECK_OK(lattice.SetText("あいうえおうか"));

  // node0 ("あ", code points 0..1): oracle = ^0 (state 1).
  auto* node0 = lattice.Insert(0, 1);
  node0->set_prons({{"あ"}});
  node0->subnodes[0].set_pron("あ");
  node0->subnodes[0].allocate_accent_label(lattice.mutable_allocator());
  node0->subnodes[0].set_oracle_accent(/*begin_group=*/true, /*type=*/0);

  // node1 ("い", code points 1..2): oracle = >1 (state 2).
  auto* node1 = lattice.Insert(1, 2);
  node1->set_prons({{"い"}});
  node1->subnodes[0].set_pron("い");
  node1->subnodes[0].allocate_accent_label(lattice.mutable_allocator());
  node1->subnodes[0].set_oracle_accent(/*begin_group=*/false, /*type=*/1);

  // node2 ("う", code points 2..3): unannotated (has_oracle_accent() == false).
  auto* node2 = lattice.Insert(2, 3);
  node2->set_prons({{"う"}});
  node2->subnodes[0].set_pron("う");

  // node3 ("え", code points 3..4): oracle = >0 (state depends on whether a
  // down-pitch occurred earlier in the phrase, which is unknown after node2).
  auto* node3 = lattice.Insert(3, 4);
  node3->set_prons({{"え"}});
  node3->subnodes[0].set_pron("え");
  node3->subnodes[0].allocate_accent_label(lattice.mutable_allocator());
  node3->subnodes[0].set_oracle_accent(/*begin_group=*/false, /*type=*/0);

  // node4 ("おう", code points 4..6): oracle = ^2 (state 5; starts a new
  // phrase, resetting down-pitch tracking to known).
  auto* node4 = lattice.Insert(4, 6);
  node4->set_prons({{"おう"}});
  node4->subnodes[0].set_pron("おう");
  node4->subnodes[0].allocate_accent_label(lattice.mutable_allocator());
  node4->subnodes[0].set_oracle_accent(/*begin_group=*/true, /*type=*/2);

  // node5 ("か", code points 6..7): oracle = >0 after ^2 (AfterDownPitch).
  auto* node5 = lattice.Insert(6, 7);
  node5->set_prons({{"か"}});
  node5->subnodes[0].set_pron("か");
  node5->subnodes[0].allocate_accent_label(lattice.mutable_allocator());
  node5->subnodes[0].set_oracle_accent(/*begin_group=*/false, /*type=*/0);

  AccentStructuredLearningInstance instance(
      /*is_test=*/false, analyzer_.get(), std::move(lattice),
      /*shard_id=*/0);
  instance.ThreadSafeInit();
  indexer_->mutable_weight_vector()->resize(indexer_->size(), 0.0f);

  const auto result = instance.Decode(*indexer_->mutable_weight_vector());
  EXPECT_GT(result.loss, 0.0f);

  // Edge features for oracle transitions node0(^0, sid=1) -> node1(>1, sid=2)
  // and node4(^2, sid=5) -> node5(>0 after down-pitch) must have
  // positive (+1) gradient entries, while edges touching node2 or node3 are
  // skipped.
  const auto oracle_edge_01_id = indexer_->id("1:2");
  const auto oracle_edge_45_id = indexer_->id(
      absl::StrCat("5:", JapaneseAccentState::AfterDownPitch().id()));
  ASSERT_NE(oracle_edge_01_id, subako_nlp::IndexedFloatFeature::kInvalidIndex);
  ASSERT_NE(oracle_edge_45_id, subako_nlp::IndexedFloatFeature::kInvalidIndex);
  bool found_oracle_edge_01 = false;
  bool found_oracle_edge_45 = false;
  for (const auto& feat : result.gradient) {
    if (feat.index == oracle_edge_01_id) {
      EXPECT_FLOAT_EQ(feat.value, 1.0f);
      found_oracle_edge_01 = true;
    }
    if (feat.index == oracle_edge_45_id) {
      EXPECT_FLOAT_EQ(feat.value, 1.0f);
      found_oracle_edge_45 = true;
    }
  }
  EXPECT_TRUE(found_oracle_edge_01);
  EXPECT_TRUE(found_oracle_edge_45);
}

TEST_F(JapanesePitchAccentTrainerTest, MultiShardInstanceRepopulateTest) {
  JapaneseLatticeMecari lattice1;
  CHECK_OK(lattice1.SetText("あ"));
  auto* node1 = lattice1.Insert(0, 1);
  node1->set_prons({{"あ"}});
  node1->subnodes[0].set_pron("あ");
  node1->subnodes[0].allocate_accent_label(lattice1.mutable_allocator());
  node1->subnodes[0].set_oracle_accent(/*begin_group=*/true, /*type=*/0);

  JapaneseLatticeMecari lattice2;
  CHECK_OK(lattice2.SetText("い"));
  auto* node2 = lattice2.Insert(0, 1);
  node2->set_prons({{"い"}});
  node2->subnodes[0].set_pron("い");
  node2->subnodes[0].allocate_accent_label(lattice2.mutable_allocator());
  node2->subnodes[0].set_oracle_accent(/*begin_group=*/true, /*type=*/0);

  AccentStructuredLearningInstance inst1(
      /*is_test=*/false, analyzer_.get(), std::move(lattice1),
      /*shard_id=*/0);
  AccentStructuredLearningInstance inst2(
      /*is_test=*/false, analyzer_.get(), std::move(lattice2),
      /*shard_id=*/1);

  EXPECT_EQ(inst1.shard_id(), 0);
  EXPECT_EQ(inst2.shard_id(), 1);

  inst1.ThreadSafeInit();
  inst2.ThreadSafeInit();

  inst1.PopulateFeatureVectors();
  inst1.SortFeatureVectors();
  inst2.PopulateFeatureVectors();
  inst2.SortFeatureVectors();

  indexer_->mutable_weight_vector()->resize(indexer_->size(), 0.0f);
  const auto res1 = inst1.Decode(*indexer_->mutable_weight_vector());
  const auto res2 = inst2.Decode(*indexer_->mutable_weight_vector());
  EXPECT_GE(res1.loss, 0.0f);
  EXPECT_GE(res2.loss, 0.0f);
}

TEST(PitchAccentTrainerLookupCacheTest, TrainsWithAndWithoutLookupCache) {
  JapaneseDictionaryBuilder dict_builder;
  ABSL_ASSERT_OK(dict_builder.Add("東京", "とーきょー", {0}));
  ABSL_ASSERT_OK(dict_builder.Add("は", "わ", {0}));
  ABSL_ASSERT_OK(dict_builder.Add("日本", "にほん", {2}));
  flatbuffers::FlatBufferBuilder dict_fbb;
  ABSL_ASSERT_OK_AND_ASSIGN(const auto dict_offset,
                            dict_builder.Build(&dict_fbb));
  dict_fbb.Finish(dict_offset);
  ABSL_ASSERT_OK_AND_ASSIGN(
      const auto lexicon, HamlexJapaneseLexicon::From(
                              flatbuffers::GetRoot<HamlexJapaneseLexiconDataFb>(
                                  dict_fbb.GetBufferPointer())));

  flatbuffers::FlatBufferBuilder swv_fbb;
  const auto empty_entries = swv_fbb.CreateVector(
      std::vector<flatbuffers::Offset<counter_suffix::SuffixWordMapEntry>>{});
  const auto map_offset =
      counter_suffix::CreateSuffixWordMapData(swv_fbb, empty_entries);
  const auto empty_exception_map = swv_fbb.CreateVector(
      std::vector<flatbuffers::Offset<counter_suffix::ExceptionRuleMapping>>{});
  const auto rules_offset = counter_suffix::CreateSuffixWordVerbalizerRules(
      swv_fbb, empty_exception_map);
  swv_fbb.Finish(counter_suffix::CreateSuffixWordVerbalizerData(
      swv_fbb, map_offset, rules_offset));
  counter_suffix::SuffixWordVerbalizer verbalizer(
      flatbuffers::GetRoot<counter_suffix::SuffixWordVerbalizerData>(
          swv_fbb.GetBufferPointer()));
  ABSL_ASSERT_OK(verbalizer.status());

  flatbuffers::FlatBufferBuilder initial_accent_fbb;
  const auto accent_config = CreateJapaneseAccentFeatureExtractorConfig(
      initial_accent_fbb, JapaneseAccentFeatureExtractor::kLatestVersion);
  initial_accent_fbb.Finish(CreateJapaneseAccentFeatureExtractorData(
      initial_accent_fbb, accent_config, /*indexer=*/0));
  const auto* initial_accent_data =
      flatbuffers::GetRoot<JapaneseAccentFeatureExtractorData>(
          initial_accent_fbb.GetBufferPointer());

  const AnnotatedSentence sent = mecari::ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "東京"
      pron_parts {
        pron: "とーきょー"
        accent { begin_group: true type: 0 }
      }
    }
    tokens {
      surface: "は"
      pron_parts {
        pron: "わ"
        accent { begin_group: false type: 0 }
      }
    }
    tokens {
      surface: "日本"
      pron_parts {
        pron: "にほん"
        accent { begin_group: true type: 2 }
      }
    }
  )pb");

  const JapaneseLatticePopulatorResources lp_resources{
      &lexicon,
      &verbalizer,
      /*monetary_data=*/nullptr,
      /*time_zone_data=*/nullptr,
      /*japanese_transliterator=*/nullptr,
      PronType::kProns};

  auto run_train = [&](int lookup_cache_size, bool include_test_corpus)
      -> absl::StatusOr<flatbuffers::FlatBufferBuilder> {
    JapaneseTrainerSpec spec;
    auto* accent_spec = spec.mutable_pitch_accent_trainer_spec();
    accent_spec->mutable_optimizer_params()->mutable_arow_fobos()->set_r(0.5);
    accent_spec->mutable_optimizer_params()->mutable_arow_fobos()->set_c(0.1);
    accent_spec->set_max_epochs(3);
    accent_spec->set_lookup_cache_size(lookup_cache_size);

    PitchAccentTrainer trainer(lp_resources, spec, initial_accent_data);
    JapaneseAnalyzerWithLinearAccentScorerForTrain<JapaneseLatticeMecari>
        analyzer(lp_resources, trainer.mutable_feature_extractor());
    trainer.set_analyzer(&analyzer);

    TrainingCorpus train_corpus;
    *train_corpus.add_sentences() = sent;
    ABSL_RETURN_IF_ERROR(
        trainer.AddCorpus(/*is_test=*/false, std::move(train_corpus)));
    if (include_test_corpus) {
      TrainingCorpus test_corpus;
      *test_corpus.add_sentences() = sent;
      ABSL_RETURN_IF_ERROR(
          trainer.AddCorpus(/*is_test=*/true, std::move(test_corpus)));
    }

    JapaneseModelMetadata metadata;
    return trainer.Train(spec, /*num_lattice_builder_threads=*/1, &metadata);
  };

  // Invalid lookup_cache_size values (-1, 1) are rejected upfront.
  EXPECT_EQ(run_train(/*lookup_cache_size=*/-1, true).status().code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(run_train(/*lookup_cache_size=*/1, true).status().code(),
            absl::StatusCode::kInvalidArgument);

  // lookup_cache_size == 0 omits lookup_cache.
  ABSL_ASSERT_OK_AND_ASSIGN(
      const flatbuffers::FlatBufferBuilder uncached_fbb,
      run_train(/*lookup_cache_size=*/0, /*include_test_corpus=*/true));
  const auto* uncached_data =
      flatbuffers::GetRoot<JapaneseAccentFeatureExtractorData>(
          uncached_fbb.GetBufferPointer());
  EXPECT_EQ(uncached_data->indexer()->lookup_cache(), nullptr);

  // Training with train_corpus only (empty test_corpus) still populates
  // lookup_cache via Flush() during warmup.
  ABSL_ASSERT_OK_AND_ASSIGN(
      const flatbuffers::FlatBufferBuilder train_only_fbb,
      run_train(/*lookup_cache_size=*/64, /*include_test_corpus=*/false));
  const auto* train_only_data =
      flatbuffers::GetRoot<JapaneseAccentFeatureExtractorData>(
          train_only_fbb.GetBufferPointer());
  ASSERT_NE(train_only_data->indexer()->lookup_cache(), nullptr);
  EXPECT_EQ(train_only_data->indexer()->lookup_cache()->entries()->size(), 64u);

  // lookup_cache_size == 64 populates a 16-byte-aligned 64-entry lookup_cache
  // and produces identical accent predictions to the uncached model.
  ABSL_ASSERT_OK_AND_ASSIGN(
      const flatbuffers::FlatBufferBuilder cached_fbb,
      run_train(/*lookup_cache_size=*/64, /*include_test_corpus=*/true));
  const auto* cached_data =
      flatbuffers::GetRoot<JapaneseAccentFeatureExtractorData>(
          cached_fbb.GetBufferPointer());
  ASSERT_NE(cached_data->indexer()->lookup_cache(), nullptr);
  const auto* entries = cached_data->indexer()->lookup_cache()->entries();
  ASSERT_EQ(entries->size(), 64u);
  EXPECT_GE(cached_fbb.GetBufferMinAlignment(), 16u);
  EXPECT_EQ((entries->Data() - cached_fbb.GetBufferPointer()) % 16, 0);

  const auto fi = subako_nlp::FeatureIndexer::New(cached_data->indexer());
  ABSL_ASSERT_OK(fi->status());
  EXPECT_EQ(fi->lookup_cache_size(), 64u);

  std::size_t populated_slots = 0;
  for (std::size_t i = 0; i < entries->size(); ++i) {
    if (entries->Get(i)->fingerprint() != 0) ++populated_slots;
  }
  EXPECT_GT(populated_slots, 0u);

  auto predict_accents = [&](const JapaneseAccentFeatureExtractorData* data)
      -> absl::StatusOr<std::string> {
    JapaneseAccentFeatureExtractor fe(data, &verbalizer);
    ABSL_RETURN_IF_ERROR(fe.status());
    JapaneseAnalyzerWithLinearAccentScorer<JapaneseLatticeMecari> analyzer(
        lp_resources, &fe);
    JapaneseLatticeMecari lattice;
    ABSL_RETURN_IF_ERROR(lattice.SetText("東京は日本"));
    auto* n0 = lattice.Insert(0, 2);
    n0->set_prons({{"とーきょー"}});
    n0->subnodes[0].set_pron("とーきょー");
    auto* n1 = lattice.Insert(2, 3);
    n1->set_prons({{"わ"}});
    n1->subnodes[0].set_pron("わ");
    auto* n2 = lattice.Insert(3, 5);
    n2->set_prons({{"にほん"}});
    n2->subnodes[0].set_pron("にほん");
    const std::vector<JapaneseNodeMecari*> path{n0, n1, n2};
    ABSL_RETURN_IF_ERROR(
        analyzer.PredictAccents(&lattice, path, /*diagnostics=*/nullptr));
    std::string out;
    for (const JapaneseNodeMecari* node : path) {
      for (const auto& subnode : node->subnodes) {
        const auto accent = subnode.accent();
        if (accent.has_value()) {
          absl::StrAppend(&out, subnode.pron(), ":",
                          accent->phrase_start ? "B" : "I", accent->type, " ");
        }
      }
    }
    return out;
  };

  ABSL_ASSERT_OK_AND_ASSIGN(const std::string uncached_accents,
                            predict_accents(uncached_data));
  ABSL_ASSERT_OK_AND_ASSIGN(const std::string cached_accents,
                            predict_accents(cached_data));
  EXPECT_FALSE(cached_accents.empty());
  EXPECT_EQ(cached_accents, uncached_accents);
}

TEST(PitchAccentTrainerLookupCacheTest,
     TestCorpusDoesNotAffectLookupCacheFrequencies) {
  JapaneseDictionaryBuilder dict_builder;
  ABSL_ASSERT_OK(dict_builder.Add("東京", "とーきょー", {0}));
  ABSL_ASSERT_OK(dict_builder.Add("は", "わ", {0}));
  ABSL_ASSERT_OK(dict_builder.Add("日本", "にほん", {2}));
  ABSL_ASSERT_OK(dict_builder.Add("大阪", "おおさか", {0}));
  ABSL_ASSERT_OK(dict_builder.Add("京都", "きょーと", {1}));
  flatbuffers::FlatBufferBuilder dict_fbb;
  ABSL_ASSERT_OK_AND_ASSIGN(const auto dict_offset,
                            dict_builder.Build(&dict_fbb));
  dict_fbb.Finish(dict_offset);
  ABSL_ASSERT_OK_AND_ASSIGN(
      const auto lexicon, HamlexJapaneseLexicon::From(
                              flatbuffers::GetRoot<HamlexJapaneseLexiconDataFb>(
                                  dict_fbb.GetBufferPointer())));

  flatbuffers::FlatBufferBuilder swv_fbb;
  const auto empty_entries = swv_fbb.CreateVector(
      std::vector<flatbuffers::Offset<counter_suffix::SuffixWordMapEntry>>{});
  const auto map_offset =
      counter_suffix::CreateSuffixWordMapData(swv_fbb, empty_entries);
  const auto empty_exception_map = swv_fbb.CreateVector(
      std::vector<flatbuffers::Offset<counter_suffix::ExceptionRuleMapping>>{});
  const auto rules_offset = counter_suffix::CreateSuffixWordVerbalizerRules(
      swv_fbb, empty_exception_map);
  swv_fbb.Finish(counter_suffix::CreateSuffixWordVerbalizerData(
      swv_fbb, map_offset, rules_offset));
  counter_suffix::SuffixWordVerbalizer verbalizer(
      flatbuffers::GetRoot<counter_suffix::SuffixWordVerbalizerData>(
          swv_fbb.GetBufferPointer()));
  ABSL_ASSERT_OK(verbalizer.status());

  flatbuffers::FlatBufferBuilder initial_accent_fbb;
  const auto accent_config = CreateJapaneseAccentFeatureExtractorConfig(
      initial_accent_fbb, JapaneseAccentFeatureExtractor::kLatestVersion);
  initial_accent_fbb.Finish(CreateJapaneseAccentFeatureExtractorData(
      initial_accent_fbb, accent_config, /*indexer=*/0));
  const auto* initial_accent_data =
      flatbuffers::GetRoot<JapaneseAccentFeatureExtractorData>(
          initial_accent_fbb.GetBufferPointer());

  const AnnotatedSentence train_sent = mecari::ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "東京"
      pron_parts {
        pron: "とーきょー"
        accent { begin_group: true type: 0 }
      }
    }
    tokens {
      surface: "は"
      pron_parts {
        pron: "わ"
        accent { begin_group: false type: 0 }
      }
    }
    tokens {
      surface: "日本"
      pron_parts {
        pron: "にほん"
        accent { begin_group: true type: 2 }
      }
    }
  )pb");
  const AnnotatedSentence test_only_sent = mecari::ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "大阪"
      pron_parts {
        pron: "おおさか"
        accent { begin_group: true type: 0 }
      }
    }
    tokens {
      surface: "は"
      pron_parts {
        pron: "わ"
        accent { begin_group: false type: 0 }
      }
    }
    tokens {
      surface: "京都"
      pron_parts {
        pron: "きょーと"
        accent { begin_group: true type: 1 }
      }
    }
  )pb");

  const JapaneseLatticePopulatorResources lp_resources{
      &lexicon,
      &verbalizer,
      /*monetary_data=*/nullptr,
      /*time_zone_data=*/nullptr,
      /*japanese_transliterator=*/nullptr,
      PronType::kProns};

  auto extract_cached_fps = [&](int test_only_in_train_reps,
                                int test_only_in_test_reps)
      -> absl::StatusOr<std::vector<std::uint32_t>> {
    JapaneseTrainerSpec spec;
    auto* accent_spec = spec.mutable_pitch_accent_trainer_spec();
    accent_spec->mutable_optimizer_params()->mutable_arow_fobos()->set_r(0.5);
    accent_spec->mutable_optimizer_params()->mutable_arow_fobos()->set_c(0.1);
    accent_spec->set_max_epochs(2);
    accent_spec->set_lookup_cache_size(8);

    PitchAccentTrainer trainer(lp_resources, spec, initial_accent_data);
    JapaneseAnalyzerWithLinearAccentScorerForTrain<JapaneseLatticeMecari>
        analyzer(lp_resources, trainer.mutable_feature_extractor());
    trainer.set_analyzer(&analyzer);

    TrainingCorpus train_corpus;
    *train_corpus.add_sentences() = train_sent;
    for (int i = 0; i < test_only_in_train_reps; ++i) {
      *train_corpus.add_sentences() = test_only_sent;
    }
    ABSL_RETURN_IF_ERROR(
        trainer.AddCorpus(/*is_test=*/false, std::move(train_corpus)));

    if (test_only_in_test_reps > 0) {
      TrainingCorpus test_corpus;
      for (int i = 0; i < test_only_in_test_reps; ++i) {
        *test_corpus.add_sentences() = test_only_sent;
      }
      ABSL_RETURN_IF_ERROR(
          trainer.AddCorpus(/*is_test=*/true, std::move(test_corpus)));
    }

    JapaneseModelMetadata metadata;
    ABSL_ASSIGN_OR_RETURN(
        const flatbuffers::FlatBufferBuilder fbb,
        trainer.Train(spec, /*num_lattice_builder_threads=*/1, &metadata));
    const auto* accent_data =
        flatbuffers::GetRoot<JapaneseAccentFeatureExtractorData>(
            fbb.GetBufferPointer());
    if (accent_data == nullptr || accent_data->indexer() == nullptr ||
        accent_data->indexer()->lookup_cache() == nullptr ||
        accent_data->indexer()->lookup_cache()->entries() == nullptr) {
      return absl::InternalError(
          "Missing lookup_cache entries in accent_scorer");
    }
    const auto* entries = accent_data->indexer()->lookup_cache()->entries();
    std::vector<std::uint32_t> fps;
    fps.reserve(entries->size());
    for (std::size_t i = 0; i < entries->size(); ++i) {
      fps.push_back(entries->Get(i)->fingerprint());
    }
    return fps;
  };

  ABSL_ASSERT_OK_AND_ASSIGN(const auto train_only_fps,
                            extract_cached_fps(/*test_only_in_train_reps=*/0,
                                               /*test_only_in_test_reps=*/0));
  ABSL_ASSERT_OK_AND_ASSIGN(const auto with_heavy_test_fps,
                            extract_cached_fps(/*test_only_in_train_reps=*/0,
                                               /*test_only_in_test_reps=*/20));
  ABSL_ASSERT_OK_AND_ASSIGN(const auto with_heavy_train_fps,
                            extract_cached_fps(/*test_only_in_train_reps=*/20,
                                               /*test_only_in_test_reps=*/0));

  EXPECT_EQ(with_heavy_test_fps, train_only_fps);
  EXPECT_NE(with_heavy_train_fps, train_only_fps);
}

}  // namespace
}  // namespace mecari::japanese
