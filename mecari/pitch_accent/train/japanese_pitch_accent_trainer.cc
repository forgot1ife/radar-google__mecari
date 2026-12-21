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

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/cleanup/cleanup.h"
#include "absl/container/inlined_vector.h"
#include "absl/log/check.h"
#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/types/span.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "gloop/strings/numbers.h"
#include "gloop/thread/fiber/contrib/bounded_bundle/bounded_bundle.h"
#include "mecari/corpus.pb.h"
#include "mecari/corpus/sentence_has_accents.h"
#include "mecari/japanese_lattice_mecari.h"
#include "mecari/japanese_lattice_populator_resources.h"
#include "mecari/japanese_model.pb.h"
#include "mecari/japanese_node_mecari.h"
#include "mecari/pitch_accent/accent_label.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor.lite.fbs.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor_data_manip.h"
#include "mecari/pitch_accent/japanese_accent_label.h"
#include "mecari/pitch_accent/japanese_accent_state.h"
#include "mecari/pitch_accent/japanese_analyzer_with_linear_accent_scorer.h"
#include "mecari/pitch_accent/train/japanese_analyzer_with_linear_accent_scorer_for_train.h"
#include "mecari/proto_util.h"
#include "mecari/subnodes_iterator.h"
#include "mecari/timer.h"
#include "mecari/trainer_common.h"
#include "subako_nlp/structured_perceptron/concurrent_feature_collector.h"
#include "subako_nlp/structured_perceptron/evaluation.pb.h"
#include "subako_nlp/structured_perceptron/feature.h"
#include "subako_nlp/structured_perceptron/feature_indexer.h"
#include "subako_nlp/structured_perceptron/feature_indexer_build.h"
#include "subako_nlp/structured_perceptron/metric.h"
#include "subako_nlp/structured_perceptron/trainer/instance.h"
#include "subako_nlp/structured_perceptron/trainer/online_trainer.h"
#include "subako_nlp/structured_perceptron/trainer/optimizer_from_params.h"

namespace mecari {
namespace {

using ::subako_nlp::IndexedFloatFeature;

using AnalyzerT =
    JapaneseAnalyzerWithLinearAccentScorerForTrain<JapaneseLatticeMecari>;
using LatticeT = AnalyzerT::lattice_type;
using AllocatorT = LatticeT::allocator_type;
using NodeT = LatticeT::value_type;
using SubNodeT = NodeT::value_type;

std::optional<JapaneseAccentState> GetAccentStateFromLabel(
    const AccentLabel& accent_label, std::optional<bool> was_after_down_pitch,
    bool consider_oracle) {
  const std::optional<JapaneseAccentLabel> accent =
      consider_oracle ? accent_label.GetOracleAccent()
                      : accent_label.GetPredictedAccent();
  if (!accent.has_value()) {
    return std::nullopt;
  }
  if (!accent->phrase_start && accent->type == 0 &&
      !was_after_down_pitch.has_value()) {
    return std::nullopt;
  }
  return JapaneseAccentState(*accent, was_after_down_pitch.value_or(false));
}

}  // namespace

AccentStructuredLearningInstance::AccentStructuredLearningInstance(
    bool is_test,
    JapaneseAnalyzerWithLinearAccentScorerForTrain<JapaneseLatticeMecari>*
        analyzer,
    JapaneseLatticeMecari lattice, std::size_t shard_id)
    : is_test_(is_test),
      analyzer_(analyzer),
      lattice_(std::move(lattice)),
      shard_id_(shard_id) {}

void AccentStructuredLearningInstance::ThreadSafeInit() {
  oracle_nodes_ = analyzer_->FindBestPath(lattice_);
  AllocateOracleAccentLabelFeatureVectors();
  PopulateFeatureVectors();

  if (analyzer_->config() == nullptr || analyzer_->config()->version() < 2) {
    return;
  }

  const auto subnodes = MakeSubNodesRange(absl::MakeConstSpan(oracle_nodes_));
  auto it = subnodes.begin();
  const auto end = subnodes.end();

  SubNodesIterator<JapaneseNodeMecari* const> first_null = end;
  SubNodesIterator<JapaneseNodeMecari* const> last_null = end;
  AdvanceToNextLabeledSubnode(it, end, &first_null, &last_null);
  if (it == end) return;
  SubNodesIterator<JapaneseNodeMecari* const> prev_it = it;
  first_null = last_null = end;
  ++it;
  bool prev_had_nulls =
      AdvanceToNextLabeledSubnode(it, end, &first_null, &last_null);

  using FE = JapaneseAccentFeatureExtractor;
  FE::EdgeFeatures edge_features;
  auto index_features = [&]() {
    for (const std::string& feature : edge_features) {
      analyzer_->indexer()->id(feature);
    }
  };
  auto get_candidate_states =
      [](const SubNodeT& subnode,
         absl::InlinedVector<JapaneseAccentState, 8>& states) {
        states.clear();
        if (subnode.accent_label == nullptr) return;
        const AccentLabel& label = *subnode.accent_label;
        const size_t num_fvs = label.feature_vectors_size();
        for (size_t i = 0; i < num_fvs; ++i) {
          if (!label.is_allowed(i)) continue;
          bool phrase_start = DecodeAccentPhraseStart(i);
          uint8_t type = DecodeAccentDownPitch(i);
          if (phrase_start || type > 0) {
            states.push_back(JapaneseAccentState(phrase_start, type, false));
          } else {
            states.push_back(JapaneseAccentState(false, 0, false));
            states.push_back(JapaneseAccentState(false, 0, true));
          }
        }
        std::sort(states.begin(), states.end());
        states.erase(std::unique(states.begin(), states.end()), states.end());
      };

  absl::InlinedVector<JapaneseAccentState, 8> prev_states;
  absl::InlinedVector<JapaneseAccentState, 8> curr_states;
  get_candidate_states(*prev_it, prev_states);

  while (it != end) {
    get_candidate_states(*it, curr_states);
    if (!prev_had_nulls) {
      // Adjacent labeled subnodes: index all valid candidate transitions.
      for (JapaneseAccentState pstate : prev_states) {
        for (JapaneseAccentState cstate : curr_states) {
          if (pstate.CanTransitionTo(cstate)) {
            analyzer_->accent_feature_extractor()->ExtractEdgeFeatures(
                prev_it, pstate, it, cstate, edge_features);
            index_features();
          }
        }
      }
    } else {
      // Null subnodes intervene: index transitions to/from null subnodes for
      // candidate states that have at least one valid transition.
      for (JapaneseAccentState pstate : prev_states) {
        bool can_transition = false;
        for (JapaneseAccentState cstate : curr_states) {
          if (pstate.CanTransitionTo(cstate)) {
            can_transition = true;
            break;
          }
        }
        if (can_transition) {
          analyzer_->accent_feature_extractor()->ExtractEdgeFeatures(
              prev_it, pstate, first_null, JapaneseAccentState::Null(),
              edge_features);
          index_features();
        }
      }
      for (JapaneseAccentState cstate : curr_states) {
        bool can_transition = false;
        for (JapaneseAccentState pstate : prev_states) {
          if (pstate.CanTransitionTo(cstate)) {
            can_transition = true;
            break;
          }
        }
        if (can_transition) {
          analyzer_->accent_feature_extractor()->ExtractEdgeFeatures(
              last_null, JapaneseAccentState::Null(), it, cstate,
              edge_features);
          index_features();
        }
      }
    }
    prev_it = it;
    prev_states = curr_states;
    first_null = last_null = end;
    ++it;
    prev_had_nulls =
        AdvanceToNextLabeledSubnode(it, end, &first_null, &last_null);
  }
}

void AccentStructuredLearningInstance::
    AllocateOracleAccentLabelFeatureVectors() {
  CHECK_OK(analyzer_->AllocateAll(&lattice_, oracle_nodes_));
}

void AccentStructuredLearningInstance::PopulateFeatureVectors() {
  CHECK_OK(analyzer_->PopulateAccentLabelFeatures(&lattice_, oracle_nodes_));
}

void AccentStructuredLearningInstance::SortFeatureVectors() {
  analyzer_->SortAccentFeatureVectorsForTrain(oracle_nodes_);
}

subako_nlp::InstanceInterface::Result AccentStructuredLearningInstance::Decode(
    const subako_nlp::FloatFeatureWeightVector& weight_vector) {
  if (oracle_nodes_.empty()) return result_;

  // Populate loss and gradient with margin bonus.
  if (!is_test_) {
    analyzer_->ConfigureForTrain();
    CHECK_OK(analyzer_->PredictEachAccent(&lattice_, oracle_nodes_, nullptr));
    Evaluate(oracle_nodes_, &result_.cmatrix);
    result_.loss = result_.cmatrix.false_negative();
    if (result_.loss > 0) {  // compute gradients
      result_.gradient.clear();
      for (const JapaneseNodeMecari* node : oracle_nodes_) {
        for (const auto& subnode : node->subnodes) {
          if (subnode.accent_label != nullptr &&
              subnode.accent_label->has_oracle_accent() &&
              subnode.accent_label->has_predicted_accent() &&
              subnode.accent_label->oracle_index() !=
                  subnode.accent_label->predicted_index()) {
            for (const auto [index, value] :
                 subnode.accent_label->oracle_feature_vector()) {
              result_.gradient.push_back({index, value});
            }
            for (const auto [index, value] :
                 subnode.accent_label->predicted_feature_vector()) {
              result_.gradient.push_back({index, -value});
            }
          }
        }
      }

      if (analyzer_->config() != nullptr &&
          analyzer_->config()->version() >= 2) {
        DecodeEdges();
      }
      result_.gradient.Compress();
    } else {
      result_.gradient.clear();
    }
  }

  // Populate accuracy without margin bonus.
  analyzer_->ConfigureForTest();
  CHECK_OK(analyzer_->PredictEachAccent(&lattice_, oracle_nodes_, nullptr));
  Evaluate(oracle_nodes_, &result_.cmatrix);

  return result_;
}

void AccentStructuredLearningInstance::DecodeEdges() {
  const auto subnodes = MakeSubNodesRange(absl::MakeConstSpan(oracle_nodes_));
  auto it = subnodes.begin();
  auto end = subnodes.end();

  SubNodesIterator<JapaneseNodeMecari* const> first_null = end;
  SubNodesIterator<JapaneseNodeMecari* const> last_null = end;
  AdvanceToNextLabeledSubnode(it, end, &first_null, &last_null);
  if (it == end) return;
  SubNodesIterator<JapaneseNodeMecari* const> prev_it = it;
  std::optional<JapaneseAccentState> oracle_prev =
      GetAccentStateFromLabel(*prev_it->accent_label,
                              /*was_after_down_pitch=*/false,
                              /*consider_oracle=*/true);
  std::optional<JapaneseAccentState> pred_prev =
      GetAccentStateFromLabel(*prev_it->accent_label,
                              /*was_after_down_pitch=*/false,
                              /*consider_oracle=*/false);
  first_null = last_null = end;
  ++it;
  bool prev_had_nulls =
      AdvanceToNextLabeledSubnode(it, end, &first_null, &last_null);

  using FE = JapaneseAccentFeatureExtractor;
  FE::EdgeFeatures oracle_edge_features;
  FE::EdgeFeatures pred_edge_features;

  // Accumulates edge gradient: +1 for oracle features, -1 for predicted.
  auto push_gradient = [&](const FE::EdgeFeatures& features, float sign) {
    for (const std::string& feature : features) {
      const IndexedFloatFeature::IndexType id =
          analyzer_->indexer()->id(feature);
      if (id != IndexedFloatFeature::kInvalidIndex) {
        result_.gradient.push_back({id, sign});
      }
    }
  };

  // Extracts oracle and predicted edge features for a given from/to pair and
  // pushes gradients if they differ.
  auto process_edge =
      [&](const SubNodesIterator<JapaneseNodeMecari* const>& from_it,
          std::optional<JapaneseAccentState> oracle_from,
          std::optional<JapaneseAccentState> pred_from,
          const SubNodesIterator<JapaneseNodeMecari* const>& to_it,
          std::optional<JapaneseAccentState> oracle_to,
          std::optional<JapaneseAccentState> pred_to) {
        if (!oracle_from.has_value() || !pred_from.has_value() ||
            !oracle_to.has_value() || !pred_to.has_value()) {
          return;
        }
        if (*oracle_from != *pred_from || *oracle_to != *pred_to) {
          analyzer_->accent_feature_extractor()->ExtractEdgeFeatures(
              from_it, *oracle_from, to_it, *oracle_to, oracle_edge_features);
          analyzer_->accent_feature_extractor()->ExtractEdgeFeatures(
              from_it, *pred_from, to_it, *pred_to, pred_edge_features);
          push_gradient(oracle_edge_features, 1.0f);
          push_gradient(pred_edge_features, -1.0f);
        }
      };

  constexpr JapaneseAccentState kNullState = JapaneseAccentState::Null();
  while (it != end) {
    const auto& curr_subnode = *it;
    const std::optional<JapaneseAccentState> oracle_curr =
        GetAccentStateFromLabel(
            *curr_subnode.accent_label,
            oracle_prev.has_value()
                ? std::make_optional(oracle_prev->has_down_pitch_in_phrase())
                : std::nullopt,
            /*consider_oracle=*/true);
    const std::optional<JapaneseAccentState> pred_curr =
        GetAccentStateFromLabel(
            *it->accent_label,
            pred_prev.has_value()
                ? std::make_optional(pred_prev->has_down_pitch_in_phrase())
                : std::nullopt,
            /*consider_oracle=*/false);

    if (!prev_had_nulls) {
      // Adjacent labeled subnodes: compute a→b gradient.
      process_edge(prev_it, oracle_prev, pred_prev, it, oracle_curr, pred_curr);
    } else {
      // Null subnodes intervene: compute a→null[0] and null[-1]→b gradients.
      process_edge(prev_it, oracle_prev, pred_prev, first_null, kNullState,
                   kNullState);
      process_edge(last_null, kNullState, kNullState, it, oracle_curr,
                   pred_curr);
    }

    oracle_prev = oracle_curr;
    pred_prev = pred_curr;
    prev_it = it;
    first_null = last_null = end;
    ++it;
    prev_had_nulls =
        AdvanceToNextLabeledSubnode(it, end, &first_null, &last_null);
  }
}

void AccentStructuredLearningInstance::Evaluate(
    const std::vector<JapaneseNodeMecari*>& oracle,
    subako_nlp::evaluation::ConfusionMatrix* cmatrix) {
  int correct = 0;
  int wrong = 0;
  for (const JapaneseNodeMecari* node : oracle) {
    for (const auto& subnode : node->subnodes) {
      if (subnode.accent_label == nullptr ||
          !subnode.accent_label->has_oracle_accent() ||
          !subnode.accent_label->has_predicted_accent())
        continue;
      if (subnode.accent_label->oracle_index() ==
          subnode.accent_label->predicted_index()) {
        ++correct;
      } else {
        ++wrong;
      }
    }
  }
  cmatrix->Clear();
  cmatrix->set_true_positive(correct);
  cmatrix->set_false_negative(wrong);
  if (wrong == 0) cmatrix->set_exact(1);
}

std::vector<const AnnotatedSentence*> GetPitchAccentExamples(
    const TrainingCorpus& corpus) {
  std::vector<const AnnotatedSentence*> accent_examples;
  for (const AnnotatedSentence& example : corpus.sentences()) {
    if (!SentenceHasAccents(example)) continue;
    accent_examples.push_back(&example);
  }
  return accent_examples;
}

std::vector<const AnnotatedSentence*> GetPitchAccentExamples(
    const std::vector<const AnnotatedSentence*>& examples) {
  std::vector<const AnnotatedSentence*> accent_examples;
  for (const AnnotatedSentence* example : examples) {
    if (!SentenceHasAccents(*example)) continue;
    accent_examples.push_back(example);
  }
  return accent_examples;
}

PitchAccentTrainer::PitchAccentTrainer(
    const JapaneseLatticePopulatorResources& lattice_populator_resources,
    const JapaneseTrainerSpec& trainer_spec,
    const JapaneseAccentFeatureExtractorData* initial_model_data)
    : online_trainer_(new subako_nlp::OnlineTrainer()),
      initial_model_data_(initial_model_data) {
  concurrent_feature_collector_ =
      initial_model_data->indexer() == nullptr
          ? std::make_unique<subako_nlp::ConcurrentFeatureCollector>(
                kTrainerHashFunction)
          : std::make_unique<subako_nlp::ConcurrentFeatureCollector>(
                initial_model_data->indexer());
  feature_extractor_ = std::make_unique<JapaneseAccentFeatureExtractor>(
      concurrent_feature_collector_.get(), initial_model_data->config(),
      lattice_populator_resources.suffix_word_verbalizer);
}

absl::Status PitchAccentTrainer::AddCorpus(bool is_test,
                                           TrainingCorpus&& corpus) {
  TrainingCorpus& target = is_test ? test_corpus_ : train_corpus_;
  if (target.sentences().empty()) {
    target = std::move(corpus);
  } else {
    ExtractAndAppendElements(corpus.mutable_sentences(),
                             target.mutable_sentences());
  }
  return absl::OkStatus();
}

void PitchAccentTrainer::RepopulateFeatureVectors() {
  const std::size_t num_shards = std::max<std::size_t>(
      1,
      lattice_builder_.has_value() ? lattice_builder_->builders().size() : 1);
  std::vector<std::vector<AccentStructuredLearningInstance*>> shards(
      num_shards);

  for (const auto& x : online_trainer_->x()) {
    auto* inst = static_cast<AccentStructuredLearningInstance*>(x.get());
    shards[inst->shard_id() % num_shards].push_back(inst);
  }
  for (const auto& x : online_trainer_->x_test()) {
    auto* inst = static_cast<AccentStructuredLearningInstance*>(x.get());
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

absl::Status PitchAccentTrainer::BuildLearningInstances(bool is_test) {
  const TrainingCorpus& corpus = is_test ? test_corpus_ : train_corpus_;
  LOG(INFO) << "Building "
            << strings::SimpleItoaWithCommas(corpus.sentences_size())
            << " pitch accent " << (is_test ? "test" : "training")
            << " learning instances...";

  const std::size_t num_sentences = corpus.sentences_size();
  if (is_test) {
    online_trainer_->ResizeTest(num_sentences);
  } else {
    online_trainer_->Resize(num_sentences);
  }

  TextDictionary unknown_tokens;
  ABSL_RETURN_IF_ERROR(lattice_builder_->Build(
      corpus, &unknown_tokens,
      [&](std::size_t i, LatticeT&& lattice,
          std::size_t shard_id) -> absl::Status {
        auto instance = std::make_unique<AccentStructuredLearningInstance>(
            is_test, analyzer_, std::move(lattice), shard_id);
        if (is_test) {
          online_trainer_->SetTest(i, std::move(instance));
        } else {
          online_trainer_->Set(i, std::move(instance));
        }
        return absl::OkStatus();
      }));
  return absl::OkStatus();
}

absl::StatusOr<flatbuffers::FlatBufferBuilder> PitchAccentTrainer::Train(
    const JapaneseTrainerSpec& trainer_spec,
    std::size_t num_lattice_builder_threads,
    JapaneseModelMetadata* metadata_proto) {
  const auto& accent_trainer_spec = trainer_spec.pitch_accent_trainer_spec();
  const int cache_size = accent_trainer_spec.lookup_cache_size();
  ABSL_RETURN_IF_ERROR(ValidateLookupCacheSize(
      cache_size, "PitchAccentTrainerSpec.lookup_cache_size"));

  lattice_builder_.emplace(num_lattice_builder_threads, analyzer_);
  feature_extractor_->set_collect_only(true);
  ABSL_RETURN_IF_ERROR(BuildLearningInstances(/*is_test=*/false));
  ABSL_RETURN_IF_ERROR(BuildLearningInstances(/*is_test=*/true));

  // Warm-up the feature IDs.
  // This improves cache locality of the resulting `MutableFeatureWeights`.
  const auto& xs = online_trainer_->x();
  const std::size_t x_size = xs.size();
  constexpr std::size_t kWarmupSize = 25000;
  std::size_t warmup_size = std::min(x_size, kWarmupSize);
  std::size_t step_size = 0;
  if (warmup_size > 0) {
    step_size = x_size / warmup_size;
    warmup_size = x_size / step_size;
  }
  if (warmup_size > 0) {
    LOG(INFO) << "Single-threaded warm-up with "
              << strings::SimpleItoaWithCommas(warmup_size) << " sentences...";
    for (std::size_t i = 0; i < x_size; i += step_size) {
      static_cast<AccentStructuredLearningInstance*>(xs[i].get())
          ->ThreadSafeInit();
    }
    concurrent_feature_collector_->Flush();
  }
  const std::size_t num_shards = std::max<std::size_t>(
      1,
      lattice_builder_.has_value() ? lattice_builder_->builders().size() : 1);
  const auto init_sharded = [num_shards](const auto& instances,
                                         std::size_t skip_step) {
    std::vector<std::vector<AccentStructuredLearningInstance*>> shards(
        num_shards);
    for (std::size_t i = 0; i < instances.size(); ++i) {
      if (skip_step > 0 && (i % skip_step) == 0) continue;
      auto* inst =
          static_cast<AccentStructuredLearningInstance*>(instances[i].get());
      shards[inst->shard_id() % num_shards].push_back(inst);
    }

    thread::BoundedBundle bundle(num_shards);
    for (std::size_t s = 0; s < num_shards; ++s) {
      if (shards[s].empty()) continue;
      bundle.Add([&shard = shards[s]]() {
        for (auto* inst : shard) {
          inst->ThreadSafeInit();
        }
      });
    }
    bundle.JoinAll();
  };
  init_sharded(xs, step_size);
  // Initialize test instances without counting their lookups into the static
  // lookup cache frequencies.
  if (!online_trainer_->x_test().empty()) {
    concurrent_feature_collector_->set_count_frequencies(false);
    absl::Cleanup restore_count_frequencies = [this]() {
      concurrent_feature_collector_->set_count_frequencies(true);
    };
    init_sharded(online_trainer_->x_test(), /*skip_step=*/0);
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

  LOG(INFO) << "Training pitch accent prediction...";

  analyzer_->set_accent_margin_bonus(accent_trainer_spec.margin_bonus());

  auto& metrics = *metadata_proto->mutable_accent_metrics()->mutable_metrics();
  evaluation::Timer timer(&metrics);
  timer.Start(kTrainTimerName);

  float best_accuracy;
  {
    ABSL_ASSIGN_OR_RETURN(
        auto optimizer,
        OptimizerFromParams(accent_trainer_spec.optimizer_params()));
    subako_nlp::OnlineTrainer::TrainOptions train_options;
    if (accent_trainer_spec.max_epochs() != 0) {
      train_options.max_epochs = accent_trainer_spec.max_epochs();
    }
    if (accent_trainer_spec.best_tolerant_epochs() != 0) {
      train_options.best_tolerant_epochs =
          accent_trainer_spec.best_tolerant_epochs();
    }
    ABSL_RETURN_IF_ERROR(online_trainer_->Train(
        optimizer.get(), mutable_feature_weights_->mutable_weight_vector(),
        &best_accuracy, train_options));
  }

  // Serialize feature extractor data.
  flatbuffers::FlatBufferBuilder fbb;
  const auto ja_fe_config_offset = Copy(&fbb, initial_model_data_->config());
  ABSL_ASSIGN_OR_RETURN(
      const auto fi_data_offset,
      mutable_feature_weights_->Save(
          &fbb, subako_nlp::FeatureLookupCacheOptions{
                    .max_entries = static_cast<std::size_t>(cache_size)}));
  {
    const auto accent_fi = subako_nlp::FeatureIndexer::New(
        flatbuffers::GetTemporaryPointer(fbb, fi_data_offset));
    ABSL_RETURN_IF_ERROR(accent_fi->status());
    LOG(INFO) << "Accent " << accent_fi->SizeDebugString();
  }
  fbb.Finish(CreateJapaneseAccentFeatureExtractorData(fbb, ja_fe_config_offset,
                                                      fi_data_offset));

  // Use an immutable feature extractor from now on.
  // No need to repopulate the features, because they are re-populated on
  // every `analyzer_->PredictAccents` call.
  feature_extractor_ = std::make_unique<JapaneseAccentFeatureExtractor>(
      flatbuffers::GetRoot<JapaneseAccentFeatureExtractorData>(
          fbb.GetBufferPointer()),
      &analyzer_->suffix_word_verbalizer());
  ABSL_RETURN_IF_ERROR(feature_extractor_->status());
  analyzer_->set_accent_feature_extractor(feature_extractor_.get());
  mutable_feature_weights_ = nullptr;

  subako_nlp::evaluation::AddMetric("test-accent/trainer-best-accuracy",
                                    best_accuracy, &metrics);
  subako_nlp::evaluation::AddMetric(
      "train-accent/non-zero-weights-thousands",
      feature_extractor_->indexer()->size() / 1000, &metrics);

  // Predicted corpus should be generated in test mode.
  analyzer_->ConfigureForTest();

  online_trainer_ = nullptr;
  lattice_builder_ = std::nullopt;
  train_corpus_.Clear();
  test_corpus_.Clear();

  return fbb;
}

}  // namespace mecari
