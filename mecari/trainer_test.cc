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

#include "mecari/trainer.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "absl/container/flat_hash_map.h"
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
#include "mecari/analyzer_diagnostics.h"
#include "mecari/corpus.pb.h"
#include "mecari/counter_suffix/suffix_word_map.lite.fbs.h"
#include "mecari/counter_suffix/suffix_word_verbalizer.lite.fbs.h"
#include "mecari/counter_suffix/suffix_word_verbalizer_rules.lite.fbs.h"
#include "mecari/filesystem.h"
#include "mecari/japanese_analyzer_linear_for_train.h"
#include "mecari/japanese_analyzer_linear_pron_only.h"
#include "mecari/japanese_analyzer_linear_pron_only_resources.h"
#include "mecari/japanese_feature_extractor.h"
#include "mecari/japanese_feature_extractor.lite.fbs.h"
#include "mecari/japanese_feature_extractor_config.lite.fbs.h"
#include "mecari/japanese_lattice_mecari.h"
#include "mecari/japanese_lattice_populator.lite.fbs.h"
#include "mecari/japanese_lattice_populator_resources.h"
#include "mecari/japanese_model.pb.h"
#include "mecari/japanese_model_linear.lite.fbs.h"
#include "mecari/japanese_model_linear_pron_only.lite.fbs.h"
#include "mecari/japanese_node_mecari.h"
#include "mecari/lexicon/builder/japanese_dictionary_builder.h"
#include "mecari/lexicon/japanese_lexicon.h"
#include "mecari/model.pb.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor.lite.fbs.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor_config.lite.fbs.h"
#include "mecari/pron_type.h"
#include "mecari/testing/parse_text_proto.h"
#include "mecari/trainer_common.h"
#include "protobuf-matchers/protocol-buffer-matchers.h"
#include "subako_nlp/flatbuffers/flatbuffers_build.h"
#include "subako_nlp/structured_perceptron/evaluation.pb.h"
#include "subako_nlp/structured_perceptron/feature.h"
#include "subako_nlp/structured_perceptron/feature_indexer.h"
#include "subako_nlp/structured_perceptron/feature_indexer.lite.fbs.h"
#include "subako_nlp/structured_perceptron/feature_indexer_build.h"
#include "subako_nlp/structured_perceptron/mutable_feature_indexer.h"
#include "subako_nlp/structured_perceptron/trainer/optimizer_params.pb.h"

namespace mecari {
namespace {

using ::mecari::ParseTextProtoOrDie;
using ::testing::_;
using ::testing::Invoke;

absl::StatusOr<std::vector<JapaneseNodeMecari*>> MakeTestNodes(
    JapaneseLatticeMecari* lattice) {
  ABSL_RETURN_IF_ERROR(lattice->SetText("abc"));

  std::vector<JapaneseNodeMecari*> node(6);
  node[0] = lattice->Insert(0, 1);
  node[1] = lattice->Insert(0, 2);
  node[2] = lattice->Insert(0, 2);
  node[3] = lattice->Insert(1, 2);
  node[4] = lattice->Insert(1, 3);
  node[5] = lattice->Insert(2, 3);

  for (subako_nlp::IndexedFloatFeature::IndexType i = 0; i < node.size(); ++i) {
    ABSL_ASSIGN_OR_RETURN(
        auto* feature, lattice->mutable_allocator()
                           ->template New<subako_nlp::IndexedFloatFeature>(1));
    feature[0] = {i, 1.0};
    node[i]->feature_vector = absl::MakeSpan(feature, 1);
  }

  return node;
}

TEST(TrainerTest, GetGradientVectorTest) {
  JapaneseLatticeMecari lattice;

  ABSL_ASSERT_OK_AND_ASSIGN(auto node, MakeTestNodes(&lattice));

  subako_nlp::IndexedFloatFeatureVector result;

  const auto get_gradient_vector =
      [](const std::vector<JapaneseNodeMecari*>& oracle,
         const std::vector<JapaneseNodeMecari*>& predicted,
         subako_nlp::IndexedFloatFeatureVector* grad) {
        StructuredLearningInstance<>::GetGradientVector(oracle, predicted,
                                                        grad);
      };

  get_gradient_vector({node[0]}, {node[0]}, &result);
  EXPECT_TRUE(result.empty());

  get_gradient_vector({node[0]}, {node[1]}, &result);
  result.Sort();
  EXPECT_EQ("0:1 1:-1", result.ToString());

  get_gradient_vector({node[0]}, {node[0], node[1]}, &result);
  EXPECT_EQ("1:-1", result.ToString());

  get_gradient_vector({node[0], node[2]}, {node[0], node[1]}, &result);
  result.Sort();
  EXPECT_EQ("1:-1 2:1", result.ToString());

  get_gradient_vector({node[0], node[1], node[2]}, {node[3], node[4], node[5]},
                      &result);
  result.Sort();
  EXPECT_EQ("0:1 1:1 2:1 3:-1 4:-1 5:-1", result.ToString());

  node[0]->add_attribute(JapaneseNodeMecari::PARTIAL_NODE);
  node[1]->add_attribute(JapaneseNodeMecari::PARTIAL_NODE);

  get_gradient_vector({node[0]}, {node[0]}, &result);
  EXPECT_TRUE(result.empty());

  get_gradient_vector({node[0]}, {node[1]}, &result);
  EXPECT_TRUE(result.empty());

  get_gradient_vector({node[0], node[2]}, {node[1], node[2]}, &result);
  EXPECT_TRUE(result.empty());

  get_gradient_vector({node[0], node[2]}, {node[1], node[3]}, &result);
  result.Sort();
  EXPECT_EQ("2:1 3:-1", result.ToString());
}

TEST(TrainerTest, EvaluateTest) {
  JapaneseLatticeMecari lattice;
  ABSL_ASSERT_OK_AND_ASSIGN(auto node, MakeTestNodes(&lattice));

  subako_nlp::evaluation::ConfusionMatrix result;

  auto check_result = [&result](int exact, int true_positive,
                                int false_negative, int false_positive) {
    EXPECT_EQ(exact, result.exact());
    EXPECT_EQ(true_positive, result.true_positive());
    EXPECT_EQ(false_negative, result.false_negative());
    EXPECT_EQ(false_positive, result.false_positive());
    EXPECT_EQ(0, result.true_negative());
  };

  TrainerSharedTransientBuffer transient;
  const auto evaluate = [&transient](
                            const std::vector<JapaneseNodeMecari*>& oracle,
                            const std::vector<JapaneseNodeMecari*>& predicted,
                            subako_nlp::evaluation::ConfusionMatrix* cmatrix) {
    return StructuredLearningInstance<>::Evaluate(oracle, predicted, cmatrix,
                                                  &transient);
  };

  evaluate({node[0]}, {node[0]}, &result);
  check_result(1, 1, 0, 0);

  evaluate({node[0]}, {node[1]}, &result);
  check_result(0, 0, 1, 1);

  evaluate({node[0]}, {node[0], node[1]}, &result);
  check_result(0, 1, 0, 1);

  evaluate({node[0], node[1]}, {node[0]}, &result);
  check_result(0, 1, 1, 0);

  evaluate({node[0], node[2]}, {node[0], node[1]}, &result);
  check_result(0, 1, 1, 1);

  evaluate({node[0], node[1], node[2]}, {node[3], node[4], node[5]}, &result);
  check_result(0, 0, 3, 3);

  node[0]->add_attribute(JapaneseNodeMecari::PARTIAL_NODE);
  node[1]->add_attribute(JapaneseNodeMecari::PARTIAL_NODE);

  evaluate({node[0]}, {node[0]}, &result);
  check_result(1, 0, 0, 0);

  evaluate({node[0]}, {node[1]}, &result);
  check_result(1, 0, 0, 0);

  evaluate({node[0]}, {node[2]}, &result);
  check_result(0, 0, 0, 1);

  evaluate({node[2]}, {node[0]}, &result);
  check_result(0, 0, 1, 0);

  evaluate({node[0], node[2]}, {node[1], node[2]}, &result);
  check_result(1, 1, 0, 0);
}

namespace {

template <typename LatticeT>
class MockFeatureExtractor {
 public:
  explicit MockFeatureExtractor(
      const subako_nlp::BaseFeatureIndexer* feature_indexer)
      : feature_indexer_(feature_indexer) {}

  MOCK_METHOD(absl::Status, PopulateFeatureVector,
              (const JapaneseFeatureExtractorGlobalAnalysis&, LatticeT*,
               typename LatticeT::value_type*),
              (const));

  absl::Status status() const { return absl::OkStatus(); }

  const subako_nlp::BaseFeatureIndexer* indexer() const {
    return feature_indexer_;
  }

  JapaneseFeatureExtractorGlobalAnalysis AnalyzeLattice(
      LatticeT* lattice, AnalyzerDiagnostics* diagnostics = nullptr) const {
    return JapaneseFeatureExtractorGlobalAnalysis{};
  }

  absl::Status PopulateFeatureVectorConcrete(
      const JapaneseFeatureExtractorGlobalAnalysis&, LatticeT* lattice,
      typename LatticeT::value_type* node) const {
    static const auto* const kMap =
        new absl::flat_hash_map<absl::string_view,
                                subako_nlp::IndexedFloatFeature::IndexType>{
            {"あ", 0},   {"あい", 1}, {"い", 2},
            {"いう", 3}, {"う", 4},   {"あいう", 5}};
    ABSL_ASSIGN_OR_RETURN(
        auto* feature, lattice->mutable_allocator()
                           ->template New<subako_nlp::IndexedFloatFeature>(1));
    feature[0] = {kMap->find(node->surface())->second, 1.0f};
    node->feature_vector = absl::MakeSpan(feature, 1);
    return absl::OkStatus();
  }

 private:
  const subako_nlp::BaseFeatureIndexer* feature_indexer_;
};

}  // namespace

TEST(TrainerTest, InstanceTest) {
  JapaneseDictionaryBuilder builder;

  ABSL_EXPECT_OK(builder.Add("あ", "あ"));
  ABSL_EXPECT_OK(builder.Add("あい", "あべ"));
  ABSL_EXPECT_OK(builder.Add("い", "べ"));
  ABSL_EXPECT_OK(builder.Add("いう", "べし"));
  ABSL_EXPECT_OK(builder.Add("う", "し"));
  ABSL_EXPECT_OK(builder.Add("あいう", "あべし"));
  flatbuffers::FlatBufferBuilder fbb;
  ABSL_ASSERT_OK_AND_ASSIGN(auto dic_data_offset, builder.Build(&fbb));
  ABSL_ASSERT_OK_AND_ASSIGN(
      const auto lexicon,
      HamlexJapaneseLexicon::From(
          flatbuffers::GetTemporaryPointer(fbb, dic_data_offset)));

  subako_nlp::MutableFeatureIndexer fi{
      subako_nlp::FeatureIndexerHashFunction::XXHASH32};
  auto* w = fi.mutable_weight_vector();
  w->resize(6, -0.01);
  (*w)[5] = 1.0;  // "あいう"

  const MockFeatureExtractor<JapaneseLatticeMecari> mock_fe(&fi);
  EXPECT_CALL(mock_fe, PopulateFeatureVector(_, _, _))
      .Times(6)
      .WillRepeatedly(Invoke(
          &mock_fe, &MockFeatureExtractor<
                        JapaneseLatticeMecari>::PopulateFeatureVectorConcrete));

  const JapaneseAnalyzerLinearForTrain<
      JapaneseLatticeMecari, MockFeatureExtractor<JapaneseLatticeMecari>>
      analyzer(
          JapaneseLatticePopulatorResources{&lexicon, nullptr, nullptr, nullptr,
                                            nullptr, PronType::kProns},
          &mock_fe, nullptr);

  const AnnotatedSentence oracle = ParseTextProtoOrDie(R"doc(
     tokens { surface: "あ" pron_parts { pron: "あ" } }
     tokens { surface: "い" pron_parts { pron: "べ" } }
     tokens { surface: "う" pron_parts { pron: "し" } }
)doc");

  TrainerSharedTransientBuffer transient;
  auto shared_data = StructuredLearningInstanceSharedData{
      /*populate_best_path_features=*/true, &transient};

  JapaneseLatticeMecari lattice;
  TextDictionary unknown_tokens;
  TrainerLatticeBuilder lattice_builder(&analyzer);
  ABSL_ASSERT_OK(lattice_builder.Build(oracle, lattice, &unknown_tokens));

  StructuredLearningInstance inst(/*is_test=*/false, analyzer, oracle,
                                  std::move(lattice), /*shard_id=*/0,
                                  &shared_data, /*instance_index=*/0);
  inst.ThreadSafeInit();
  auto result = inst.Decode(*fi.mutable_weight_vector());
  result.gradient.Sort();

  EXPECT_EQ("0:1 2:1 4:1 5:-1", result.gradient.ToString());
  EXPECT_EQ(4.0, result.loss);
  EXPECT_EQ(0, result.cmatrix.exact());
  EXPECT_EQ(0, result.cmatrix.true_positive());
  EXPECT_EQ(3, result.cmatrix.false_negative());
  EXPECT_EQ(1, result.cmatrix.false_positive());
  EXPECT_EQ(0, result.cmatrix.true_negative());
}

TEST(TrainerTest, LatticeBuilderSkipAllocateFeatureVectorsTest) {
  JapaneseDictionaryBuilder builder;
  ABSL_EXPECT_OK(builder.Add("あ", "あ"));
  flatbuffers::FlatBufferBuilder fbb;
  ABSL_ASSERT_OK_AND_ASSIGN(auto dic_data_offset, builder.Build(&fbb));
  ABSL_ASSERT_OK_AND_ASSIGN(
      const auto lexicon,
      HamlexJapaneseLexicon::From(
          flatbuffers::GetTemporaryPointer(fbb, dic_data_offset)));

  subako_nlp::MutableFeatureIndexer fi{
      subako_nlp::FeatureIndexerHashFunction::XXHASH32};
  const MockFeatureExtractor<JapaneseLatticeMecari> mock_fe(&fi);
  const JapaneseAnalyzerLinearForTrain<
      JapaneseLatticeMecari, MockFeatureExtractor<JapaneseLatticeMecari>>
      analyzer(
          JapaneseLatticePopulatorResources{&lexicon, nullptr, nullptr, nullptr,
                                            nullptr, PronType::kProns},
          &mock_fe, nullptr);

  const AnnotatedSentence oracle = ParseTextProtoOrDie(R"doc(
     tokens { surface: "あ" pron_parts { pron: "あ" } }
)doc");

  JapaneseLatticeMecari lattice;
  TextDictionary unknown_tokens;
  TrainerLatticeBuilder lattice_builder(&analyzer,
                                        /*populate_best_path_features=*/true);
  ABSL_ASSERT_OK(lattice_builder.Build(oracle, lattice, &unknown_tokens));
  for (const auto& node : lattice.each_begin_node()) {
    EXPECT_TRUE(node.feature_vector.empty());
  }
}

TEST(TrainerTest, ParallelLatticeBuilderAssignsShardIdTest) {
  JapaneseDictionaryBuilder builder;
  ABSL_EXPECT_OK(builder.Add("あ", "あ"));
  flatbuffers::FlatBufferBuilder fbb;
  ABSL_ASSERT_OK_AND_ASSIGN(auto dic_data_offset, builder.Build(&fbb));
  ABSL_ASSERT_OK_AND_ASSIGN(
      const auto lexicon,
      HamlexJapaneseLexicon::From(
          flatbuffers::GetTemporaryPointer(fbb, dic_data_offset)));

  subako_nlp::MutableFeatureIndexer fi{
      subako_nlp::FeatureIndexerHashFunction::XXHASH32};
  const MockFeatureExtractor<JapaneseLatticeMecari> mock_fe(&fi);
  using Analyzer = JapaneseAnalyzerLinearForTrain<
      JapaneseLatticeMecari, MockFeatureExtractor<JapaneseLatticeMecari>>;
  const Analyzer analyzer(
      JapaneseLatticePopulatorResources{&lexicon, nullptr, nullptr, nullptr,
                                        nullptr, PronType::kProns},
      &mock_fe, nullptr);

  TrainingCorpus corpus;
  *corpus.add_sentences() = ParseTextProtoOrDie(R"doc(
     tokens { surface: "あ" pron_parts { pron: "あ" } }
  )doc");
  *corpus.add_sentences() = ParseTextProtoOrDie(R"doc(
     tokens { surface: "あ" pron_parts { pron: "あ" } }
  )doc");

  TextDictionary unknown_tokens;
  ParallelTrainerLatticeBuilder<Analyzer> parallel_builder(2, &analyzer);
  ABSL_ASSERT_OK(
      parallel_builder.Build(corpus, &unknown_tokens,
                             [&](std::size_t i, JapaneseLatticeMecari&& lattice,
                                 std::size_t shard_id) -> absl::Status {
                               EXPECT_LT(shard_id, 2);
                               return absl::OkStatus();
                             }));
}

struct MinimalLinearModelFixture {
  flatbuffers::FlatBufferBuilder swv_fbb;
  flatbuffers::FlatBufferBuilder lp_fbb;
  flatbuffers::FlatBufferBuilder initial_model_fbb;

  const JapaneseAnalyzerWithLinearNodeAndAccentScorerData* initial_model()
      const {
    return GetJapaneseAnalyzerWithLinearNodeAndAccentScorerData(
        initial_model_fbb.GetBufferPointer());
  }
};

absl::StatusOr<MinimalLinearModelFixture> MakeMinimalLinearModelFixture(
    absl::Span<const std::pair<absl::string_view, absl::string_view>>
        dict_entries,
    bool with_cached_initial_scorers = false) {
  JapaneseDictionaryBuilder dict_builder;
  for (const auto& [surface, pron] : dict_entries) {
    ABSL_RETURN_IF_ERROR(dict_builder.Add(surface, pron));
  }
  flatbuffers::FlatBufferBuilder dict_fbb;
  ABSL_ASSIGN_OR_RETURN(const auto dict_offset, dict_builder.Build(&dict_fbb));
  dict_fbb.Finish(dict_offset);

  MinimalLinearModelFixture fixture;
  const auto empty_entries = fixture.swv_fbb.CreateVector(
      std::vector<flatbuffers::Offset<counter_suffix::SuffixWordMapEntry>>{});
  const auto map_offset =
      counter_suffix::CreateSuffixWordMapData(fixture.swv_fbb, empty_entries);
  const auto empty_exception_map = fixture.swv_fbb.CreateVector(
      std::vector<flatbuffers::Offset<counter_suffix::ExceptionRuleMapping>>{});
  const auto rules_offset = counter_suffix::CreateSuffixWordVerbalizerRules(
      fixture.swv_fbb, empty_exception_map);
  fixture.swv_fbb.Finish(counter_suffix::CreateSuffixWordVerbalizerData(
      fixture.swv_fbb, map_offset, rules_offset));

  const auto nested_dict =
      subako_nlp::CreateVectorFromFlatBufferBuilder(dict_fbb, &fixture.lp_fbb);
  const auto nested_swv = subako_nlp::CreateVectorFromFlatBufferBuilder(
      fixture.swv_fbb, &fixture.lp_fbb);
  fixture.lp_fbb.Finish(CreateJapaneseLatticePopulatorData(
      fixture.lp_fbb, nested_swv, /*monetary_data=*/0, /*time_zone_data=*/0,
      nested_dict, JapaneseOutputType::HIRAGANA_PRONUNCIATION,
      /*foreign_to_kana_model_data=*/0));

  flatbuffers::FlatBufferBuilder node_fbb;
  const auto empty_trie = node_fbb.CreateVector(std::vector<std::uint8_t>{});
  const auto node_config = CreateJapaneseFeatureExtractorConfig(
      node_fbb, /*left_context_width=*/2, empty_trie, /*version=*/3);
  flatbuffers::FlatBufferBuilder accent_fbb;
  const auto accent_config = CreateJapaneseAccentFeatureExtractorConfig(
      accent_fbb, JapaneseAccentFeatureExtractor::kLatestVersion);

  if (with_cached_initial_scorers) {
    const std::vector<std::uint32_t> keys{10u, 20u};
    const subako_nlp::FloatFeatureWeightVector weights{{1.0f, -1.0f}};
    const absl::flat_hash_map<std::uint32_t,
                              subako_nlp::IndexedFloatFeature::IndexType>
        dic{{10u, 0}, {20u, 1}};
    const std::vector<std::uint32_t> counts{100u, 50u};
    const subako_nlp::FeatureLookupCacheOptions cache_opts{.max_entries = 16};

    ABSL_ASSIGN_OR_RETURN(const auto node_cache,
                          subako_nlp::BuildFeatureLookupCache(
                              dic, counts, keys, cache_opts, node_fbb));
    ABSL_ASSIGN_OR_RETURN(
        const auto node_indexer,
        subako_nlp::BuildFeatureIndexerDataFromVectors(
            keys, weights, kTrainerHashFunction, &node_fbb, node_cache));
    node_fbb.Finish(CreateJapaneseFeatureExtractorData(node_fbb, node_config,
                                                       node_indexer));

    ABSL_ASSIGN_OR_RETURN(const auto accent_cache,
                          subako_nlp::BuildFeatureLookupCache(
                              dic, counts, keys, cache_opts, accent_fbb));
    ABSL_ASSIGN_OR_RETURN(
        const auto accent_indexer,
        subako_nlp::BuildFeatureIndexerDataFromVectors(
            keys, weights, kTrainerHashFunction, &accent_fbb, accent_cache));
    accent_fbb.Finish(CreateJapaneseAccentFeatureExtractorData(
        accent_fbb, accent_config, accent_indexer));
  } else {
    node_fbb.Finish(CreateJapaneseFeatureExtractorData(node_fbb, node_config,
                                                       /*indexer=*/0));
    accent_fbb.Finish(CreateJapaneseAccentFeatureExtractorData(
        accent_fbb, accent_config, /*indexer=*/0));
  }

  const auto lp_vec = subako_nlp::CreateVectorFromFlatBufferBuilder(
      fixture.lp_fbb, &fixture.initial_model_fbb);
  const auto node_vec = subako_nlp::CreateVectorFromFlatBufferBuilder(
      node_fbb, &fixture.initial_model_fbb);
  const auto accent_vec = subako_nlp::CreateVectorFromFlatBufferBuilder(
      accent_fbb, &fixture.initial_model_fbb);
  FinishJapaneseAnalyzerWithLinearNodeAndAccentScorerDataBuffer(
      fixture.initial_model_fbb,
      CreateJapaneseAnalyzerWithLinearNodeAndAccentScorerData(
          fixture.initial_model_fbb, lp_vec, node_vec, accent_vec));
  return fixture;
}

TEST(TrainerTest, TrainsWithAndWithoutLookupCache) {
  ABSL_ASSERT_OK_AND_ASSIGN(const MinimalLinearModelFixture fixture,
                            MakeMinimalLinearModelFixture({
                                {"東京", "とーきょー"},
                                {"東京", "ひがしきょー"},
                                {"日本", "にほん"},
                                {"日本", "にっぽん"},
                                {"は", "わ"},
                                {"は", "は"},
                                {"です", "です"},
                            }));
  const auto* initial_model = fixture.initial_model();

  const AnnotatedSentence sent1 = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "東京"
      pron_parts { pron: "とーきょー" }
    }
    tokens {
      surface: "は"
      pron_parts { pron: "わ" }
    }
    tokens {
      surface: "日本"
      pron_parts { pron: "にほん" }
    }
    tokens {
      surface: "です"
      pron_parts { pron: "です" }
    }
  )pb");
  const AnnotatedSentence sent2 = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "日本"
      pron_parts { pron: "にほん" }
    }
    tokens {
      surface: "は"
      pron_parts { pron: "わ" }
    }
    tokens {
      surface: "東京"
      pron_parts { pron: "とーきょー" }
    }
    tokens {
      surface: "です"
      pron_parts { pron: "です" }
    }
  )pb");

  auto run_train =
      [&](int lookup_cache_size, std::size_t warmup_size,
          bool include_test_corpus) -> absl::StatusOr<Trainer::TrainResult> {
    JapaneseTrainerSpec ja_spec;
    ja_spec.set_pron_type(JapaneseTrainerSpec::PRON_TYPE_PRONS);
    ja_spec.set_output_model_type(JapaneseTrainerSpec::OUTPUT_LINEAR_PRON_ONLY);
    auto* path_spec = ja_spec.mutable_path_trainer_spec();
    path_spec->mutable_optimizer_params()->mutable_arow_fobos()->set_r(0.5);
    path_spec->mutable_optimizer_params()->mutable_arow_fobos()->set_c(0.1);
    path_spec->set_max_epochs(3);
    path_spec->set_lookup_cache_size(lookup_cache_size);
    ja_spec.mutable_pitch_accent_trainer_spec()->set_skip_train(true);

    TrainerSpec spec;
    if (!spec.mutable_language_spec()->PackFrom(ja_spec)) {
      return absl::InternalError("Failed to pack JapaneseTrainerSpec");
    }

    Trainer trainer(&spec, initial_model);
    ABSL_RETURN_IF_ERROR(trainer.status());
    trainer.InitLatticeBuilder(/*num_lattice_builder_threads=*/1);

    TrainingCorpus train_corpus;
    *train_corpus.add_sentences() = sent1;
    *train_corpus.add_sentences() = sent2;
    *train_corpus.add_sentences() = sent1;

    TextDictionary unknown_tokens;
    auto train_shared = trainer.MakeSharedData();
    auto test_shared = trainer.MakeSharedTestData();
    ABSL_RETURN_IF_ERROR(trainer.PrepareDataset(train_corpus, /*is_test=*/false,
                                                unknown_tokens, train_shared,
                                                warmup_size));
    if (include_test_corpus) {
      TrainingCorpus test_corpus;
      *test_corpus.add_sentences() = sent1;
      *test_corpus.add_sentences() = sent2;
      ABSL_RETURN_IF_ERROR(trainer.PrepareDataset(test_corpus, /*is_test=*/true,
                                                  unknown_tokens, test_shared,
                                                  /*warmup_size=*/0));
    }

    TextDictionary empty_dict;
    return trainer.Train(spec, /*num_lattice_builder_threads=*/1, empty_dict,
                         empty_dict);
  };

  // Invalid lookup_cache_size values (-1, 1) are rejected upfront.
  EXPECT_EQ(run_train(/*lookup_cache_size=*/-1, /*warmup_size=*/1, true)
                .status()
                .code(),
            absl::StatusCode::kInvalidArgument);
  EXPECT_EQ(run_train(/*lookup_cache_size=*/1, /*warmup_size=*/1, true)
                .status()
                .code(),
            absl::StatusCode::kInvalidArgument);

  // Training with lookup_cache_size == 0 omits lookup_cache.
  ABSL_ASSERT_OK_AND_ASSIGN(
      const Trainer::TrainResult uncached_res,
      run_train(/*lookup_cache_size=*/0, /*warmup_size=*/1, true));
  ASSERT_TRUE(uncached_res.node_scorer.has_value());
  const auto* uncached_fe_data =
      flatbuffers::GetRoot<JapaneseFeatureExtractorData>(
          uncached_res.node_scorer->GetBufferPointer());
  EXPECT_EQ(uncached_fe_data->indexer()->lookup_cache(), nullptr);

  // Training with warmup covering all training sentences and no test corpus
  // still populates lookup_cache via Flush().
  ABSL_ASSERT_OK_AND_ASSIGN(
      const Trainer::TrainResult warmup_only_res,
      run_train(/*lookup_cache_size=*/64, /*warmup_size=*/10,
                /*include_test_corpus=*/false));
  ASSERT_TRUE(warmup_only_res.node_scorer.has_value());
  const auto* warmup_only_fe_data =
      flatbuffers::GetRoot<JapaneseFeatureExtractorData>(
          warmup_only_res.node_scorer->GetBufferPointer());
  ASSERT_NE(warmup_only_fe_data->indexer()->lookup_cache(), nullptr);
  EXPECT_EQ(warmup_only_fe_data->indexer()->lookup_cache()->entries()->size(),
            64u);

  // Training with lookup_cache_size == 64 populates a 64-entry lookup_cache,
  // preserves 16-byte relative alignment in the nested model FlatBuffer, and
  // produces identical analysis results to the uncached model.
  ABSL_ASSERT_OK_AND_ASSIGN(
      const Trainer::TrainResult cached_res,
      run_train(/*lookup_cache_size=*/64, /*warmup_size=*/1, true));
  ASSERT_TRUE(cached_res.node_scorer.has_value());
  const auto* cached_fe_data =
      flatbuffers::GetRoot<JapaneseFeatureExtractorData>(
          cached_res.node_scorer->GetBufferPointer());
  ASSERT_NE(cached_fe_data->indexer()->lookup_cache(), nullptr);
  const auto cached_fi =
      subako_nlp::FeatureIndexer::New(cached_fe_data->indexer());
  ABSL_ASSERT_OK(cached_fi->status());
  EXPECT_EQ(cached_fi->lookup_cache_size(), 64u);

  std::size_t populated_slots = 0;
  const auto* entries = cached_fe_data->indexer()->lookup_cache()->entries();
  for (std::size_t i = 0; i < entries->size(); ++i) {
    if (entries->Get(i)->fingerprint() != 0) ++populated_slots;
  }
  EXPECT_GT(populated_slots, 0u);

  auto make_analyzer = [&](const flatbuffers::FlatBufferBuilder& scorer_fbb,
                           bool check_16byte_alignment)
      -> absl::StatusOr<JapaneseAnalyzerLinearPronOnly<JapaneseLatticeMecari>> {
    flatbuffers::FlatBufferBuilder model_fbb;
    const auto lp_off = subako_nlp::CreateVectorFromFlatBufferBuilder(
        fixture.lp_fbb, &model_fbb);
    const auto node_off =
        subako_nlp::CreateVectorFromFlatBufferBuilder(scorer_fbb, &model_fbb);
    FinishJapaneseAnalyzerWithLinearNodeScorerDataBuffer(
        model_fbb, CreateJapaneseAnalyzerWithLinearNodeScorerData(
                       model_fbb, lp_off, node_off));
    if (check_16byte_alignment) {
      EXPECT_GE(model_fbb.GetBufferMinAlignment(), 16u);
      const auto* root = GetJapaneseAnalyzerWithLinearNodeScorerData(
          model_fbb.GetBufferPointer());
      const auto* nested_entries =
          root->node_scorer_nested_root()->indexer()->lookup_cache()->entries();
      EXPECT_EQ((nested_entries->Data() - model_fbb.GetBufferPointer()) % 16,
                0);
    }
    auto buf = std::make_unique<std::string>(
        reinterpret_cast<const char*>(model_fbb.GetBufferPointer()),
        model_fbb.GetSize());
    ABSL_ASSIGN_OR_RETURN(
        auto res, OwnedJapaneseAnalyzerLinearPronOnlyResources::BuildFromRoot(
                      std::move(buf)));
    return JapaneseAnalyzerLinearPronOnly<JapaneseLatticeMecari>(
        std::move(res));
  };

  auto format_analysis =
      [](const JapaneseAnalyzerLinearPronOnly<JapaneseLatticeMecari>& analyzer,
         absl::string_view text) -> absl::StatusOr<std::string> {
    JapaneseLatticeMecari lattice;
    ABSL_ASSIGN_OR_RETURN(
        const auto nodes,
        analyzer.Analyze(text, &lattice, /*diagnostics=*/nullptr));
    std::string out;
    for (const JapaneseNodeMecari* node : nodes) {
      absl::StrAppend(&out, node->surface(), "/", node->concat_pron(), " ");
    }
    return out;
  };

  ABSL_ASSERT_OK_AND_ASSIGN(const auto uncached_analyzer,
                            make_analyzer(*uncached_res.node_scorer,
                                          /*check_16byte_alignment=*/false));
  ABSL_ASSERT_OK_AND_ASSIGN(
      const auto cached_analyzer,
      make_analyzer(*cached_res.node_scorer, /*check_16byte_alignment=*/true));
  for (const absl::string_view text :
       {"東京は日本です", "日本は東京です", "東京は東京です"}) {
    ABSL_ASSERT_OK_AND_ASSIGN(const std::string uncached_out,
                              format_analysis(uncached_analyzer, text));
    ABSL_ASSERT_OK_AND_ASSIGN(const std::string cached_out,
                              format_analysis(cached_analyzer, text));
    EXPECT_EQ(cached_out, uncached_out);
  }
}

TEST(TrainerTest, TestCorpusDoesNotAffectLookupCacheFrequencies) {
  ABSL_ASSERT_OK_AND_ASSIGN(const MinimalLinearModelFixture fixture,
                            MakeMinimalLinearModelFixture({
                                {"東京", "とーきょー"},
                                {"東京", "ひがしきょー"},
                                {"日本", "にほん"},
                                {"日本", "にっぽん"},
                                {"大阪", "おおさか"},
                                {"大阪", "だいさか"},
                                {"京都", "きょーと"},
                                {"京都", "みやこ"},
                                {"は", "わ"},
                                {"は", "は"},
                                {"です", "です"},
                            }));
  const auto* initial_model = fixture.initial_model();

  const AnnotatedSentence train_sent = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "東京"
      pron_parts { pron: "とーきょー" }
    }
    tokens {
      surface: "は"
      pron_parts { pron: "わ" }
    }
    tokens {
      surface: "日本"
      pron_parts { pron: "にほん" }
    }
    tokens {
      surface: "です"
      pron_parts { pron: "です" }
    }
  )pb");
  const AnnotatedSentence test_only_sent = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "大阪"
      pron_parts { pron: "おおさか" }
    }
    tokens {
      surface: "は"
      pron_parts { pron: "わ" }
    }
    tokens {
      surface: "京都"
      pron_parts { pron: "きょーと" }
    }
    tokens {
      surface: "です"
      pron_parts { pron: "です" }
    }
  )pb");

  auto extract_cached_fps = [&](int test_only_in_train_reps,
                                int test_only_in_test_reps)
      -> absl::StatusOr<std::vector<std::uint32_t>> {
    JapaneseTrainerSpec ja_spec;
    ja_spec.set_pron_type(JapaneseTrainerSpec::PRON_TYPE_PRONS);
    ja_spec.set_output_model_type(JapaneseTrainerSpec::OUTPUT_LINEAR_PRON_ONLY);
    auto* path_spec = ja_spec.mutable_path_trainer_spec();
    path_spec->mutable_optimizer_params()->mutable_arow_fobos()->set_r(0.5);
    path_spec->mutable_optimizer_params()->mutable_arow_fobos()->set_c(0.1);
    path_spec->set_max_epochs(2);
    path_spec->set_lookup_cache_size(64);
    ja_spec.mutable_pitch_accent_trainer_spec()->set_skip_train(true);

    TrainerSpec spec;
    if (!spec.mutable_language_spec()->PackFrom(ja_spec)) {
      return absl::InternalError("Failed to pack JapaneseTrainerSpec");
    }

    Trainer trainer(&spec, initial_model);
    ABSL_RETURN_IF_ERROR(trainer.status());
    trainer.InitLatticeBuilder(/*num_lattice_builder_threads=*/1);

    TrainingCorpus train_corpus;
    *train_corpus.add_sentences() = train_sent;
    for (int i = 0; i < test_only_in_train_reps; ++i) {
      *train_corpus.add_sentences() = test_only_sent;
    }
    TextDictionary unknown_tokens;
    auto train_shared = trainer.MakeSharedData();
    auto test_shared = trainer.MakeSharedTestData();
    ABSL_RETURN_IF_ERROR(trainer.PrepareDataset(train_corpus, /*is_test=*/false,
                                                unknown_tokens, train_shared,
                                                /*warmup_size=*/1));

    if (test_only_in_test_reps > 0) {
      TrainingCorpus test_corpus;
      for (int i = 0; i < test_only_in_test_reps; ++i) {
        *test_corpus.add_sentences() = test_only_sent;
      }
      ABSL_RETURN_IF_ERROR(trainer.PrepareDataset(test_corpus, /*is_test=*/true,
                                                  unknown_tokens, test_shared,
                                                  /*warmup_size=*/0));
    }

    TextDictionary empty_dict;
    ABSL_ASSIGN_OR_RETURN(const Trainer::TrainResult res,
                          trainer.Train(spec, /*num_lattice_builder_threads=*/1,
                                        empty_dict, empty_dict));
    if (!res.node_scorer.has_value()) {
      return absl::InternalError("Missing node_scorer in TrainResult");
    }
    const auto* fe_data = flatbuffers::GetRoot<JapaneseFeatureExtractorData>(
        res.node_scorer->GetBufferPointer());
    if (fe_data == nullptr || fe_data->indexer() == nullptr ||
        fe_data->indexer()->lookup_cache() == nullptr ||
        fe_data->indexer()->lookup_cache()->entries() == nullptr) {
      return absl::InternalError("Missing lookup_cache entries in node_scorer");
    }
    const auto* entries = fe_data->indexer()->lookup_cache()->entries();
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

TEST(TrainerTest,
     BuildModelDataPreserves16ByteAlignmentForSkippedCachedScorers) {
  ABSL_ASSERT_OK_AND_ASSIGN(
      const MinimalLinearModelFixture fixture,
      MakeMinimalLinearModelFixture({{"東京", "とーきょー"}},
                                    /*with_cached_initial_scorers=*/true));
  const auto* initial_model = fixture.initial_model();

  const std::string swv_path =
      absl::StrCat(::testing::TempDir(), "/build_model_data_swv.fb");
  const std::string monetary_path =
      absl::StrCat(::testing::TempDir(), "/build_model_data_monetary.fb");
  const std::string tz_path =
      absl::StrCat(::testing::TempDir(), "/build_model_data_tz.fb");
  ABSL_ASSERT_OK(filesystem::SetContents(
      swv_path, fixture.swv_fbb.GetBufferPointer(), fixture.swv_fbb.GetSize()));
  ABSL_ASSERT_OK(filesystem::SetContents(monetary_path, "dummy_monetary",
                                         /*is_binary=*/true));
  ABSL_ASSERT_OK(
      filesystem::SetContents(tz_path, "dummy_tz", /*is_binary=*/true));

  TextDictionary text_dict;
  {
    auto* entry = text_dict.add_entries();
    entry->set_surface("東京");
    entry->add_pron_parts()->set_pron("とーきょー");
  }
  {
    auto* entry = text_dict.add_entries();
    entry->set_surface("日本");
    entry->add_pron_parts()->set_pron("にほん");
  }

  for (const auto output_type :
       {JapaneseTrainerSpec::OUTPUT_LINEAR,
        JapaneseTrainerSpec::OUTPUT_LINEAR_PRON_ONLY}) {
    JapaneseTrainerSpec ja_spec;
    ja_spec.set_pron_type(JapaneseTrainerSpec::PRON_TYPE_PRONS);
    ja_spec.set_output_model_type(output_type);
    ja_spec.set_suffix_word_verbalizer_data_path(swv_path);
    ja_spec.set_monetary_data_path(monetary_path);
    ja_spec.set_time_zone_data_path(tz_path);
    ja_spec.mutable_path_trainer_spec()->set_skip_train(true);
    ja_spec.mutable_pitch_accent_trainer_spec()->set_skip_train(true);

    TrainerSpec spec;
    ASSERT_TRUE(spec.mutable_language_spec()->PackFrom(ja_spec));
    Trainer trainer(&spec, initial_model);
    ABSL_ASSERT_OK(trainer.status());

    // Empty TrainResult exercises copying initial scorers without retraining.
    ABSL_ASSERT_OK_AND_ASSIGN(
        const flatbuffers::FlatBufferBuilder model_fbb,
        trainer.BuildModelData(Trainer::TrainResult{}, text_dict));
    EXPECT_GE(model_fbb.GetBufferMinAlignment(), 16u);

    if (output_type == JapaneseTrainerSpec::OUTPUT_LINEAR) {
      const auto* root = GetJapaneseAnalyzerWithLinearNodeAndAccentScorerData(
          model_fbb.GetBufferPointer());
      for (const subako_nlp::FeatureIndexerData* idx :
           {root->node_scorer_nested_root()->indexer(),
            root->accent_scorer_nested_root()->indexer()}) {
        ASSERT_NE(idx->lookup_cache(), nullptr);
        const auto* entries = idx->lookup_cache()->entries();
        ASSERT_EQ(entries->size(), 16u);
        EXPECT_EQ((entries->Data() - model_fbb.GetBufferPointer()) % 16, 0);
        const auto fi = subako_nlp::FeatureIndexer::New(idx);
        ABSL_ASSERT_OK(fi->status());
        EXPECT_EQ(fi->lookup_cache_size(), 16u);
        EXPECT_EQ(fi->idFromFingerprint(10u), 0u);
        EXPECT_EQ(fi->idFromFingerprint(20u), 1u);
      }
    } else {
      const auto* root = GetJapaneseAnalyzerWithLinearNodeScorerData(
          model_fbb.GetBufferPointer());
      const auto* idx = root->node_scorer_nested_root()->indexer();
      ASSERT_NE(idx->lookup_cache(), nullptr);
      const auto* entries = idx->lookup_cache()->entries();
      ASSERT_EQ(entries->size(), 16u);
      EXPECT_EQ((entries->Data() - model_fbb.GetBufferPointer()) % 16, 0);
      const auto fi = subako_nlp::FeatureIndexer::New(idx);
      ABSL_ASSERT_OK(fi->status());
      EXPECT_EQ(fi->lookup_cache_size(), 16u);
      EXPECT_EQ(fi->idFromFingerprint(10u), 0u);
      EXPECT_EQ(fi->idFromFingerprint(20u), 1u);
    }
  }
}

}  // namespace
}  // namespace mecari
