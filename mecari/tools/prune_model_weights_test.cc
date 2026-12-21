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

#include "mecari/tools/prune_model_weights.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/string_view.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "flatbuffers/vector.h"
#include "gloop/util/coding/elias_fano/coding.h"
#include "gloop/util/coding/elias_fano/options.h"
#include "gloop/util/task/status_matchers.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "mecari/japanese_feature_extractor.lite.fbs.h"
#include "mecari/japanese_feature_extractor_config.lite.fbs.h"
#include "mecari/japanese_lattice_populator.lite.fbs.h"
#include "mecari/japanese_linear_model_manip.h"
#include "mecari/japanese_model_linear.lite.fbs.h"
#include "mecari/japanese_model_linear_pron_only.lite.fbs.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor.lite.fbs.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor_config.lite.fbs.h"
#include "protobuf-matchers/protocol-buffer-matchers.h"
#include "subako_nlp/flatbuffers/flatbuffers_build.h"
#include "subako_nlp/structured_perceptron/feature.h"
#include "subako_nlp/structured_perceptron/feature_indexer.h"
#include "subako_nlp/structured_perceptron/feature_indexer.lite.fbs.h"
#include "subako_nlp/structured_perceptron/feature_indexer_build.h"
#include "subako_nlp/structured_perceptron/feature_indexer_quantize.h"
#include "subako_nlp/structured_perceptron/trainer/quantize_weights.h"

namespace mecari {
namespace {

using ::subako_nlp::BuildFeatureIndexerDataFromVectors;
using ::subako_nlp::BuildFeatureLookupCache;
using ::subako_nlp::CreateVectorFromFlatBufferBuilder;
using ::subako_nlp::FeatureIndexer;
using ::subako_nlp::FeatureIndexerHashFunction;
using ::subako_nlp::FeatureLookupCacheOptions;
using ::subako_nlp::FloatFeatureWeightVector;
using ::subako_nlp::IndexedFloatFeature;

absl::StatusOr<flatbuffers::FlatBufferBuilder> MakeCachedModel() {
  // Keys with distinct magnitudes so keep_ratio = 0.5 reliably keeps {20, 40}
  // and prunes {10, 30}.
  const std::vector<std::uint32_t> keys{10, 20, 30, 40};
  const FloatFeatureWeightVector weights{{0.1f, 2.0f, -0.2f, -4.0f}};
  const absl::flat_hash_map<std::uint32_t, IndexedFloatFeature::IndexType> dic{
      {10u, 0}, {20u, 1}, {30u, 2}, {40u, 3}, {999u, 4},
  };
  const std::vector<std::uint32_t> counts{100, 90, 80, 70, 60};
  const FeatureLookupCacheOptions cache_opts{.max_entries = 16};

  flatbuffers::FlatBufferBuilder node_fbb;
  const auto empty_trie = node_fbb.CreateVector(std::vector<std::uint8_t>{});
  const auto node_config = CreateJapaneseFeatureExtractorConfig(
      node_fbb, /*left_context_width=*/2, empty_trie, /*version=*/3);
  ABSL_ASSIGN_OR_RETURN(
      const auto node_cache,
      BuildFeatureLookupCache(dic, counts, keys, cache_opts, node_fbb));
  ABSL_ASSIGN_OR_RETURN(const auto node_indexer,
                        BuildFeatureIndexerDataFromVectors(
                            keys, weights, FeatureIndexerHashFunction::XXHASH32,
                            &node_fbb, node_cache));
  node_fbb.Finish(
      CreateJapaneseFeatureExtractorData(node_fbb, node_config, node_indexer));

  flatbuffers::FlatBufferBuilder accent_fbb;
  const auto accent_config = CreateJapaneseAccentFeatureExtractorConfig(
      accent_fbb, JapaneseAccentFeatureExtractor::kLatestVersion);
  ABSL_ASSIGN_OR_RETURN(
      const auto accent_cache,
      BuildFeatureLookupCache(dic, counts, keys, cache_opts, accent_fbb));
  ABSL_ASSIGN_OR_RETURN(const auto accent_indexer,
                        BuildFeatureIndexerDataFromVectors(
                            keys, weights, FeatureIndexerHashFunction::XXHASH32,
                            &accent_fbb, accent_cache));
  accent_fbb.Finish(CreateJapaneseAccentFeatureExtractorData(
      accent_fbb, accent_config, accent_indexer));

  flatbuffers::FlatBufferBuilder lp_fbb;
  lp_fbb.Finish(CreateJapaneseLatticePopulatorData(
      lp_fbb, /*suffix_word_verbalizer=*/0, /*monetary_data=*/0,
      /*time_zone_data=*/0, /*dictionary=*/0,
      JapaneseOutputType::HIRAGANA_PRONUNCIATION,
      /*foreign_to_kana_model_data=*/0));

  flatbuffers::FlatBufferBuilder model_fbb;
  const auto lp_vec = CreateVectorFromFlatBufferBuilder(lp_fbb, &model_fbb);
  const auto node_vec = CreateVectorFromFlatBufferBuilder(node_fbb, &model_fbb);
  const auto accent_vec =
      CreateVectorFromFlatBufferBuilder(accent_fbb, &model_fbb);
  FinishJapaneseAnalyzerWithLinearNodeAndAccentScorerDataBuffer(
      model_fbb, CreateJapaneseAnalyzerWithLinearNodeAndAccentScorerData(
                     model_fbb, lp_vec, node_vec, accent_vec));
  return model_fbb;
}

absl::string_view BufferView(const flatbuffers::FlatBufferBuilder& fbb) {
  return absl::string_view(
      reinterpret_cast<const char*>(fbb.GetBufferPointer()), fbb.GetSize());
}

TEST(PruneModelWeightsTest, PruneRemapsLookupCacheAndPreservesAlignment) {
  ABSL_ASSERT_OK_AND_ASSIGN(const flatbuffers::FlatBufferBuilder model_fbb,
                            MakeCachedModel());
  const PruneModelWeightsOptions options{
      .keep_ratio = 0.5f,
      .ja_pitch_accents_keep_ratio = 0.5f,
  };
  ABSL_ASSERT_OK_AND_ASSIGN(
      const flatbuffers::FlatBufferBuilder pruned_fbb,
      PruneMecariModelWeights(BufferView(model_fbb), options));
  EXPECT_GE(pruned_fbb.GetBufferMinAlignment(), 16u);

  ABSL_ASSERT_OK_AND_ASSIGN(const auto model_data,
                            LoadMecariModelData(BufferView(pruned_fbb)));
  for (const subako_nlp::FeatureIndexerData* idx_data :
       {model_data.node_scorer_root->indexer(),
        model_data.accent_scorer_root->indexer()}) {
    ASSERT_NE(idx_data->lookup_cache(), nullptr);
    const auto* entries = idx_data->lookup_cache()->entries();
    ASSERT_EQ(entries->size(), 16u);
    EXPECT_EQ((entries->Data() - pruned_fbb.GetBufferPointer()) % 16, 0);

    const auto fi = FeatureIndexer::New(idx_data);
    ABSL_ASSERT_OK(fi->status());
    EXPECT_EQ(fi->size(), 2u);
    EXPECT_EQ(fi->lookup_cache_size(), 16u);
    EXPECT_EQ(fi->idFromFingerprint(10u), IndexedFloatFeature::kInvalidIndex);
    EXPECT_EQ(fi->idFromFingerprint(20u), 0u);
    EXPECT_EQ(fi->idFromFingerprint(30u), IndexedFloatFeature::kInvalidIndex);
    EXPECT_EQ(fi->idFromFingerprint(40u), 1u);
    EXPECT_EQ(fi->idFromFingerprint(999u), IndexedFloatFeature::kInvalidIndex);

    std::size_t populated_slots = 0;
    bool saw_20 = false;
    bool saw_40 = false;
    bool saw_pruned = false;
    for (std::size_t i = 0; i < entries->size(); ++i) {
      const std::uint32_t fp = entries->Get(i)->fingerprint();
      const std::uint32_t id = entries->Get(i)->id();
      if (fp == 0u) {
        EXPECT_EQ(id, 0u);
      } else if (fp == 20u) {
        ++populated_slots;
        saw_20 = true;
        EXPECT_EQ(id, 0u);
      } else if (fp == 40u) {
        ++populated_slots;
        saw_40 = true;
        EXPECT_EQ(id, 1u);
      } else {
        ++populated_slots;
        saw_pruned = true;
        EXPECT_EQ(id, IndexedFloatFeature::kInvalidIndex);
      }
    }
    EXPECT_GT(populated_slots, 0u);
    EXPECT_TRUE(saw_20);
    EXPECT_TRUE(saw_40);
    EXPECT_TRUE(saw_pruned);
  }
}

TEST(PruneModelWeightsTest, KeepAllPreservesCacheAnd16ByteAlignment) {
  ABSL_ASSERT_OK_AND_ASSIGN(const flatbuffers::FlatBufferBuilder model_fbb,
                            MakeCachedModel());
  const PruneModelWeightsOptions options{
      .keep_ratio = 1.0f,
      .ja_pitch_accents_keep_ratio = 1.0f,
  };
  ABSL_ASSERT_OK_AND_ASSIGN(
      const flatbuffers::FlatBufferBuilder out_fbb,
      PruneMecariModelWeights(BufferView(model_fbb), options));
  EXPECT_GE(out_fbb.GetBufferMinAlignment(), 16u);

  ABSL_ASSERT_OK_AND_ASSIGN(const auto model_data,
                            LoadMecariModelData(BufferView(out_fbb)));
  for (const subako_nlp::FeatureIndexerData* idx_data :
       {model_data.node_scorer_root->indexer(),
        model_data.accent_scorer_root->indexer()}) {
    ASSERT_NE(idx_data->lookup_cache(), nullptr);
    const auto* entries = idx_data->lookup_cache()->entries();
    ASSERT_EQ(entries->size(), 16u);
    EXPECT_EQ((entries->Data() - out_fbb.GetBufferPointer()) % 16, 0);
    const auto fi = FeatureIndexer::New(idx_data);
    ABSL_ASSERT_OK(fi->status());
    EXPECT_EQ(fi->size(), 4u);
    EXPECT_EQ(fi->lookup_cache_size(), 16u);
    EXPECT_EQ(fi->idFromFingerprint(10u), 0u);
    EXPECT_EQ(fi->idFromFingerprint(40u), 3u);
  }
}

TEST(PruneModelWeightsTest, RejectsOutOfRangeKeepRatio) {
  ABSL_ASSERT_OK_AND_ASSIGN(const flatbuffers::FlatBufferBuilder model_fbb,
                            MakeCachedModel());
  const float kNaN = std::numeric_limits<float>::quiet_NaN();
  for (const float bad_ratio : {-0.1f, 1.5f, kNaN}) {
    EXPECT_EQ(PruneMecariModelWeights(
                  BufferView(model_fbb),
                  PruneModelWeightsOptions{.keep_ratio = bad_ratio})
                  .status()
                  .code(),
              absl::StatusCode::kInvalidArgument);
    EXPECT_EQ(
        PruneMecariModelWeights(
            BufferView(model_fbb),
            PruneModelWeightsOptions{.ja_pitch_accents_keep_ratio = bad_ratio})
            .status()
            .code(),
        absl::StatusCode::kInvalidArgument);
  }
}

TEST(PruneModelWeightsTest, PrunesUncachedPronOnlyModel) {
  const std::vector<std::uint32_t> keys{10, 20, 30, 40};
  const FloatFeatureWeightVector weights{{0.1f, 2.0f, -0.2f, -4.0f}};

  flatbuffers::FlatBufferBuilder node_fbb;
  const auto empty_trie = node_fbb.CreateVector(std::vector<std::uint8_t>{});
  const auto node_config = CreateJapaneseFeatureExtractorConfig(
      node_fbb, /*left_context_width=*/2, empty_trie, /*version=*/3);
  ABSL_ASSERT_OK_AND_ASSIGN(
      const auto node_indexer,
      BuildFeatureIndexerDataFromVectors(
          keys, weights, FeatureIndexerHashFunction::XXHASH32, &node_fbb));
  node_fbb.Finish(
      CreateJapaneseFeatureExtractorData(node_fbb, node_config, node_indexer));

  flatbuffers::FlatBufferBuilder lp_fbb;
  lp_fbb.Finish(CreateJapaneseLatticePopulatorData(
      lp_fbb, /*suffix_word_verbalizer=*/0, /*monetary_data=*/0,
      /*time_zone_data=*/0, /*dictionary=*/0,
      JapaneseOutputType::HIRAGANA_PRONUNCIATION,
      /*foreign_to_kana_model_data=*/0));

  flatbuffers::FlatBufferBuilder model_fbb;
  const auto lp_vec = CreateVectorFromFlatBufferBuilder(lp_fbb, &model_fbb);
  const auto node_vec = CreateVectorFromFlatBufferBuilder(node_fbb, &model_fbb);
  FinishJapaneseAnalyzerWithLinearNodeScorerDataBuffer(
      model_fbb, CreateJapaneseAnalyzerWithLinearNodeScorerData(
                     model_fbb, lp_vec, node_vec));

  ABSL_ASSERT_OK_AND_ASSIGN(
      const flatbuffers::FlatBufferBuilder pruned_fbb,
      PruneMecariModelWeights(BufferView(model_fbb),
                              PruneModelWeightsOptions{.keep_ratio = 0.5f}));
  ABSL_ASSERT_OK_AND_ASSIGN(const auto model_data,
                            LoadMecariModelData(BufferView(pruned_fbb)));
  EXPECT_EQ(model_data.accent_scorer, nullptr);
  const auto* idx_data = model_data.node_scorer_root->indexer();
  EXPECT_EQ(idx_data->lookup_cache(), nullptr);
  const auto fi = FeatureIndexer::New(idx_data);
  ABSL_ASSERT_OK(fi->status());
  EXPECT_EQ(fi->size(), 2u);
  EXPECT_EQ(fi->idFromFingerprint(10u), IndexedFloatFeature::kInvalidIndex);
  EXPECT_EQ(fi->idFromFingerprint(20u), 0u);
  EXPECT_EQ(fi->idFromFingerprint(30u), IndexedFloatFeature::kInvalidIndex);
  EXPECT_EQ(fi->idFromFingerprint(40u), 1u);
}

TEST(PruneModelWeightsTest, RejectsQuantizedModel) {
  const std::vector<std::uint32_t> keys{10, 20, 30, 40};
  const std::vector<std::uint32_t> quantized_weights{0, 1, 2, 3};
  std::vector<float> codebook(1u << 8, 0.0f);
  codebook[0] = 0.1f;
  codebook[1] = 2.0f;
  codebook[2] = -0.2f;
  codebook[3] = -4.0f;

  flatbuffers::FlatBufferBuilder quant_node_fbb;
  const auto empty_trie =
      quant_node_fbb.CreateVector(std::vector<std::uint8_t>{});
  const auto node_config = CreateJapaneseFeatureExtractorConfig(
      quant_node_fbb, /*left_context_width=*/2, empty_trie, /*version=*/3);
  ABSL_ASSERT_OK_AND_ASSIGN(
      const auto quant_indexer,
      subako_nlp::BuildQuantizedFeatureIndexerData(
          keys, subako_nlp::quantization::QuantizationType::FIXED8,
          quantized_weights, codebook, FeatureIndexerHashFunction::XXHASH32,
          &quant_node_fbb));
  quant_node_fbb.Finish(CreateJapaneseFeatureExtractorData(
      quant_node_fbb, node_config, quant_indexer));

  flatbuffers::FlatBufferBuilder lp_fbb;
  lp_fbb.Finish(CreateJapaneseLatticePopulatorData(
      lp_fbb, /*suffix_word_verbalizer=*/0, /*monetary_data=*/0,
      /*time_zone_data=*/0, /*dictionary=*/0,
      JapaneseOutputType::HIRAGANA_PRONUNCIATION,
      /*foreign_to_kana_model_data=*/0));

  flatbuffers::FlatBufferBuilder quant_model_fbb;
  const auto lp_vec =
      CreateVectorFromFlatBufferBuilder(lp_fbb, &quant_model_fbb);
  const auto node_vec =
      CreateVectorFromFlatBufferBuilder(quant_node_fbb, &quant_model_fbb);
  FinishJapaneseAnalyzerWithLinearNodeScorerDataBuffer(
      quant_model_fbb, CreateJapaneseAnalyzerWithLinearNodeScorerData(
                           quant_model_fbb, lp_vec, node_vec));

  EXPECT_EQ(
      PruneMecariModelWeights(BufferView(quant_model_fbb),
                              PruneModelWeightsOptions{.keep_ratio = 0.5f})
          .status()
          .code(),
      absl::StatusCode::kFailedPrecondition);
}

TEST(PruneModelWeightsTest, RejectsTruncatedAndCorruptModelBuffers) {
  for (const absl::string_view bad_buf :
       {absl::string_view(""), absl::string_view("1234"),
        absl::string_view("1234567"), absl::string_view("0000XXXX1234"),
        absl::string_view("\x08\x00\x00\x00MJL0\xff\xff\xff\xff", 12),
        absl::string_view("\x08\x00\x00\x00MJLL\xff\xff\xff\xff", 12)}) {
    EXPECT_EQ(PruneMecariModelWeights(
                  bad_buf, PruneModelWeightsOptions{.keep_ratio = 0.5f})
                  .status()
                  .code(),
              absl::StatusCode::kInvalidArgument);
  }
}

TEST(PruneModelWeightsTest, RejectsMissingConfigOrWeightsVectors) {
  flatbuffers::FlatBufferBuilder lp_fbb;
  lp_fbb.Finish(CreateJapaneseLatticePopulatorData(
      lp_fbb, /*suffix_word_verbalizer=*/0, /*monetary_data=*/0,
      /*time_zone_data=*/0, /*dictionary=*/0,
      JapaneseOutputType::HIRAGANA_PRONUNCIATION,
      /*foreign_to_kana_model_data=*/0));

  // Missing node_scorer config table.
  {
    const std::vector<std::uint32_t> keys{10, 20};
    const FloatFeatureWeightVector weights{{1.0f, 2.0f}};
    flatbuffers::FlatBufferBuilder node_fbb;
    ABSL_ASSERT_OK_AND_ASSIGN(
        const auto node_indexer,
        BuildFeatureIndexerDataFromVectors(
            keys, weights, FeatureIndexerHashFunction::XXHASH32, &node_fbb));
    node_fbb.Finish(CreateJapaneseFeatureExtractorData(node_fbb, /*config=*/0,
                                                       node_indexer));

    flatbuffers::FlatBufferBuilder model_fbb;
    const auto lp_vec = CreateVectorFromFlatBufferBuilder(lp_fbb, &model_fbb);
    const auto node_vec =
        CreateVectorFromFlatBufferBuilder(node_fbb, &model_fbb);
    FinishJapaneseAnalyzerWithLinearNodeScorerDataBuffer(
        model_fbb, CreateJapaneseAnalyzerWithLinearNodeScorerData(
                       model_fbb, lp_vec, node_vec));

    EXPECT_EQ(
        PruneMecariModelWeights(BufferView(model_fbb),
                                PruneModelWeightsOptions{.keep_ratio = 0.5f})
            .status()
            .code(),
        absl::StatusCode::kInvalidArgument);
  }

  // Missing float weights vector inside FeatureIndexerData.
  {
    flatbuffers::FlatBufferBuilder node_fbb;
    const auto empty_trie = node_fbb.CreateVector(std::vector<std::uint8_t>{});
    const auto node_config = CreateJapaneseFeatureExtractorConfig(
        node_fbb, /*left_context_width=*/2, empty_trie, /*version=*/3);
    const auto fb_keys = subako_nlp::BuildFeatureKeysData({10, 20}, &node_fbb);
    const auto fb_floats =
        subako_nlp::CreateFeatureWeightsFloats(node_fbb, /*weights=*/0);
    const auto node_indexer = subako_nlp::CreateFeatureIndexerData(
        node_fbb, fb_keys, subako_nlp::FeatureWeightsData::FeatureWeightsFloats,
        fb_floats.Union(), FeatureIndexerHashFunction::XXHASH32);
    node_fbb.Finish(CreateJapaneseFeatureExtractorData(node_fbb, node_config,
                                                       node_indexer));

    flatbuffers::FlatBufferBuilder model_fbb;
    const auto lp_vec = CreateVectorFromFlatBufferBuilder(lp_fbb, &model_fbb);
    const auto node_vec =
        CreateVectorFromFlatBufferBuilder(node_fbb, &model_fbb);
    FinishJapaneseAnalyzerWithLinearNodeScorerDataBuffer(
        model_fbb, CreateJapaneseAnalyzerWithLinearNodeScorerData(
                       model_fbb, lp_vec, node_vec));

    EXPECT_EQ(
        PruneMecariModelWeights(BufferView(model_fbb),
                                PruneModelWeightsOptions{.keep_ratio = 0.5f})
            .status()
            .code(),
        absl::StatusCode::kInvalidArgument);
  }
}

TEST(PruneModelWeightsTest, PrunesWithOmittedSalientDashTokensTrie) {
  const std::vector<std::uint32_t> keys{10, 20, 30, 40};
  const FloatFeatureWeightVector weights{{0.1f, 2.0f, -0.2f, -4.0f}};

  flatbuffers::FlatBufferBuilder node_fbb;
  const auto node_config = CreateJapaneseFeatureExtractorConfig(
      node_fbb, /*left_context_width=*/2, /*salient_dash_tokens_trie=*/0,
      /*version=*/3);
  ABSL_ASSERT_OK_AND_ASSIGN(
      const auto node_indexer,
      BuildFeatureIndexerDataFromVectors(
          keys, weights, FeatureIndexerHashFunction::XXHASH32, &node_fbb));
  node_fbb.Finish(
      CreateJapaneseFeatureExtractorData(node_fbb, node_config, node_indexer));

  flatbuffers::FlatBufferBuilder lp_fbb;
  lp_fbb.Finish(CreateJapaneseLatticePopulatorData(
      lp_fbb, /*suffix_word_verbalizer=*/0, /*monetary_data=*/0,
      /*time_zone_data=*/0, /*dictionary=*/0,
      JapaneseOutputType::HIRAGANA_PRONUNCIATION,
      /*foreign_to_kana_model_data=*/0));

  flatbuffers::FlatBufferBuilder model_fbb;
  const auto lp_vec = CreateVectorFromFlatBufferBuilder(lp_fbb, &model_fbb);
  const auto node_vec = CreateVectorFromFlatBufferBuilder(node_fbb, &model_fbb);
  FinishJapaneseAnalyzerWithLinearNodeScorerDataBuffer(
      model_fbb, CreateJapaneseAnalyzerWithLinearNodeScorerData(
                     model_fbb, lp_vec, node_vec));

  ABSL_ASSERT_OK_AND_ASSIGN(
      const flatbuffers::FlatBufferBuilder pruned_fbb,
      PruneMecariModelWeights(BufferView(model_fbb),
                              PruneModelWeightsOptions{.keep_ratio = 0.5f}));
  ABSL_ASSERT_OK_AND_ASSIGN(const auto model_data,
                            LoadMecariModelData(BufferView(pruned_fbb)));
  ASSERT_NE(model_data.node_scorer_root->config(), nullptr);
  EXPECT_EQ(model_data.node_scorer_root->config()->salient_dash_tokens_trie(),
            nullptr);
  const auto fi = FeatureIndexer::New(model_data.node_scorer_root->indexer());
  ABSL_ASSERT_OK(fi->status());
  EXPECT_EQ(fi->size(), 2u);
  EXPECT_EQ(fi->idFromFingerprint(20u), 0u);
  EXPECT_EQ(fi->idFromFingerprint(40u), 1u);
}

TEST(PruneModelWeightsTest, RejectsNullMalformedAndOutOfRangeEliasFanoKeys) {
  auto make_model_with_keys =
      [](flatbuffers::Offset<flatbuffers::Vector<std::uint8_t>> (*build_keys)(
             flatbuffers::FlatBufferBuilder&),
         const std::vector<float>& weights) {
        flatbuffers::FlatBufferBuilder node_fbb;
        const auto node_config = CreateJapaneseFeatureExtractorConfig(
            node_fbb, /*left_context_width=*/2, /*salient_dash_tokens_trie=*/0,
            /*version=*/3);
        const auto fb_keys = build_keys(node_fbb);
        const auto fb_weights_vec = node_fbb.CreateVector(weights);
        const auto fb_floats =
            subako_nlp::CreateFeatureWeightsFloats(node_fbb, fb_weights_vec);
        const auto node_indexer = subako_nlp::CreateFeatureIndexerData(
            node_fbb, fb_keys,
            subako_nlp::FeatureWeightsData::FeatureWeightsFloats,
            fb_floats.Union(), FeatureIndexerHashFunction::XXHASH32);
        node_fbb.Finish(CreateJapaneseFeatureExtractorData(
            node_fbb, node_config, node_indexer));

        flatbuffers::FlatBufferBuilder lp_fbb;
        lp_fbb.Finish(CreateJapaneseLatticePopulatorData(
            lp_fbb, /*suffix_word_verbalizer=*/0, /*monetary_data=*/0,
            /*time_zone_data=*/0, /*dictionary=*/0,
            JapaneseOutputType::HIRAGANA_PRONUNCIATION,
            /*foreign_to_kana_model_data=*/0));

        flatbuffers::FlatBufferBuilder model_fbb;
        const auto lp_vec =
            CreateVectorFromFlatBufferBuilder(lp_fbb, &model_fbb);
        const auto node_vec =
            CreateVectorFromFlatBufferBuilder(node_fbb, &model_fbb);
        FinishJapaneseAnalyzerWithLinearNodeScorerDataBuffer(
            model_fbb, CreateJapaneseAnalyzerWithLinearNodeScorerData(
                           model_fbb, lp_vec, node_vec));
        return model_fbb;
      };

  // Null keys vector.
  {
    const auto model_fbb = make_model_with_keys(
        [](flatbuffers::FlatBufferBuilder&) {
          return flatbuffers::Offset<flatbuffers::Vector<std::uint8_t>>(0);
        },
        {1.0f, 2.0f});
    EXPECT_EQ(
        PruneMecariModelWeights(BufferView(model_fbb),
                                PruneModelWeightsOptions{.keep_ratio = 0.5f})
            .status()
            .code(),
        absl::StatusCode::kInvalidArgument);
  }

  // Crafted garbage keys bytes.
  {
    const auto model_fbb = make_model_with_keys(
        [](flatbuffers::FlatBufferBuilder& fbb) {
          return fbb.CreateVector(std::vector<std::uint8_t>{1, 2, 3, 4});
        },
        {1.0f, 2.0f});
    EXPECT_EQ(
        PruneMecariModelWeights(BufferView(model_fbb),
                                PruneModelWeightsOptions{.keep_ratio = 0.5f})
            .status()
            .code(),
        absl::StatusCode::kInvalidArgument);
  }

  // Truncated valid Elias-Fano payload.
  {
    const auto model_fbb = make_model_with_keys(
        [](flatbuffers::FlatBufferBuilder& fbb) {
          elias_fano::Encoder2 encoder(elias_fano::Options::ALL);
          EXPECT_TRUE(encoder.Append(10u));
          EXPECT_TRUE(encoder.Append(20u));
          EXPECT_TRUE(encoder.Append(30u));
          EXPECT_TRUE(encoder.Append(40u));
          const absl::string_view encoded = encoder.Finalize();
          return fbb.CreateVector(
              reinterpret_cast<const std::uint8_t*>(encoded.data()),
              encoded.size() / 2);
        },
        {0.1f, 2.0f, -0.2f, -4.0f});
    EXPECT_EQ(
        PruneMecariModelWeights(BufferView(model_fbb),
                                PruneModelWeightsOptions{.keep_ratio = 0.5f})
            .status()
            .code(),
        absl::StatusCode::kInvalidArgument);
  }

  // Valid Elias-Fano payload whose max_value exceeds uint32_t range.
  {
    const auto model_fbb = make_model_with_keys(
        [](flatbuffers::FlatBufferBuilder& fbb) {
          elias_fano::Encoder2 encoder(elias_fano::Options::ALL);
          EXPECT_TRUE(encoder.Append(10u));
          EXPECT_TRUE(encoder.Append(std::uint64_t{1} << 33));
          const absl::string_view encoded = encoder.Finalize();
          return fbb.CreateVector(
              reinterpret_cast<const std::uint8_t*>(encoded.data()),
              encoded.size());
        },
        {1.0f, 2.0f});
    EXPECT_EQ(
        PruneMecariModelWeights(BufferView(model_fbb),
                                PruneModelWeightsOptions{.keep_ratio = 0.5f})
            .status()
            .code(),
        absl::StatusCode::kInvalidArgument);
  }
}

TEST(PruneModelWeightsTest, KeepZeroPrunesAllWeightsAndInvalidatesCache) {
  ABSL_ASSERT_OK_AND_ASSIGN(const flatbuffers::FlatBufferBuilder model_fbb,
                            MakeCachedModel());
  const PruneModelWeightsOptions options{
      .keep_ratio = 0.0f,
      .ja_pitch_accents_keep_ratio = 0.0f,
  };
  ABSL_ASSERT_OK_AND_ASSIGN(
      const flatbuffers::FlatBufferBuilder pruned_fbb,
      PruneMecariModelWeights(BufferView(model_fbb), options));
  EXPECT_GE(pruned_fbb.GetBufferMinAlignment(), 16u);

  ABSL_ASSERT_OK_AND_ASSIGN(const auto model_data,
                            LoadMecariModelData(BufferView(pruned_fbb)));
  for (const subako_nlp::FeatureIndexerData* idx_data :
       {model_data.node_scorer_root->indexer(),
        model_data.accent_scorer_root->indexer()}) {
    ASSERT_NE(idx_data->lookup_cache(), nullptr);
    const auto* entries = idx_data->lookup_cache()->entries();
    ASSERT_EQ(entries->size(), 16u);
    EXPECT_EQ((entries->Data() - pruned_fbb.GetBufferPointer()) % 16, 0);

    const auto fi = FeatureIndexer::New(idx_data);
    ABSL_ASSERT_OK(fi->status());
    EXPECT_EQ(fi->size(), 0u);
    std::size_t populated_slots = 0;
    for (std::size_t i = 0; i < entries->size(); ++i) {
      const std::uint32_t fp = entries->Get(i)->fingerprint();
      const std::uint32_t id = entries->Get(i)->id();
      if (fp == 0u) {
        EXPECT_EQ(id, 0u);
      } else {
        ++populated_slots;
        EXPECT_EQ(id, IndexedFloatFeature::kInvalidIndex);
      }
    }
    EXPECT_GT(populated_slots, 0u);
  }
}

TEST(PruneModelWeightsTest, KeepAllAllowsPartiallyTrainedAndQuantizedModels) {
  flatbuffers::FlatBufferBuilder lp_fbb;
  lp_fbb.Finish(CreateJapaneseLatticePopulatorData(
      lp_fbb, /*suffix_word_verbalizer=*/0, /*monetary_data=*/0,
      /*time_zone_data=*/0, /*dictionary=*/0,
      JapaneseOutputType::HIRAGANA_PRONUNCIATION,
      /*foreign_to_kana_model_data=*/0));

  // Partially-trained MJLL: accent_scorer has null indexer.
  {
    const std::vector<std::uint32_t> keys{10, 20};
    const FloatFeatureWeightVector weights{{1.0f, 2.0f}};
    flatbuffers::FlatBufferBuilder node_fbb;
    const auto node_config = CreateJapaneseFeatureExtractorConfig(
        node_fbb, /*left_context_width=*/2, /*salient_dash_tokens_trie=*/0,
        /*version=*/3);
    ABSL_ASSERT_OK_AND_ASSIGN(
        const auto node_indexer,
        BuildFeatureIndexerDataFromVectors(
            keys, weights, FeatureIndexerHashFunction::XXHASH32, &node_fbb));
    node_fbb.Finish(CreateJapaneseFeatureExtractorData(node_fbb, node_config,
                                                       node_indexer));

    flatbuffers::FlatBufferBuilder accent_fbb;
    const auto accent_config = CreateJapaneseAccentFeatureExtractorConfig(
        accent_fbb, JapaneseAccentFeatureExtractor::kLatestVersion);
    accent_fbb.Finish(CreateJapaneseAccentFeatureExtractorData(
        accent_fbb, accent_config, /*indexer=*/0));

    flatbuffers::FlatBufferBuilder model_fbb;
    const auto lp_vec = CreateVectorFromFlatBufferBuilder(lp_fbb, &model_fbb);
    const auto node_vec =
        CreateVectorFromFlatBufferBuilder(node_fbb, &model_fbb);
    const auto accent_vec =
        CreateVectorFromFlatBufferBuilder(accent_fbb, &model_fbb);
    FinishJapaneseAnalyzerWithLinearNodeAndAccentScorerDataBuffer(
        model_fbb, CreateJapaneseAnalyzerWithLinearNodeAndAccentScorerData(
                       model_fbb, lp_vec, node_vec, accent_vec));

    ABSL_ASSERT_OK_AND_ASSIGN(
        const flatbuffers::FlatBufferBuilder out_fbb,
        PruneMecariModelWeights(
            BufferView(model_fbb),
            PruneModelWeightsOptions{.keep_ratio = 1.0f,
                                     .ja_pitch_accents_keep_ratio = 1.0f}));
    ABSL_ASSERT_OK_AND_ASSIGN(const auto model_data,
                              LoadMecariModelData(BufferView(out_fbb)));
    ASSERT_NE(model_data.accent_scorer_root, nullptr);
    EXPECT_EQ(model_data.accent_scorer_root->indexer(), nullptr);

    // Attempting to prune the untrained accent_scorer returns InvalidArgument.
    EXPECT_EQ(PruneMecariModelWeights(
                  BufferView(model_fbb),
                  PruneModelWeightsOptions{.keep_ratio = 1.0f,
                                           .ja_pitch_accents_keep_ratio = 0.5f})
                  .status()
                  .code(),
              absl::StatusCode::kInvalidArgument);
  }

  // Quantized model copied verbatim when keep_ratio == 1.0.
  {
    const std::vector<std::uint32_t> keys{10, 20, 30, 40};
    const std::vector<std::uint32_t> quantized_weights{0, 1, 2, 3};
    std::vector<float> codebook(1u << 8, 0.0f);
    codebook[0] = 0.1f;
    codebook[1] = 2.0f;
    codebook[2] = -0.2f;
    codebook[3] = -4.0f;

    flatbuffers::FlatBufferBuilder quant_node_fbb;
    const auto node_config = CreateJapaneseFeatureExtractorConfig(
        quant_node_fbb, /*left_context_width=*/2,
        /*salient_dash_tokens_trie=*/0, /*version=*/3);
    ABSL_ASSERT_OK_AND_ASSIGN(
        const auto quant_indexer,
        subako_nlp::BuildQuantizedFeatureIndexerData(
            keys, subako_nlp::quantization::QuantizationType::FIXED8,
            quantized_weights, codebook, FeatureIndexerHashFunction::XXHASH32,
            &quant_node_fbb));
    quant_node_fbb.Finish(CreateJapaneseFeatureExtractorData(
        quant_node_fbb, node_config, quant_indexer));

    flatbuffers::FlatBufferBuilder quant_model_fbb;
    const auto lp_vec =
        CreateVectorFromFlatBufferBuilder(lp_fbb, &quant_model_fbb);
    const auto node_vec =
        CreateVectorFromFlatBufferBuilder(quant_node_fbb, &quant_model_fbb);
    FinishJapaneseAnalyzerWithLinearNodeScorerDataBuffer(
        quant_model_fbb, CreateJapaneseAnalyzerWithLinearNodeScorerData(
                             quant_model_fbb, lp_vec, node_vec));

    ABSL_ASSERT_OK_AND_ASSIGN(
        const flatbuffers::FlatBufferBuilder out_fbb,
        PruneMecariModelWeights(BufferView(quant_model_fbb),
                                PruneModelWeightsOptions{.keep_ratio = 1.0f}));
    ABSL_ASSERT_OK_AND_ASSIGN(const auto model_data,
                              LoadMecariModelData(BufferView(out_fbb)));
    EXPECT_EQ(model_data.node_scorer_root->indexer()->weights_type(),
              subako_nlp::FeatureWeightsData::FeatureWeightsQuantizedFixed8);
  }
}

TEST(PruneModelWeightsTest, RejectsLinearAccentModelMissingAccentScorer) {
  const std::vector<std::uint32_t> keys{10, 20};
  const FloatFeatureWeightVector weights{{1.0f, 2.0f}};
  flatbuffers::FlatBufferBuilder node_fbb;
  const auto node_config = CreateJapaneseFeatureExtractorConfig(
      node_fbb, /*left_context_width=*/2, /*salient_dash_tokens_trie=*/0,
      /*version=*/3);
  ABSL_ASSERT_OK_AND_ASSIGN(
      const auto node_indexer,
      BuildFeatureIndexerDataFromVectors(
          keys, weights, FeatureIndexerHashFunction::XXHASH32, &node_fbb));
  node_fbb.Finish(
      CreateJapaneseFeatureExtractorData(node_fbb, node_config, node_indexer));

  flatbuffers::FlatBufferBuilder lp_fbb;
  lp_fbb.Finish(CreateJapaneseLatticePopulatorData(
      lp_fbb, /*suffix_word_verbalizer=*/0, /*monetary_data=*/0,
      /*time_zone_data=*/0, /*dictionary=*/0,
      JapaneseOutputType::HIRAGANA_PRONUNCIATION,
      /*foreign_to_kana_model_data=*/0));

  flatbuffers::FlatBufferBuilder model_fbb;
  const auto lp_vec = CreateVectorFromFlatBufferBuilder(lp_fbb, &model_fbb);
  const auto node_vec = CreateVectorFromFlatBufferBuilder(node_fbb, &model_fbb);
  FinishJapaneseAnalyzerWithLinearNodeAndAccentScorerDataBuffer(
      model_fbb, CreateJapaneseAnalyzerWithLinearNodeAndAccentScorerData(
                     model_fbb, lp_vec, node_vec, /*accent_scorer=*/0));

  EXPECT_EQ(PruneMecariModelWeights(
                BufferView(model_fbb),
                PruneModelWeightsOptions{.keep_ratio = 1.0f,
                                         .ja_pitch_accents_keep_ratio = 1.0f})
                .status()
                .code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(PruneMecariModelWeights(
                BufferView(model_fbb),
                PruneModelWeightsOptions{.keep_ratio = 0.5f,
                                         .ja_pitch_accents_keep_ratio = 0.5f})
                .status()
                .code(),
            absl::StatusCode::kInvalidArgument);
}

}  // namespace
}  // namespace mecari
