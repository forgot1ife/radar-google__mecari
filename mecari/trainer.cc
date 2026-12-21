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

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/cleanup/cleanup.h"
#include "absl/container/flat_hash_map.h"
#include "absl/log/check.h"
#include "absl/log/log.h"
#include "absl/random/uniform_int_distribution.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/string_view.h"
#include "absl/types/span.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "flatbuffers/vector.h"
#include "gloop/base/sysinfo.h"
#include "gloop/strings/numbers.h"
#include "gloop/thread/fiber/bundle.h"
#include "gloop/thread/fiber/channel.h"
#include "gloop/thread/fiber/contrib/bounded_bundle/bounded_bundle.h"
#include "gloop/util/gtl/comparator.h"
#include "gloop/util/gtl/value_or_die.h"
#include "gloop/util/status/ret_check.h"
#include "google/protobuf/any.pb.h"
#include "google/protobuf/arena.h"
#include "google/protobuf/message.h"
#include "mecari/corpus.pb.h"
#include "mecari/corpus/sentence_has_accents.h"
#include "mecari/corpus_to_ltsv.h"
#include "mecari/evaluator.h"
#include "mecari/filesystem.h"
#include "mecari/io.h"
#include "mecari/japanese_analyzer_linear_for_train.h"
#include "mecari/japanese_feature_extractor.h"
#include "mecari/japanese_feature_extractor.lite.fbs.h"
#include "mecari/japanese_feature_extractor_data_manip.h"
#include "mecari/japanese_lattice_mecari.h"
#include "mecari/japanese_lattice_populator_data_builder.h"
#include "mecari/japanese_lattice_populator_resources.h"
#include "mecari/japanese_model.pb.h"
#include "mecari/japanese_model_linear.lite.fbs.h"
#include "mecari/japanese_model_linear_pron_only.lite.fbs.h"
#include "mecari/lexicon/builder/compile_japanese_lexicon_stats.pb.h"
#include "mecari/lexicon/builder/japanese_dictionary_builder.h"
#include "mecari/lexicon/builder/japanese_dictionary_prune.h"
#include "mecari/lexicon/japanese_lexicon.h"
#include "mecari/model.pb.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor.lite.fbs.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor_data_manip.h"
#include "mecari/pitch_accent/train/japanese_pitch_accent_trainer.h"
#include "mecari/pron_converter/pron_aligner_data_file_loader.h"
#include "mecari/pron_type.h"
#include "mecari/timer.h"
#include "mecari/trainer_common.h"
#include "subako_nlp/flatbuffers/flatbuffers_build.h"
#include "subako_nlp/structured_perceptron/concurrent_feature_collector.h"
#include "subako_nlp/structured_perceptron/feature_indexer.h"
#include "subako_nlp/structured_perceptron/feature_indexer.lite.fbs.h"
#include "subako_nlp/structured_perceptron/feature_indexer_build.h"
#include "subako_nlp/structured_perceptron/metric.h"
#include "subako_nlp/structured_perceptron/trainer/instance.h"
#include "subako_nlp/structured_perceptron/trainer/online_trainer.h"
#include "subako_nlp/structured_perceptron/trainer/optimizer_from_params.h"
#include "subako_nlp/textproto/textproto_print.h"

namespace mecari {
namespace {
PronType TrainerSpecProtoToPronType(JapaneseTrainerSpec::PronType pron_type) {
  switch (pron_type) {
    case JapaneseTrainerSpec::PRON_TYPE_PRONS:
      return PronType::kProns;
    case JapaneseTrainerSpec::PRON_TYPE_READINGS:
      return PronType::kReadings;
    case JapaneseTrainerSpec::PRON_TYPE_TENJI:
      return PronType::kTenji;
    default:
      return PronType::kProns;
  }
}

}  // namespace

namespace {

using ::subako_nlp::CreateVectorFromFlatBufferBuilder;
using ::subako_nlp::CreateVectorFromVector;

template <class It, class RandGen>
void Shuffle(const It begin, const It end, RandGen* rnd) {
  auto size = std::distance(begin, end);
  for (decltype(size) i = 1; i < size; ++i) {
    std::iter_swap(begin + i,
                   begin + absl::uniform_int_distribution<int>(0, i)(*rnd));
  }
}

constexpr char kTrainTimerName[] = "train";

absl::StatusOr<flatbuffers::Offset<flatbuffers::Vector<std::uint8_t>>>
BuildNestedJapaneseLatticePopulatorDataFromTrainerSpec(
    const flatbuffers::FlatBufferBuilder& dictionary_fbb,
    const JapaneseTrainerSpec& japanese_trainer_spec,
    flatbuffers::FlatBufferBuilder& fbb) {
  return BuildNestedJapaneseLatticePopulatorDataFromFiles(
      dictionary_fbb, japanese_trainer_spec.suffix_word_verbalizer_data_path(),
      japanese_trainer_spec.monetary_data_path(),
      japanese_trainer_spec.time_zone_data_path(),
      japanese_trainer_spec.foreign_to_kana_model_path(),
      PronTypeToJapaneseOutputType(
          TrainerSpecProtoToPronType(japanese_trainer_spec.pron_type())),
      &fbb);
}

// Compiles text dictionary into binary dictionary.
absl::StatusOr<flatbuffers::FlatBufferBuilder> CompileDictionary(
    const TextDictionary& text_dictionary) {
  flatbuffers::FlatBufferBuilder dictionary_fbb;
  CompileJapaneseLexiconStats dictionary_stats;
  ABSL_ASSIGN_OR_RETURN(
      const auto dict_data_offset,
      JapaneseDictionaryBuilder::Build(text_dictionary, &dictionary_fbb,
                                       /*populate_mecab_context_info=*/false,
                                       &dictionary_stats));
  LOG(INFO) << subako_nlp::Utf8TextProto(dictionary_stats);
  dictionary_fbb.Finish(dict_data_offset);
  return dictionary_fbb;
}

}  // namespace

Trainer::Trainer(
    const TrainerSpec* initial_trainer_spec,
    const JapaneseAnalyzerWithLinearNodeAndAccentScorerData* initial_model_data)
    : trainer_spec_(*initial_trainer_spec),
      initial_model_data_(initial_model_data),
      lattice_populator_resources_(gtl::ValueOrDie(
          OwnedJapaneseLatticePopulatorResources::Build(  // Crash OK:
                                                          // offline-batch
              initial_model_data_->lattice_populator_nested_root()))),
      online_trainer_(new subako_nlp::OnlineTrainer) {
  CHECK(
      initial_trainer_spec->language_spec().UnpackTo(&japanese_trainer_spec_));

  const auto* ja_fe_data = initial_model_data_->node_scorer_nested_root();
  concurrent_feature_collector_ =
      ja_fe_data->indexer() == nullptr
          ? std::make_unique<subako_nlp::ConcurrentFeatureCollector>(
                kTrainerHashFunction)
          : std::make_unique<subako_nlp::ConcurrentFeatureCollector>(
                ja_fe_data->indexer());
  feature_extractor_ = std::make_unique<JapaneseFeatureExtractor>(
      concurrent_feature_collector_.get(), ja_fe_data->config());
  feature_extractor_->set_collect_only(true);

  japanese_pitch_accent_trainer_ = std::make_unique<PitchAccentTrainer>(
      lattice_populator_resources_.AsResources(), japanese_trainer_spec_,
      initial_model_data_->accent_scorer_nested_root());

  auto analyzer = std::make_unique<AnalyzerT>(
      lattice_populator_resources_.AsResources(), feature_extractor_.get(),
      japanese_pitch_accent_trainer_->mutable_feature_extractor());
  japanese_pitch_accent_trainer_->set_analyzer(analyzer.get());
  analyzer_ = std::move(analyzer);
}

Trainer::~Trainer() = default;

absl::Status Trainer::status() const { return analyzer_->status(); }

absl::Status Trainer::Add(bool is_test, std::size_t index,
                          const AnnotatedSentence& oracle,
                          JapaneseLatticeMecari&& lattice, std::size_t shard_id,
                          StructuredLearningInstanceSharedData* shared_data) {
  auto instance = std::make_unique<StructuredLearningInstance<AnalyzerT>>(
      is_test, *analyzer_, oracle, std::move(lattice), shard_id, shared_data,
      index);
  if (is_test) {
    online_trainer_->SetTest(index, std::move(instance));
  } else {
    online_trainer_->Set(index, std::move(instance));
  }
  return absl::OkStatus();
}

void Trainer::RepopulateFeatureVectors() {
  const std::size_t num_shards = std::max<std::size_t>(
      1,
      lattice_builder_.has_value() ? lattice_builder_->builders().size() : 1);
  std::vector<std::vector<StructuredLearningInstance<AnalyzerT>*>> shards(
      num_shards);

  for (const auto& x : online_trainer_->x()) {
    auto* inst = static_cast<StructuredLearningInstance<AnalyzerT>*>(x.get());
    shards[inst->shard_id() % num_shards].push_back(inst);
  }
  for (const auto& x : online_trainer_->x_test()) {
    auto* inst = static_cast<StructuredLearningInstance<AnalyzerT>*>(x.get());
    shards[inst->shard_id() % num_shards].push_back(inst);
  }

  thread::BoundedBundle bundle(num_shards);
  for (std::size_t s = 0; s < num_shards; ++s) {
    if (shards[s].empty()) continue;
    bundle.Add([&instances = shards[s]]() {
      for (auto* inst : instances) {
        inst->PopulateFeatureVectors();
        inst->SortFeatureVectors();
      }
    });
  }
  bundle.JoinAll();
}

absl::StatusOr<Trainer::TrainResult> Trainer::Train(
    const TrainerSpec& trainer_spec, std::size_t num_lattice_builder_threads,
    const TextDictionary& dictionary_entries_to_add_after_path_training,
    TextDictionary& text_dictionary) {
  RET_CHECK_GT(online_trainer_->size(), 0);

  JapaneseTrainerSpec japanese_trainer_spec;
  RET_CHECK(trainer_spec.language_spec().UnpackTo(&japanese_trainer_spec));

  if (!japanese_trainer_spec.path_trainer_spec().skip_train()) {
    ABSL_RETURN_IF_ERROR(ValidateLookupCacheSize(
        japanese_trainer_spec.path_trainer_spec().lookup_cache_size(),
        "PathTrainerSpec.lookup_cache_size"));
  }
  if (!japanese_trainer_spec.pitch_accent_trainer_spec().skip_train()) {
    ABSL_RETURN_IF_ERROR(ValidateLookupCacheSize(
        japanese_trainer_spec.pitch_accent_trainer_spec().lookup_cache_size(),
        "PitchAccentTrainerSpec.lookup_cache_size"));
  }

  // Use a mutable non-concurrent feature indexer for training.
  // The concurrent feature indexer does not support weight updates.
  {
    LOG(INFO) << "Building MutableFeatureWeights...";
    ABSL_ASSIGN_OR_RETURN(
        mutable_feature_weights_,
        std::move(*concurrent_feature_collector_).ToMutableFeatureWeights());
    concurrent_feature_collector_ = nullptr;
    feature_extractor_->set_feature_indexer(mutable_feature_weights_.get());
    feature_extractor_->set_collect_only(false);
    LOG(INFO) << "Populating feature vectors with actual IDs...";
    RepopulateFeatureVectors();
  }

  MaybePopulateDefaultTrainerSpec(&japanese_trainer_spec);

  analyzer_->set_margin_bonus(
      japanese_trainer_spec.path_trainer_spec().margin_bonus());

  TrainResult result;
  auto& model_metadata = result.model_metadata;

  if (!japanese_trainer_spec.path_trainer_spec().skip_train()) {
    evaluation::Timer timer(
        model_metadata.mutable_metrics()->mutable_metrics());
    timer.Start(kTrainTimerName);

    float best_test_accuracy;
    {
      const auto& path_trainer_spec = japanese_trainer_spec.path_trainer_spec();
      ABSL_ASSIGN_OR_RETURN(
          auto optimizer,
          OptimizerFromParams(path_trainer_spec.optimizer_params()));
      subako_nlp::OnlineTrainer::TrainOptions train_options;
      if (path_trainer_spec.max_epochs() != 0) {
        train_options.max_epochs = path_trainer_spec.max_epochs();
      }
      if (path_trainer_spec.best_tolerant_epochs() != 0) {
        train_options.best_tolerant_epochs =
            path_trainer_spec.best_tolerant_epochs();
      }
      ABSL_RETURN_IF_ERROR(online_trainer_->Train(
          optimizer.get(), mutable_feature_weights_->mutable_weight_vector(),
          &best_test_accuracy, train_options));
    }
    subako_nlp::evaluation::AddMetric("test/trainer-best-accuracy",
                                      best_test_accuracy,
                                      model_metadata.mutable_metrics());

    // Serialize feature extractor data.
    std::size_t non_zero_weights;
    {
      result.node_scorer.emplace();
      auto& fbb = *result.node_scorer;
      const auto ja_fe_config_offset =
          Copy(&fbb, initial_model_data_->node_scorer_nested_root()->config());
      const int cache_size =
          japanese_trainer_spec.path_trainer_spec().lookup_cache_size();
      ABSL_ASSIGN_OR_RETURN(
          const auto fi_data_offset,
          mutable_feature_weights_->Save(
              &fbb, subako_nlp::FeatureLookupCacheOptions{
                        .max_entries = static_cast<std::size_t>(cache_size)}));

      fbb.Finish(CreateJapaneseFeatureExtractorData(fbb, ja_fe_config_offset,
                                                    fi_data_offset));

      // Use an immutable feature extractor from now on.
      final_feature_indexer_ = subako_nlp::FeatureIndexer::New(
          flatbuffers::GetRoot<JapaneseFeatureExtractorData>(
              fbb.GetBufferPointer())
              ->indexer());
      ABSL_RETURN_IF_ERROR(final_feature_indexer_->status());
      LOG(INFO) << final_feature_indexer_->SizeDebugString();
      non_zero_weights = final_feature_indexer_->size();
      feature_extractor_->set_feature_indexer(final_feature_indexer_.get());
      mutable_feature_weights_ = nullptr;
    }
    subako_nlp::evaluation::AddMetric("train/non-zero-weights-thousands",
                                      non_zero_weights / 1000,
                                      model_metadata.mutable_metrics());
  } else {
    LOG(INFO) << "Skipping best path prediction training because "
                 "PathTrainerSpec.skip_train is true";
  }

  if (!dictionary_entries_to_add_after_path_training.entries().empty()) {
    // Rebuild the dictionary after path training.
    // During path training some entries might have been excluded to improve
    // generalization but these entries need to be present from here onwards
    // for evaluation and pitch accent model training.
    text_dictionary.mutable_entries()->Add(
        dictionary_entries_to_add_after_path_training.entries().begin(),
        dictionary_entries_to_add_after_path_training.entries().end());
    ABSL_ASSIGN_OR_RETURN(flatbuffers::FlatBufferBuilder dictionary_fbb,
                          CompileDictionary(text_dictionary));
    ABSL_ASSIGN_OR_RETURN(
        auto lexicon, HamlexJapaneseLexicon::From(dictionary_fbb.Release()));
    lattice_populator_resources_.set_dictionary(
        std::make_unique<HamlexJapaneseLexicon>(std::move(lexicon)));

    auto analyzer = std::make_unique<AnalyzerT>(
        lattice_populator_resources_.AsResources(), feature_extractor_.get(),
        japanese_pitch_accent_trainer_->mutable_feature_extractor());
    analyzer->set_margin_bonus(
        japanese_trainer_spec.path_trainer_spec().margin_bonus());
    japanese_pitch_accent_trainer_->set_analyzer(analyzer.get());
    analyzer_ = std::move(analyzer);
  }

  if (!japanese_trainer_spec.path_trainer_spec().skip_train()) {
    ABSL_RETURN_IF_ERROR(
        PopulatePredictedAndOracleCorpora(&result, trainer_spec));
  }

  // We no longer need the node scorer training instances. Delete the trainer
  // to save RAM.
  online_trainer_ = nullptr;
  lattice_builder_ = std::nullopt;

  JapaneseModelMetadata ja_metadata_proto;
  if (japanese_trainer_spec.pitch_accent_trainer_spec().skip_train()) {
    LOG(INFO) << "Skipping Japanese pitch accent prediction training because "
                 "JapaneseTrainerSpec.skip_accent_train is true";
  } else {
    ABSL_RETURN_IF_ERROR(AddPitchAccentExamplesFromCommonCorpora(
        /*is_test=*/false, trainer_spec));
    ABSL_RETURN_IF_ERROR(AddPitchAccentExamplesFromCommonCorpora(
        /*is_test=*/true, trainer_spec));
    ABSL_RETURN_IF_ERROR(AddPitchAccentOnlyExamples(/*is_test=*/false));
    ABSL_RETURN_IF_ERROR(AddPitchAccentOnlyExamples(/*is_test=*/true));
    if (japanese_pitch_accent_trainer_->num_examples() == 0) {
      LOG(INFO) << "Skipping Japanese pitch accent prediction training because "
                   "there are no examples with pitch accents";
    } else {
      ABSL_ASSIGN_OR_RETURN(
          result.accent_scorer,
          japanese_pitch_accent_trainer_->Train(japanese_trainer_spec,
                                                num_lattice_builder_threads,
                                                &ja_metadata_proto));
    }
  }

  model_metadata.set_build_client_info(io::GetBuildInfo());
  auto copied_trainer_spec = trainer_spec;
  RET_CHECK(copied_trainer_spec.mutable_language_spec()->PackFrom(
      japanese_trainer_spec));
  *model_metadata.mutable_trainer_spec() = copied_trainer_spec;
  RET_CHECK(
      model_metadata.mutable_language_metadata()->PackFrom(ja_metadata_proto));

  LOG(INFO) << model_metadata.build_client_info();
  LOG(INFO) << MetricsToTSV(model_metadata.metrics());

  return result;
}

absl::StatusOr<flatbuffers::FlatBufferBuilder> Trainer::BuildModelData(
    const TrainResult& train_result, const TextDictionary& text_dictionary) {
  flatbuffers::FlatBufferBuilder fbb;
  ABSL_ASSIGN_OR_RETURN(flatbuffers::FlatBufferBuilder dictionary_fbb,
                        CompileDictionary(text_dictionary));
  ABSL_ASSIGN_OR_RETURN(const auto lattice_populator_offset,
                        BuildNestedJapaneseLatticePopulatorDataFromTrainerSpec(
                            dictionary_fbb, japanese_trainer_spec_, fbb));
  const auto copy_or_build_scorer =
      [&fbb](const std::optional<flatbuffers::FlatBufferBuilder>& trained,
             const flatbuffers::Vector<std::uint8_t>* initial,
             const auto* initial_root) {
        if (trained.has_value()) {
          return CreateVectorFromFlatBufferBuilder(*trained, &fbb);
        }
        const subako_nlp::FeatureIndexerData* initial_indexer =
            initial_root != nullptr ? initial_root->indexer() : nullptr;
        const std::size_t alignment =
            (initial_indexer != nullptr &&
             initial_indexer->lookup_cache() != nullptr)
                ? 16
                : 8;
        return CreateVectorFromVector(initial, &fbb, alignment);
      };
  const auto node_scorer_offset = copy_or_build_scorer(
      train_result.node_scorer, initial_model_data_->node_scorer(),
      initial_model_data_->node_scorer_nested_root());
  switch (japanese_trainer_spec_.output_model_type()) {
    case JapaneseTrainerSpec::OUTPUT_LINEAR: {
      const auto accent_scorer_offset = copy_or_build_scorer(
          train_result.accent_scorer, initial_model_data_->accent_scorer(),
          initial_model_data_->accent_scorer_nested_root());
      FinishJapaneseAnalyzerWithLinearNodeAndAccentScorerDataBuffer(
          fbb, CreateJapaneseAnalyzerWithLinearNodeAndAccentScorerData(
                   fbb, lattice_populator_offset, node_scorer_offset,
                   accent_scorer_offset));
      break;
    }
    case JapaneseTrainerSpec::OUTPUT_LINEAR_PRON_ONLY: {
      FinishJapaneseAnalyzerWithLinearNodeScorerDataBuffer(
          fbb, CreateJapaneseAnalyzerWithLinearNodeScorerData(
                   fbb, lattice_populator_offset, node_scorer_offset));
      break;
    }
    default:
      return absl::InvalidArgumentError("Invalid output model type");
  }
  return fbb;
}

void Trainer::ProcessInstanceForEvaluation(
    subako_nlp::InstanceInterface* instance, std::size_t sentence_index,
    const AnnotatedSentence& oracle_sentence,
    mecari::evaluation::AllMetricAggregator* metric_aggregator,
    std::string* out_diff_entry) {
  auto* inst = static_cast<StructuredLearningInstance<AnalyzerT>*>(instance);
  AnnotatedSentence predicted_sentence, oracle_constrained_sentence;

  // Update the analyzer because it may have been updated via
  // `dictionary_entries_to_add_after_path_training`.
  inst->set_analyzer(analyzer_.get());

  inst->PopulatePredictedAndOracle(&predicted_sentence,
                                   &oracle_constrained_sentence);
  if (inst->oracle_nodes()->empty()) return;

  CHECK_OK(metric_aggregator->Add(oracle_sentence, predicted_sentence));
  const bool ignore_sentence_accents = !SentenceHasAccents(oracle_sentence);
  auto diff_or = evaluation::Diff(oracle_constrained_sentence,
                                  predicted_sentence, ignore_sentence_accents);
  if (diff_or.ok() && !diff_or.value().empty()) {
    std::string diff_entry;
    absl::StrAppend(&diff_entry, "@ Sentence ", (sentence_index + 1), ":");
    absl::string_view summary = oracle_sentence.tokens(0).summary();
    if (!summary.empty()) absl::StrAppend(&diff_entry, " ", summary);
    absl::StrAppend(&diff_entry, "\n", diff_or.value(), "\n");
    *out_diff_entry = std::move(diff_entry);
  }
  inst->mutable_lattice()->Clear();
}

absl::Status Trainer::ProcessCorpusForEvaluation(
    absl::Span<const std::unique_ptr<subako_nlp::InstanceInterface>> instances,
    const TrainingCorpus& oracle_corpus, absl::string_view prefix,
    subako_nlp::evaluation::Metrics* out_metrics, std::string* out_diff) {
  const std::size_t num_sentences = instances.size();
  if (num_sentences == 0) return absl::OkStatus();
  RET_CHECK_EQ(oracle_corpus.sentences_size(), num_sentences);

  const std::size_t num_workers =
      std::min<std::size_t>(NumCPUs(), num_sentences);
  std::vector<evaluation::AllMetricAggregator> sentence_metrics(
      num_sentences, evaluation::AllMetricAggregator(/*ignore_accents=*/true));
  std::vector<std::string> corpus_diffs(num_sentences);

  thread::Channel<std::size_t> channel(num_sentences);
  for (std::size_t i = 0; i < num_sentences; ++i) channel.writer()->Write(i);
  channel.writer()->Close();

  {
    thread::Bundle bundle;
    for (std::size_t worker_i = 0; worker_i < num_workers; ++worker_i) {
      bundle.Add([&, instances]() {
        std::size_t i;
        while (channel.reader()->Read(&i)) {
          ProcessInstanceForEvaluation(instances[i].get(), i,
                                       oracle_corpus.sentences(i),
                                       &sentence_metrics[i], &corpus_diffs[i]);
        }
      });
    }
    bundle.JoinAll();
  }

  evaluation::AllMetricAggregator all_metrics(/*ignore_accents=*/true);
  for (const auto& sm : sentence_metrics) all_metrics.Merge(sm);
  ABSL_ASSIGN_OR_RETURN(*out_metrics, all_metrics.Save(prefix));

  std::vector<std::size_t> order;
  order.reserve(num_sentences);
  for (std::size_t i = 0; i < num_sentences; ++i) order.push_back(i);
  std::mt19937_64 rand_gen(std::mt19937_64::default_seed);
  Shuffle(order.begin(), order.end(), &rand_gen);

  for (std::size_t i = 0; i < num_sentences; ++i) {
    if (!corpus_diffs[order[i]].empty()) {
      absl::StrAppend(out_diff, corpus_diffs[order[i]]);
    }
  }
  if (!out_diff->empty()) out_diff->pop_back();
  return absl::OkStatus();
}

absl::Status Trainer::PopulatePredictedAndOracleCorpora(
    TrainResult* result, const TrainerSpec& trainer_spec) {
  if (japanese_trainer_spec_.path_trainer_spec().skip_train() ||
      japanese_trainer_spec_.pitch_accent_trainer_spec().skip_train())
    return absl::OkStatus();
  LOG(INFO) << "Generating predicted train and test corpora for the path model";

  google::protobuf::Arena eval_arena;
  auto* training_corpus =
      google::protobuf::Arena::Create<TrainingCorpus>(&eval_arena);
  ABSL_RETURN_IF_ERROR(io::LoadTrainingCorpusFromFile(
      absl::StrJoin(trainer_spec.training_data(), ","), training_corpus));
  for (const auto& sentence : pruned_sentences_) {
    *training_corpus->add_sentences() = sentence;
  }

  auto* test_corpus =
      google::protobuf::Arena::Create<TrainingCorpus>(&eval_arena);
  ABSL_RETURN_IF_ERROR(io::LoadTrainingCorpusFromFile(
      absl::StrJoin(trainer_spec.test_data(), ","), test_corpus));

  ABSL_RETURN_IF_ERROR(ProcessCorpusForEvaluation(
      online_trainer_->x(), *training_corpus, "train", &result->eval_metrics,
      &result->eval_diff));
  ABSL_RETURN_IF_ERROR(ProcessCorpusForEvaluation(
      online_trainer_->x_test(), *test_corpus, "test",
      &result->test_eval_metrics, &result->test_eval_diff));

  return absl::OkStatus();
}

void Trainer::Resize(std::size_t num_sentences) {
  online_trainer_->Resize(num_sentences);
}

void Trainer::ResizeTest(std::size_t num_sentences) {
  online_trainer_->ResizeTest(num_sentences);
}

int Trainer::size() const { return online_trainer_->size(); }

int Trainer::test_size() const { return online_trainer_->test_size(); }

StructuredLearningInstanceSharedData Trainer::MakeSharedData() {
  return StructuredLearningInstanceSharedData{
      populate_best_path_features(),
      &transient_buffer_,
  };
}

StructuredLearningInstanceSharedData Trainer::MakeSharedTestData() {
  return StructuredLearningInstanceSharedData{populate_best_path_features(),
                                              &transient_buffer_};
}

// static
void Trainer::MaybePopulateDefaultTrainerSpec(
    JapaneseTrainerSpec* japanese_trainer_spec) {
  // Default values.
  constexpr float kDefaultMarginBonus = 0.25;

  if (japanese_trainer_spec->path_trainer_spec().margin_bonus() == 0.0) {
    japanese_trainer_spec->mutable_path_trainer_spec()->set_margin_bonus(
        kDefaultMarginBonus);
  }

  if (japanese_trainer_spec->pitch_accent_trainer_spec().margin_bonus() ==
      0.0) {
    japanese_trainer_spec->mutable_pitch_accent_trainer_spec()
        ->set_margin_bonus(kDefaultMarginBonus);
  }
}

namespace {

absl::Status PrintMostFrequentUnknownTokens(
    const TextDictionary& unknown_tokens, const std::size_t num_to_print) {
  if (unknown_tokens.entries().empty()) return absl::OkStatus();
  absl::flat_hash_map<std::string, std::size_t> unknown_token_counts_map;
  for (const auto& entry : unknown_tokens.entries())
    ++unknown_token_counts_map[entry.SerializeAsString()];

  std::vector<std::pair<std::string, std::size_t>> unknown_tokens_counts;
  unknown_tokens_counts.reserve(unknown_token_counts_map.size());
  for (auto& it : unknown_token_counts_map)
    unknown_tokens_counts.push_back(std::move(it));
  absl::c_sort(unknown_tokens_counts, gtl::OrderBySecondGreater());

  const auto top =
      absl::MakeConstSpan(unknown_tokens_counts).subspan(0, num_to_print);
  LOG(INFO) << "Top " << top.size() << " of " << unknown_tokens.entries_size()
            << " unknown tokens with counts from " << top.front().second
            << " to " << top.back().second;
  Token token;
  for (const auto& [serialized, count] : top) {
    RET_CHECK(token.ParseFromString(serialized));
    ABSL_ASSIGN_OR_RETURN(std::string ltsv,
                          ToLTSV(token, kLTSVCorpusSentenceFlags));
    LOG(INFO) << ltsv << "\tcount:" << count;
  }
  return absl::OkStatus();
}

}  // namespace

void Trainer::InitLatticeBuilder(std::size_t num_lattice_builder_threads) {
  lattice_builder_.emplace(num_lattice_builder_threads, analyzer_.get(),
                           populate_best_path_features());
}

absl::Status Trainer::PrepareDataset(
    TrainingCorpus& corpus, bool is_test, TextDictionary& unknown_tokens,
    StructuredLearningInstanceSharedData& shared_data,
    std::size_t warmup_size) {
  LOG(INFO) << "Populating "
            << strings::SimpleItoaWithCommas(corpus.sentences_size())
            << " lattices";
  const std::size_t num_sentences = corpus.sentences_size();
  if (is_test) {
    ResizeTest(num_sentences);
  } else {
    Resize(num_sentences);
  }
  ABSL_RETURN_IF_ERROR(lattice_builder_->Build(
      corpus, &unknown_tokens,
      [&](std::size_t i, typename AnalyzerT::lattice_type&& lattice,
          std::size_t shard_id) -> absl::Status {
        const auto& oracle = corpus.sentences(i);
        ABSL_ASSIGN_OR_RETURN(std::string ltsv, ToLTSV(oracle));
        ABSL_RETURN_IF_ERROR(
            Add(is_test, i, oracle, std::move(lattice), shard_id, &shared_data))
            << "\n"
            << ltsv;
        return absl::OkStatus();
      }));
  LOG(INFO) << strings::SimpleItoaWithCommas(unknown_tokens.entries_size())
            << " virtual tokens added.";

  auto& instances = is_test ? online_trainer_->x_test() : online_trainer_->x();

  LOG(INFO) << "Initializing learning instances...";
  if (is_test) {
    // Do not count test-set lookups into the static lookup cache frequencies.
    concurrent_feature_collector_->set_count_frequencies(false);
  }
  absl::Cleanup restore_count_frequencies = [this, is_test]() {
    if (is_test) {
      concurrent_feature_collector_->set_count_frequencies(true);
    }
  };
  {
    // Warm-up the feature IDs.
    // This improves cache locality of the resulting `MutableFeatureWeights`.
    warmup_size = std::min(num_sentences, warmup_size);
    std::size_t step_size = 0;
    if (warmup_size > 0) {
      step_size = num_sentences / warmup_size;
      warmup_size = num_sentences / step_size;
    }
    if (warmup_size > 0) {
      LOG(INFO) << "Single-threaded warm-up with "
                << strings::SimpleItoaWithCommas(warmup_size)
                << " sentences...";
      for (std::size_t i = 0; i < num_sentences; i += step_size) {
        static_cast<StructuredLearningInstance<AnalyzerT>*>(instances[i].get())
            ->ThreadSafeInit();
      }
      concurrent_feature_collector_->Flush();
    }

    std::atomic<std::size_t> num_done_atomic(warmup_size);
    thread::BoundedBundle bundle(NumCPUs());
    if (step_size > 0) {
      for (std::size_t i = 0; i < num_sentences; ++i) {
        if ((i % step_size) == 0) continue;
        bundle.Add([inst = static_cast<StructuredLearningInstance<AnalyzerT>*>(
                        instances[i].get()),
                    &num_done_atomic, num_sentences]() {
          const auto num_done =
              num_done_atomic.fetch_add(1, std::memory_order_relaxed);
          inst->ThreadSafeInit();
          LOG_EVERY_N_SEC(INFO, 5)
              << "Initializing... " << 100.0 * (num_done + 1) / num_sentences
              << "% (" << strings::SimpleItoaWithCommas((num_done + 1)) << "/"
              << strings::SimpleItoaWithCommas(num_sentences) << ")";
        });
      }
    } else {
      for (auto& x : instances) {
        bundle.Add([inst = static_cast<StructuredLearningInstance<AnalyzerT>*>(
                        x.get()),
                    &num_done_atomic, num_sentences]() {
          const auto num_done =
              num_done_atomic.fetch_add(1, std::memory_order_relaxed);
          inst->ThreadSafeInit();
          LOG_EVERY_N_SEC(INFO, 5)
              << "Initializing... " << 100.0 * (num_done + 1) / num_sentences
              << "% (" << strings::SimpleItoaWithCommas((num_done + 1)) << "/"
              << strings::SimpleItoaWithCommas(num_sentences) << ")";
        });
      }
    }
    bundle.JoinAll();
  }

  return absl::OkStatus();
}

absl::Status Trainer::AddPitchAccentExamplesFromCommonCorpora(
    bool is_test, const TrainerSpec& trainer_spec) {
  LOG(INFO) << "Re-segmenting pitch accent " << (is_test ? "test" : "training")
            << " examples from common corpora...";
  google::protobuf::Arena local_arena;
  auto* corpus = google::protobuf::Arena::Create<TrainingCorpus>(&local_arena);
  const auto& data_paths =
      is_test ? trainer_spec.test_data() : trainer_spec.training_data();
  ABSL_RETURN_IF_ERROR(
      io::LoadTrainingCorpusFromFile(absl::StrJoin(data_paths, ","), corpus));
  if (!is_test) {
    for (const auto& sentence : pruned_sentences_) {
      *corpus->add_sentences() = sentence;
    }
  }

  TrainingCorpus examples, failed_examples;
  ABSL_RETURN_IF_ERROR(GetAndResegmentPitchAccentExamples(
      *analyzer_, *corpus, examples, failed_examples));
  LOG(INFO) << "Re-segmented "
            << strings::SimpleItoaWithCommas(examples.sentences_size())
            << " pitch accent " << (is_test ? "test" : "training")
            << " examples from common corpora";
  if (!failed_examples.sentences().empty()) {
    ABSL_ASSIGN_OR_RETURN(
        std::string ltsv,
        mecari::ToLTSV(failed_examples, kLTSVCorpusSentenceFlags));
    LOG(WARNING) << ltsv;
  }
  return japanese_pitch_accent_trainer_->AddCorpus(is_test,
                                                   std::move(examples));
}

absl::Status Trainer::AddPitchAccentOnlyExamples(bool is_test) {
  LOG(INFO) << "Re-segmenting pitch accent " << (is_test ? "test" : "training")
            << " examples from pitch-accent only corpora...";
  const TrainingCorpus* corpus =
      is_test ? accent_only_test_data_ : accent_only_training_data_;
  google::protobuf::Arena local_arena;
  TrainingCorpus* loaded_corpus = nullptr;
  if (corpus == nullptr) {
    const auto& pitch_accent_trainer_spec =
        japanese_trainer_spec_.pitch_accent_trainer_spec();
    const auto& paths =
        is_test ? pitch_accent_trainer_spec.accent_only_test_data()
                : pitch_accent_trainer_spec.accent_only_training_data();
    if (paths.empty()) {
      return absl::OkStatus();
    }
    loaded_corpus =
        google::protobuf::Arena::Create<TrainingCorpus>(&local_arena);
    ABSL_RETURN_IF_ERROR(io::LoadTrainingCorpusFromFile(
        absl::StrJoin(paths, ","), loaded_corpus));
    corpus = loaded_corpus;
  }

  TrainingCorpus examples, failed_examples;
  ABSL_RETURN_IF_ERROR(GetAndResegmentPitchAccentExamples(
      *analyzer_, *corpus, examples, failed_examples));
  LOG(INFO) << "Re-segmented "
            << strings::SimpleItoaWithCommas(examples.sentences_size())
            << " pitch accent " << (is_test ? "test" : "training")
            << " examples from pitch-accent only corpora";
  if (!failed_examples.sentences().empty()) {
    ABSL_ASSIGN_OR_RETURN(
        std::string ltsv,
        mecari::ToLTSV(failed_examples, kLTSVCorpusSentenceFlags));
    LOG(WARNING) << ltsv;
  }
  return japanese_pitch_accent_trainer_->AddCorpus(is_test,
                                                   std::move(examples));
}

// static
absl::Status Trainer::RunTrainPipeline(
    const TrainerSpec& trainer_spec, std::size_t num_lattice_builder_threads) {
  RET_CHECK_GT(trainer_spec.training_data_size(), 0);
  RET_CHECK_GT(trainer_spec.test_data_size(), 0);
  RET_CHECK_GT(trainer_spec.dictionary_data_size(), 0);
  RET_CHECK(!trainer_spec.model_prefix().empty());
  ABSL_ASSIGN_OR_RETURN(
      const std::string model_prefix,
      filesystem::ExpandUserHome(trainer_spec.model_prefix()));

  JapaneseTrainerSpec japanese_trainer_spec;
  if (!trainer_spec.language_spec().UnpackTo(&japanese_trainer_spec))
    return absl::InvalidArgumentError(
        "Failed to parse language_spec as JapaneseTrainerSpec");

  if (!japanese_trainer_spec.path_trainer_spec().skip_train()) {
    ABSL_RETURN_IF_ERROR(ValidateLookupCacheSize(
        japanese_trainer_spec.path_trainer_spec().lookup_cache_size(),
        "PathTrainerSpec.lookup_cache_size"));
  }
  if (!japanese_trainer_spec.pitch_accent_trainer_spec().skip_train()) {
    ABSL_RETURN_IF_ERROR(ValidateLookupCacheSize(
        japanese_trainer_spec.pitch_accent_trainer_spec().lookup_cache_size(),
        "PitchAccentTrainerSpec.lookup_cache_size"));
  }

  const PronType pron_type =
      TrainerSpecProtoToPronType(japanese_trainer_spec.pron_type());
  std::optional<japanese_pron_aligner::OwnedPronAlignerData> pron_aligner_data;
  if (pron_type == PronType::kTenji &&
      !japanese_trainer_spec.pron_aligner_data_path().empty()) {
    ABSL_ASSIGN_OR_RETURN(pron_aligner_data,
                          japanese_pron_aligner::LoadPronAlignerDataFromFile(
                              japanese_trainer_spec.pron_aligner_data_path()));
  }

  // Loads text dictionary.
  ABSL_ASSIGN_OR_RETURN(
      auto text_dictionary,
      io::LoadTextDictionaryFromFile(
          absl::StrJoin(trainer_spec.dictionary_data(), ","), pron_type,
          pron_aligner_data.has_value() ? &pron_aligner_data->data()
                                        : nullptr));

  // Loads training corpus.
  auto proto_arena = std::make_unique<google::protobuf::Arena>();
  auto& training_corpus =
      *google::protobuf::Arena::Create<TrainingCorpus>(proto_arena.get());
  ABSL_RETURN_IF_ERROR(io::LoadTrainingCorpusFromFile(
      absl::StrJoin(trainer_spec.training_data(), ","), &training_corpus));

  // Loads test corpus (held-out set used for selecting the best checkpoint).
  auto& test_corpus =
      *google::protobuf::Arena::Create<TrainingCorpus>(proto_arena.get());
  ABSL_RETURN_IF_ERROR(io::LoadTrainingCorpusFromFile(
      absl::StrJoin(trainer_spec.test_data(), ","), &test_corpus));

  // Registers all OOVs to the current dictionary just in case.
  // TODO: Temporarily disabled as they add many noises.
  //  ABSL_RETURN_IF_ERROR(
  //      io::PopulateTokenFromCorpus(training_corpus, &text_dictionary));

  if (!trainer_spec.language_spec().Is<JapaneseTrainerSpec>()) {
    return absl::InvalidArgumentError(
        "Invalid language_spec: expected JapaneseTrainerSpec");
  }
  if (japanese_trainer_spec.suffix_word_verbalizer_data_path().empty())
    return absl::InvalidArgumentError(
        "Missing JapaneseTrainerSpec.suffix_word_verbalizer_data_path");
  if (japanese_trainer_spec.monetary_data_path().empty())
    return absl::InvalidArgumentError(
        "Missing JapaneseTrainerSpec.monetary_data_path");
  if (japanese_trainer_spec.time_zone_data_path().empty())
    return absl::InvalidArgumentError(
        "Missing JapaneseTrainerSpec.time_zone_data_path");

  // Parse and copy the path feature extractor config.
  flatbuffers::FlatBufferBuilder ja_feature_extractor_fbb;
  const auto ja_fe_config = FromProto(&ja_feature_extractor_fbb,
                                      japanese_trainer_spec.path_trainer_spec()
                                          .japanese_feature_extractor_config());
  {
    JapaneseFeatureExtractorDataBuilder ja_fe_builder(ja_feature_extractor_fbb);
    ja_fe_builder.add_config(ja_fe_config);
    ja_feature_extractor_fbb.Finish(ja_fe_builder.Finish());
  }

  // Parse and copy the accent feature extractor config.
  flatbuffers::FlatBufferBuilder ja_accent_feature_extractor_fbb;
  const auto ja_accent_fe_config =
      FromProto(&ja_accent_feature_extractor_fbb,
                japanese_trainer_spec.pitch_accent_trainer_spec()
                    .japanese_accent_feature_extractor_config());
  {
    JapaneseAccentFeatureExtractorDataBuilder ja_fe_builder(
        ja_accent_feature_extractor_fbb);
    ja_fe_builder.add_config(ja_accent_fe_config);
    ja_accent_feature_extractor_fbb.Finish(ja_fe_builder.Finish());
  }

  // Japanese-specific dictionary pruning pipeline
  if (!japanese_trainer_spec.populate_lexical_accents()) {
    // Clear all lexical accents.
    for (auto& entry : *text_dictionary.mutable_entries()) {
      for (auto& pron_part : *entry.mutable_pron_parts()) {
        pron_part.clear_lex_accent_type();
      }
    }
  }

  const std::size_t num_sentences_before_prune =
      training_corpus.sentences_size();
  TextDictionary lseq_dictionary;
  if (TrainerSpecProtoToPronType(japanese_trainer_spec.pron_type()) ==
      PronType::kTenji) {
    // For Tenji, all entries that contain letters that are not Kanji or
    // Kana are removed from the dictionary.
    ABSL_RETURN_IF_ERROR(
        DictionaryPruneForTenji(text_dictionary, training_corpus, test_corpus));
  } else {
    // Unambiguous LSEQ entries are removed from the dictionary and added as
    // training examples to improve transliteration disambiguation quality.
    //
    // They're then readded to the dictionary after training to reduce latency.
    ABSL_RETURN_IF_ERROR(
        DictionaryPrune(text_dictionary, training_corpus, lseq_dictionary));
  }

  ABSL_ASSIGN_OR_RETURN(flatbuffers::FlatBufferBuilder dictionary_fbb,
                        CompileDictionary(text_dictionary));

  flatbuffers::FlatBufferBuilder initial_fbb;
  ABSL_ASSIGN_OR_RETURN(
      const auto ja_lattice_populator_offset,
      BuildNestedJapaneseLatticePopulatorDataFromTrainerSpec(
          dictionary_fbb, japanese_trainer_spec, initial_fbb));

  const auto node_scorer_offset =
      CreateVectorFromFlatBufferBuilder(ja_feature_extractor_fbb, &initial_fbb);
  const auto accent_scorer_offset = CreateVectorFromFlatBufferBuilder(
      ja_accent_feature_extractor_fbb, &initial_fbb);
  const auto initial_model_offset =
      CreateJapaneseAnalyzerWithLinearNodeAndAccentScorerData(
          initial_fbb, ja_lattice_populator_offset, node_scorer_offset,
          accent_scorer_offset);
  FinishJapaneseAnalyzerWithLinearNodeAndAccentScorerDataBuffer(
      initial_fbb, initial_model_offset);
  const auto* initial_model_data =
      GetJapaneseAnalyzerWithLinearNodeAndAccentScorerData(
          initial_fbb.GetBufferPointer());

  Trainer trainer(&trainer_spec, initial_model_data);
  ABSL_RETURN_IF_ERROR(trainer.status());
  if (training_corpus.sentences_size() > num_sentences_before_prune) {
    trainer.SetPrunedSentences(
        training_corpus.sentences().begin() + num_sentences_before_prune,
        training_corpus.sentences().end());
  }

  // Adds training data to the trainer class.
  auto shared_data_train = trainer.MakeSharedData();

  trainer.InitLatticeBuilder(num_lattice_builder_threads);

  TextDictionary unknown_tokens_train;
  ABSL_RETURN_IF_ERROR(
      trainer.PrepareDataset(training_corpus, /*is_test=*/false,
                             unknown_tokens_train, shared_data_train,
                             /*warmup_size=*/100000));
  ABSL_RETURN_IF_ERROR(
      PrintMostFrequentUnknownTokens(unknown_tokens_train, 50));

  LOG(INFO) << "Loading test corpus";
  auto shared_data_test = trainer.MakeSharedTestData();
  TextDictionary unknown_tokens_test;
  ABSL_RETURN_IF_ERROR(trainer.PrepareDataset(
      test_corpus, /*is_test=*/true, unknown_tokens_test, shared_data_test));
  ABSL_RETURN_IF_ERROR(PrintMostFrequentUnknownTokens(unknown_tokens_test, 20));

  LOG(INFO) << "Freeing input corpora arena to release memory before path "
               "training...";
  proto_arena.reset();

  ABSL_ASSIGN_OR_RETURN(auto train_result,
                        trainer.Train(trainer_spec, num_lattice_builder_threads,
                                      lseq_dictionary, text_dictionary));
  auto& model_metadata = train_result.model_metadata;
  JapaneseModelMetadata ja_model_metadata;
  CHECK(model_metadata.language_metadata().UnpackTo(&ja_model_metadata));

  // Clear CPU and wall time metrics before saving.
  subako_nlp::evaluation::RemoveMetrics(
      evaluation::Timer::MetricsNames(kTrainTimerName),
      model_metadata.mutable_metrics());
  subako_nlp::evaluation::RemoveMetrics(
      evaluation::Timer::MetricsNames(PitchAccentTrainer::kTrainTimerName),
      ja_model_metadata.mutable_accent_metrics());

  ABSL_RETURN_IF_ERROR(filesystem::SetContents(
      absl::StrCat(model_prefix, ".diff"), train_result.eval_diff));
  ABSL_RETURN_IF_ERROR(filesystem::SetContents(
      absl::StrCat(model_prefix, "_test.diff"), train_result.test_eval_diff));

  LOG(INFO) << "Saving model files...";

  ABSL_ASSIGN_OR_RETURN(const auto model_fbb,
                        trainer.BuildModelData(train_result, text_dictionary));
  ABSL_RETURN_IF_ERROR(filesystem::SetContents(
      absl::StrCat(model_prefix, ".model"), model_fbb.GetBufferPointer(),
      model_fbb.GetSize()));
  ABSL_RETURN_IF_ERROR(io::SaveTextDictionaryAsLTSV(
      absl::StrCat(model_prefix, "_train.unknown_tokens"),
      unknown_tokens_train));
  ABSL_RETURN_IF_ERROR(io::SaveTextDictionaryAsLTSV(
      absl::StrCat(model_prefix, "_test.unknown_tokens"), unknown_tokens_test));

  ABSL_RETURN_IF_ERROR(filesystem::SetContents(
      absl::StrCat(model_prefix, ".metrics"),
      subako_nlp::evaluation::MetricsToTSV(subako_nlp::evaluation::MetricsCat(
          {model_metadata.metrics(), ja_model_metadata.accent_metrics(),
           train_result.eval_metrics, train_result.test_eval_metrics}))));
  model_metadata.clear_metrics();
  ja_model_metadata.clear_accent_metrics();
  RET_CHECK(
      model_metadata.mutable_language_metadata()->PackFrom(ja_model_metadata));
  ABSL_RETURN_IF_ERROR(filesystem::SetContents(
      absl::StrCat(model_prefix, "_metadata.textproto"),
      google::protobuf::Utf8Format(model_metadata), /*is_binary=*/true));

  LOG(INFO) << "Done!";

  return absl::OkStatus();
}

}  // namespace mecari
