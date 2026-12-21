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

#include "mecari/foreign_script/foreign_to_kana/tools/train_and_eval.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/base/casts.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/log/check.h"
#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/status/status_builder.h"
#include "absl/status/status_macros.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "absl/types/span.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "gloop/base/sysinfo.h"
#include "gloop/thread/fiber/bundle.h"
#include "gloop/thread/fiber/channel.h"
#include "gloop/thread/fiber/contrib/bounded_bundle/bounded_bundle.h"
#include "gloop/util/coding/elias_fano/coding.h"
#include "mecari/foreign_script/foreign_to_kana/foreign_to_kana_model_data.lite.fbs.h"
#include "mecari/foreign_script/foreign_to_kana/g2p_feature_extractor.h"
#include "mecari/foreign_script/foreign_to_kana/g2p_lattice.h"
#include "mecari/foreign_script/foreign_to_kana/g2p_train_lattice.h"
#include "mecari/foreign_script/foreign_to_kana/lattice_populator.h"
#include "mecari/foreign_script/foreign_to_kana/romaji_to_kana.h"
#include "mecari/foreign_script/foreign_to_kana/tools/g2p_vocabulary_builder.h"
#include "mecari/foreign_script/foreign_to_kana/vocabulary/g2p_vocabulary.h"
#include "mecari/foreign_script/foreign_to_kana/vocabulary/g2p_vocabulary.lite.fbs.h"
#include "mecari/fuzzy_pron/japanese_fuzzy_pron_match.h"
#include "subako_nlp/flatbuffers/flatbuffers_build.h"
#include "subako_nlp/structured_perceptron/concurrent_feature_collector.h"
#include "subako_nlp/structured_perceptron/feature.h"
#include "subako_nlp/structured_perceptron/feature_indexer.h"
#include "subako_nlp/structured_perceptron/feature_indexer.lite.fbs.h"
#include "subako_nlp/structured_perceptron/feature_indexer_build.h"
#include "subako_nlp/structured_perceptron/feature_indexer_quantize.h"
#include "subako_nlp/structured_perceptron/mutable_feature_indexer.h"
#include "subako_nlp/structured_perceptron/trainer/arow_fobos_optimizer.h"
#include "subako_nlp/structured_perceptron/trainer/instance.h"
#include "subako_nlp/structured_perceptron/trainer/online_trainer.h"
#include "subako_nlp/structured_perceptron/trainer/prune_weights.h"
#include "subako_nlp/structured_perceptron/trainer/quantize_weights.h"
#include "subako_nlp/text_lattice/text_lattice.h"
#include "subako_nlp/text_lattice/viterbi_decoder.h"
#include "subako_nlp/unicode/grapheme_clusters.h"

namespace mecari::foreign_to_kana::tools {
namespace {

using ::subako_nlp::BaseFeatureIndexer;
using ::subako_nlp::OnlineTrainer;
using ::subako_nlp::TextLatticeViterbiDecoder;

struct SharedG2PInstanceData {
  uint32_t vocabulary_size;
  float margin_bonus;
  absl::Span<const subako_nlp::IndexedFloatFeature::IndexType>
      grapheme_edge_feature_ids;
};

class G2PInstance : public subako_nlp::InstanceInterface {
 public:
  G2PInstance(G2PTrainLattice&& lattice, std::string&& target_romaji,
              std::vector<absl::string_view>&& grapheme_clusters,
              bool is_training, const SharedG2PInstanceData& shared_data)
      : lattice_(std::move(lattice)),
        target_romaji_(std::move(target_romaji)),
        grapheme_clusters_(std::move(grapheme_clusters)),
        is_training_(is_training),
        shared_data_(&shared_data) {}

  Result Decode(
      const subako_nlp::FloatFeatureWeightVector& weight_vector) override {
    for (auto& node : lattice_.each_begin_node()) {
      node.score = (*node.feature_vector) * weight_vector;
    }

    EdgeScorer edge_scorer{shared_data_->grapheme_edge_feature_ids,
                           weight_vector, shared_data_->vocabulary_size};

    lattice_.set_use_disallowed_flag(true);
    auto path_constraint = [target_romaji = absl::string_view(target_romaji_)](
                               absl::Span<const G2PTrainNode* const> path) {
      absl::string_view remaining = target_romaji;
      for (const auto* node : path) {
        if (!absl::StartsWith(remaining, node->romaji())) return false;
        remaining.remove_prefix(node->romaji().size());
      }
      return remaining.empty();
    };

    // We use a lot more `max_tries` here than at inference time because the
    // features weights aren't optimized yet, so we need to try harder to find
    // a valid oracle path.
    const auto oracle_path =
        TextLatticeViterbiDecoder<G2PTrainLattice>::DecodeWithPathConstraint(
            lattice_, edge_scorer, path_constraint, /*max_tries=*/500);
    lattice_.set_use_disallowed_flag(false);

    // Add margin bonus to disallowed nodes.
    if (is_training_) {
      const float margin_bonus = shared_data_->margin_bonus;
      for (auto& node : lattice_.each_begin_node()) {
        if (node.disallowed) {
          node.score += margin_bonus * (node.end() - node.begin());
        }
      }
    }

    const auto predicted = TextLatticeViterbiDecoder<G2PTrainLattice>::Decode(
        lattice_, edge_scorer);

    Result result;
    if (oracle_path.empty()) {
      LOG(WARNING) << (is_training_ ? "[TRAIN]" : "[TEST]")
                   << " Oracle path empty for " << lattice_.utf8_text() << " → "
                   << target_romaji_;
      result.loss = 1.0f;
      return result;
    }

    if (predicted.empty()) {
      LOG(WARNING) << (is_training_ ? "[TRAIN]" : "[TEST]")
                   << " Predicted path empty for " << lattice_.utf8_text()
                   << " → " << target_romaji_;
      result.loss = static_cast<float>(oracle_path.size());
      return result;
    }

    absl::flat_hash_map<const subako_nlp::IndexedFloatFeatureVector*, int>
        diffs;
    float loss = 0;
    int true_positive_size = 0;

    // Node features
    size_t p_i = 0;
    size_t o_i = 0;
    while (p_i < predicted.size() && o_i < oracle_path.size()) {
      const G2PTrainNode* p_node = predicted[p_i];
      const G2PTrainNode* o_node = oracle_path[o_i];

      if (p_node == o_node) {
        ++true_positive_size;
        ++p_i;
        ++o_i;
      } else if (p_node->begin() < o_node->begin()) {
        diffs[p_node->feature_vector] -= 1;
        ++loss;
        ++p_i;
      } else if (p_node->begin() > o_node->begin()) {
        diffs[o_node->feature_vector] += 1;
        ++loss;
        ++o_i;
      } else {
        // Same start, different node
        diffs[p_node->feature_vector] -= 1;
        diffs[o_node->feature_vector] += 1;
        loss += 2;
        ++p_i;
        ++o_i;
      }
    }
    while (p_i < predicted.size()) {
      diffs[predicted[p_i]->feature_vector] -= 1;
      ++loss;
      ++p_i;
    }
    while (o_i < oracle_path.size()) {
      diffs[oracle_path[o_i]->feature_vector] += 1;
      ++loss;
      ++o_i;
    }

    // Edge features
    absl::flat_hash_map<subako_nlp::IndexedFloatFeature::IndexType, int>
        edge_diffs;

    auto AddEdgeFeature = [&edge_diffs,
                           grapheme_edge_feature_ids =
                               shared_data_->grapheme_edge_feature_ids,
                           num_graphemes = (shared_data_->vocabulary_size + 1)](
                              const G2PNode* lnode, const G2PNode* rnode,
                              int sign) {
      // Grapheme edge
      subako_nlp::IndexedFloatFeature::IndexType g_idx =
          grapheme_edge_feature_ids[lnode->grapheme_trie_id * num_graphemes +
                                    rnode->grapheme_trie_id];
      if (g_idx != subako_nlp::IndexedFloatFeature::kInvalidIndex) {
        edge_diffs[g_idx] += sign;
      }
    };

    size_t ei = 0;
    size_t ej = 0;
    while (ei + 1 < predicted.size() && ej + 1 < oracle_path.size()) {
      const G2PNode* p_lnode = predicted[ei];
      const G2PNode* p_rnode = predicted[ei + 1];
      const G2PNode* o_lnode = oracle_path[ej];
      const G2PNode* o_rnode = oracle_path[ej + 1];

      if (p_lnode == o_lnode && p_rnode == o_rnode) {
        // Shared edge
        ++ei;
        ++ej;
      } else if (p_lnode->begin() < o_lnode->begin()) {
        AddEdgeFeature(p_lnode, p_rnode, -1);
        ++ei;
      } else if (p_lnode->begin() > o_lnode->begin()) {
        AddEdgeFeature(o_lnode, o_rnode, 1);
        ++ej;
      } else {
        // Same start for lnode, but different edge
        AddEdgeFeature(p_lnode, p_rnode, -1);
        AddEdgeFeature(o_lnode, o_rnode, 1);
        ++ei;
        ++ej;
      }
    }
    while (ei + 1 < predicted.size()) {
      AddEdgeFeature(predicted[ei], predicted[ei + 1], -1);
      ++ei;
    }
    while (ej + 1 < oracle_path.size()) {
      AddEdgeFeature(oracle_path[ej], oracle_path[ej + 1], 1);
      ++ej;
    }

    if (loss > 0 || !edge_diffs.empty()) {
      subako_nlp::FeatureVectorDiffsToSparseGradient(diffs, &result.gradient);

      // Append edge features
      for (const auto [idx, g] : edge_diffs) {
        if (g != 0) {
          result.gradient.push_back({idx, static_cast<float>(g)});
        }
      }
      result.gradient.Compress();
    }
    result.cmatrix.set_true_positive(true_positive_size);
    result.cmatrix.set_false_negative(oracle_path.size() - true_positive_size);
    result.cmatrix.set_false_positive(predicted.size() - true_positive_size);
    std::string predicted_str = "";
    for (const auto* node : predicted) {
      predicted_str += node->romaji();
    }
    result.cmatrix.set_exact(predicted_str == target_romaji_ ? 1 : 0);
    result.loss =
        result.cmatrix.false_positive() + result.cmatrix.false_negative();
    return result;
  }

  void Init() override {
    const int pron_len = target_romaji_.size();
    const int num_code_points = lattice_.size();

    constexpr int kMaxCodePoints = 63;
    constexpr int kMaxPronLen = 127;

    QCHECK_LE(num_code_points, kMaxCodePoints)
        << "Too many code points: " << num_code_points;
    QCHECK_LE(pron_len, kMaxPronLen) << "Target reading too long: " << pron_len;

    bool forward_valid[kMaxCodePoints + 1][kMaxPronLen + 1] = {};
    forward_valid[0][0] = true;

    for (int i = 0; i < num_code_points; ++i) {
      for (int k = 0; k <= pron_len; ++k) {
        if (!forward_valid[i][k]) continue;
        for (auto* node : lattice_.begin_nodes(i)) {
          if (absl::StartsWith(absl::string_view(target_romaji_).substr(k),
                               node->romaji())) {
            const int next_k = k + node->romaji_len;
            if (next_k <= pron_len) {
              forward_valid[node->end()][next_k] = true;
            }
          }
        }
      }
    }

    bool backward_valid[kMaxCodePoints + 1][kMaxPronLen + 1] = {};
    if (forward_valid[num_code_points][pron_len]) {
      backward_valid[num_code_points][pron_len] = true;
    }

    for (int j = num_code_points; j > 0; --j) {
      for (int k = 0; k <= pron_len; ++k) {
        if (!backward_valid[j][k]) continue;
        for (auto* node : lattice_.end_nodes(j)) {
          if (k >= node->romaji_len &&
              absl::string_view(target_romaji_)
                      .substr(k - node->romaji_len, node->romaji_len) ==
                  node->romaji()) {
            backward_valid[node->begin()][k - node->romaji_len] = true;
          }
        }
      }
    }

    for (auto& node : lattice_.each_begin_node()) {
      if (node.begin() < 0 || node.end() > num_code_points) continue;

      bool is_valid = false;
      for (int k = 0; k <= pron_len; ++k) {
        if (forward_valid[node.begin()][k] &&
            backward_valid[node.end()][k + node.romaji_len] &&
            absl::string_view(target_romaji_).substr(k, node.romaji_len) ==
                node.romaji()) {
          is_valid = true;
          if (target_romaji_ == "ba-ressun") {
            LOG(INFO) << "Marked allowed node: " << node.romaji() << " ["
                      << node.begin() << ", " << node.end() << ") k=" << k;
          }
          break;
        }
      }
      node.disallowed = !is_valid;
    }
  }

  const G2PTrainLattice& lattice() const { return lattice_; }
  absl::string_view target_romaji() const { return target_romaji_; }

  void RepopulateFeatures(
      const G2PFeatureExtractor& feature_extractor,
      const subako_nlp::BaseFeatureIndexer& feature_indexer) {
    lattice_.AllocateFeatureVectors();
    feature_extractor.PopulateFeatures(
        grapheme_clusters_, feature_indexer,
        reinterpret_cast<subako_nlp::ReadOnlyTextLattice<G2PNode>*>(&lattice_),
        /*debug=*/false);
  }

  void Score(const subako_nlp::BaseFeatureIndexer& feature_indexer) {
    for (G2PTrainNode& node : lattice_.each_begin_node()) {
      node.score = feature_indexer.Dot(*node.feature_vector);
    }
  }

  absl::Span<const subako_nlp::IndexedFloatFeature::IndexType>
  grapheme_edge_feature_ids() const {
    return shared_data_->grapheme_edge_feature_ids;
  }
  uint32_t vocabulary_size() const { return shared_data_->vocabulary_size; }

 private:
  G2PTrainLattice lattice_;
  std::string target_romaji_;
  const std::vector<absl::string_view> grapheme_clusters_;
  bool is_training_;
  const SharedG2PInstanceData* shared_data_;
};

class InstanceBuilder {
 public:
  InstanceBuilder(const G2PVocabulary& vocabulary,
                  const G2PFeatureExtractor& feature_extractor,
                  const subako_nlp::BaseFeatureIndexer& feature_indexer,
                  const SharedG2PInstanceData& shared_data)
      : vocabulary_(vocabulary),
        feature_extractor_(feature_extractor),
        feature_indexer_(&feature_indexer),
        shared_data_(&shared_data) {}

  absl::StatusOr<std::unique_ptr<G2PInstance>> Build(absl::string_view surface,
                                                     absl::string_view romaji,
                                                     bool is_training) {
    ABSL_ASSIGN_OR_RETURN(auto grapheme_clusters,
                          subako_nlp::SplitGraphemeClusters(surface));
    const int n = static_cast<int>(grapheme_clusters.size());
    if (n == 0) return absl::InvalidArgumentError("Empty surface");

    G2PTrainLattice lattice;
    ABSL_RETURN_IF_ERROR(
        PopulateLattice(lattice, surface, grapheme_clusters, vocabulary_));
    lattice.AllocateFeatureVectors();
    feature_extractor_.PopulateFeatures(
        grapheme_clusters, *feature_indexer_,
        reinterpret_cast<subako_nlp::ReadOnlyTextLattice<G2PNode>*>(&lattice));

    const int pron_len = romaji.size();
    const int num_code_points = lattice.size();

    constexpr int kMaxCodePoints = 64;
    constexpr int kMaxPronLen = 128;

    if (num_code_points > kMaxCodePoints || pron_len > kMaxPronLen) {
      return absl::InvalidArgumentError(
          absl::StrCat("Instance too long: code points=", num_code_points,
                       ", pron=", pron_len));
    }

    bool forward_valid[kMaxCodePoints + 1][kMaxPronLen + 1] = {};
    forward_valid[0][0] = true;

    for (int i = 0; i < num_code_points; ++i) {
      for (int k = 0; k <= pron_len; ++k) {
        if (!forward_valid[i][k]) continue;
        for (auto* node : lattice.begin_nodes(i)) {
          if (absl::StartsWith(romaji.substr(k), node->romaji())) {
            const int next_k = k + node->romaji_len;
            if (next_k <= pron_len) {
              forward_valid[node->end()][next_k] = true;
            }
          }
        }
      }
    }

    if (!forward_valid[num_code_points][pron_len]) {
      LOG(WARNING) << "Not reachable: surface=" << surface
                   << " romaji=" << romaji << " ("
                   << RomajiToHiragana(romaji).value_or(
                          "cannot convert to hiragana")
                   << ")";
      if (is_training) {
        LOG(WARNING) << "Lattice: "
                     << "\n"
                     << lattice.DebugString();
      }
      return absl::NotFoundError(absl::StrCat("Target reading '", romaji,
                                              "' not reachable in lattice"));
    }

    return std::make_unique<G2PInstance>(
        std::move(lattice), std::string(romaji), std::move(grapheme_clusters),
        is_training, *shared_data_);
  }

 private:
  const G2PVocabulary& vocabulary_;
  const G2PFeatureExtractor& feature_extractor_;
  const subako_nlp::BaseFeatureIndexer* feature_indexer_;
  const SharedG2PInstanceData* shared_data_;
};

inline std::string GetRomajiFromPath(
    absl::Span<const G2PTrainNode* const> path) {
  return GetRomajiFromPath(absl::MakeConstSpan(
      reinterpret_cast<const G2PNode* const*>(path.data()), path.size()));
}

void RescoreInstances(OnlineTrainer& trainer,
                      const G2PFeatureExtractor& feature_extractor,
                      const subako_nlp::BaseFeatureIndexer& fi) {
  LOG(INFO) << "Rescoring instances...";
  const auto process = [&](G2PInstance& instance) {
    instance.RepopulateFeatures(feature_extractor, fi);
    instance.Score(fi);
  };
  thread::BoundedBundle bundle(NumCPUs());
  for (auto& inst : trainer.x()) {
    if (inst == nullptr) continue;
    bundle.Add([&] { process(*absl::down_cast<G2PInstance*>(inst.get())); });
  }
  for (auto& inst : trainer.x_test()) {
    if (inst == nullptr) continue;
    bundle.Add([&] { process(*absl::down_cast<G2PInstance*>(inst.get())); });
  }
  bundle.JoinAll();
}

DirectEdgeScorer BuildDirectEdgeScorer(
    const subako_nlp::BaseFeatureIndexer& feature_indexer,
    uint32_t num_graphemes, std::vector<float>& grapheme_edge_weights) {
  std::vector<subako_nlp::IndexedFloatFeature::IndexType> grapheme_edge_ids;
  EdgeScorer::PrecomputeGraphemeEdgeFeatureIds(feature_indexer, num_graphemes,
                                               grapheme_edge_ids);

  grapheme_edge_weights.clear();
  grapheme_edge_weights.reserve(grapheme_edge_ids.size());
  for (auto id : grapheme_edge_ids) {
    grapheme_edge_weights.push_back(
        id != subako_nlp::IndexedFloatFeature::kInvalidIndex
            ? feature_indexer.GetWeight(id)
            : 0.0f);
  }
  return DirectEdgeScorer(grapheme_edge_weights, num_graphemes);
}

template <typename EdgeScorerT>
double Evaluate(
    absl::Span<const std::unique_ptr<subako_nlp::InstanceInterface>> instances,
    const EdgeScorerT& edge_scorer, bool use_constraint, bool fuzzy_match,
    std::vector<EvalError>* errors = nullptr,
    const TrainingOptions& options = {}) {
  if (instances.empty()) return 0.0;
  std::atomic<int> correct{0};
  std::atomic<int> total{0};

  std::vector<std::optional<EvalError>> errors_local;
  if (errors != nullptr) {
    errors_local.resize(instances.size());
  }
  {
    thread::BoundedBundle bundle(NumCPUs());
    for (std::size_t i = 0; i < instances.size(); ++i) {
      bundle.Add([&, instances, i]() {
        const G2PInstance& instance =
            *absl::down_cast<const G2PInstance*>(instances[i].get());
        G2PTrainLattice& lattice =
            const_cast<G2PTrainLattice&>(instance.lattice());
        lattice.set_use_disallowed_flag(false);
        const absl::string_view surface = lattice.utf8_text();
        const absl::string_view expected_romaji = instance.target_romaji();

        std::vector<G2PTrainNode*> path;
        if (use_constraint) {
          path = TextLatticeViterbiDecoder<G2PTrainLattice>::
              DecodeWithConstrainedSearch(
                  lattice, edge_scorer, RomajiPrefix(),
                  G2PPathConstraintTransition<G2PTrainNode>,
                  G2PPathConstraintSatisfied);
          std::vector<G2PTrainNode*> path2 =
              TextLatticeViterbiDecoder<G2PTrainLattice>::Decode(lattice,
                                                                 edge_scorer);
          const std::string romaji1 = GetRomajiFromPath(path);
          const std::string romaji2 = GetRomajiFromPath(path2);
          if (romaji1 != romaji2) {
            LOG(INFO) << "Constraint diff: " << surface
                      << " expected: " << expected_romaji
                      << " unconstrained: " << romaji2
                      << " constrained:" << romaji1;
          }
        } else {
          path = TextLatticeViterbiDecoder<G2PTrainLattice>::Decode(
              lattice, edge_scorer);
        }
        if (path.empty()) {
          if (errors != nullptr) {
            errors_local[i] = EvalError{
                .surface = std::string(surface),
                .expected_romaji = std::string(expected_romaji),
                .predicted_romaji = "<empty>",
            };
          }
        } else {
          const std::string predicted = GetRomajiFromPath(path);
          const bool is_correct =
              predicted == expected_romaji ||
              (fuzzy_match && mecari::FuzzyPronEq(predicted, expected_romaji));
          if (is_correct) {
            correct.fetch_add(1, std::memory_order_relaxed);
          } else {
            if (errors != nullptr) {
              errors_local[i] = EvalError{
                  .surface = std::string(surface),
                  .expected_romaji = std::string(expected_romaji),
                  .predicted_romaji = predicted,
              };
            }
          }
        }
        total.fetch_add(1, std::memory_order_relaxed);
      });
    }
    bundle.JoinAll();
  }

  if (errors != nullptr) {
    errors->reserve(total.load() - correct.load());
    for (const auto& error : errors_local) {
      if (error.has_value()) {
        errors->push_back(std::move(*error));
      }
    }
  }

  return total.load() > 0 ? static_cast<double>(correct.load()) / total : 0.0;
}

absl::StatusOr<flatbuffers::Offset<subako_nlp::FeatureIndexerData>>
PruneWeights(float keep_ratio, const subako_nlp::FeatureIndexerData* data,
             flatbuffers::FlatBufferBuilder& fbb) {
  std::vector<std::uint32_t> out_keys;
  subako_nlp::FloatFeatureWeightVector out_weights;
  ABSL_ASSIGN_OR_RETURN(auto keys_decoder,
                        elias_fano::ForwardDecoder::Make(absl::MakeSpan(
                            reinterpret_cast<const char*>(data->keys()->data()),
                            data->keys()->size())));
  ABSL_RETURN_IF_ERROR(subako_nlp::PruneWeights(
      1.0f - keep_ratio, *data->weights_as_FeatureWeightsFloats()->weights(),
      /*key_fn=*/[&keys_decoder] { return keys_decoder.value(); },
      /*next_key_fn=*/[&keys_decoder] { keys_decoder.Next(); }, out_keys,
      out_weights));

  // Build `FeatureIndexerData` flatbuffer.
  const auto fb_keys = subako_nlp::BuildFeatureKeysData(out_keys, &fbb);
  const auto fb_weights =
      subako_nlp::CreateFeatureWeightsFloats(fbb, fbb.CreateVector(out_weights))
          .Union();
  return subako_nlp::CreateFeatureIndexerData(
      fbb, fb_keys, subako_nlp::FeatureWeightsData::FeatureWeightsFloats,
      fb_weights, data->hash_fn());
}

}  // namespace

absl::StatusOr<AlignmentWithEmissions> ParseAlignmentWithProbabilities(
    absl::string_view alignment_str) {
  AlignmentWithEmissions result;
  for (const absl::string_view token :
       absl::StrSplit(alignment_str, ' ', absl::SkipEmpty())) {
    auto token_parts = absl::StrSplit(token, '|');
    auto it = token_parts.begin();
    if (it == token_parts.end()) {
      return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
             << "Invalid alignment (empty): " << alignment_str;
    }
    absl::string_view g = *it++;
    if (g.empty()) {
      return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
             << "Invalid alignment (empty graphemes): " << alignment_str;
    }
    if (it == token_parts.end()) {
      return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
             << "Invalid alignment (missing romaji): " << alignment_str;
    }
    absl::string_view r = *it++;
    if (r.empty()) {
      return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
             << "Invalid alignment (empty romaji): " << alignment_str;
    }
    if (it == token_parts.end()) {
      return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
             << "Invalid alignment (missing probability): " << alignment_str;
    }
    double prob;
    if (!absl::SimpleAtod(*it++, &prob)) {
      return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
             << "Invalid alignment (invalid probability): " << alignment_str;
    }
    if (it != token_parts.end()) {
      return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
             << "Invalid alignment (extra fields): " << alignment_str;
    }
    result.tokens.push_back({std::string(g), std::string(r), prob});
    absl::StrAppend(&result.graphemes, g);
    absl::StrAppend(&result.romaji, r);
  }
  return result;
}

absl::flat_hash_map<std::string,
                    absl::flat_hash_set<std::pair<std::string, float>>>
BuildVocabulary(absl::Span<const AlignmentWithEmissions> alignments,
                float threshold) {
  absl::flat_hash_map<std::string,
                      absl::flat_hash_set<std::pair<std::string, float>>>
      vocab;

  for (const AlignmentWithEmissions& alignment : alignments) {
    for (const TokenAlignmentWithProbability& token : alignment.tokens) {
      if (token.probability >= threshold) {
        vocab[token.graphemes].insert({token.romaji, token.probability});
      }
    }
  }

  return vocab;
}

absl::StatusOr<TrainingResult> RunTrainingAndEval(
    flatbuffers::FlatBufferBuilder& fbb,
    const absl::flat_hash_map<
        std::string, absl::flat_hash_set<std::pair<std::string, float>>>& vocab,
    absl::Span<const Example> train_pairs, absl::Span<const Example> test_pairs,
    const TrainingOptions& options) {
  LOG(INFO) << "Vocabulary size: " << vocab.size();

  flatbuffers::FlatBufferBuilder vocab_fbb;
  ABSL_ASSIGN_OR_RETURN(flatbuffers::Offset<G2PVocabularyFb> g2p_vocab_offset,
                        tools::BuildG2PVocabularyFb(vocab_fbb, vocab));
  vocab_fbb.Finish(g2p_vocab_offset);

  const G2PVocabularyFb* vocab_fb =
      flatbuffers::GetRoot<G2PVocabularyFb>(vocab_fbb.GetBufferPointer());
  ABSL_ASSIGN_OR_RETURN(G2PVocabulary vocabulary,
                        G2PVocabulary::From(vocab_fb));
  G2PFeatureExtractor feature_extractor;
  const uint32_t num_graphemes = vocabulary.num_spellings();

  subako_nlp::MutableFeatureIndexer initial_fi(
      subako_nlp::FeatureIndexerHashFunction::FARMHASH32);

  std::vector<subako_nlp::IndexedFloatFeature::IndexType> grapheme_edge_ids;
  EdgeScorer::PrecomputeGraphemeEdgeFeatureIds(initial_fi, num_graphemes,
                                               grapheme_edge_ids);

  subako_nlp::ConcurrentFeatureCollector collector(std::move(initial_fi));

  LOG(INFO) << "Building training instances...";
  OnlineTrainer trainer;
  std::atomic<int> skipped{0};

  SharedG2PInstanceData shared_data{
      .vocabulary_size = num_graphemes,
      .margin_bonus = options.margin_bonus,
      .grapheme_edge_feature_ids = grapheme_edge_ids,
  };

  std::vector<std::unique_ptr<G2PInstance>> instances(train_pairs.size());
  const std::size_t num_workers =
      std::min<std::size_t>(NumCPUs(), train_pairs.size());
  if (num_workers > 0) {
    std::vector<InstanceBuilder> builders;
    builders.reserve(num_workers);
    for (std::size_t i = 0; i < num_workers; ++i) {
      builders.emplace_back(vocabulary, feature_extractor, collector,
                            shared_data);
    }

    thread::Channel<std::size_t> channel(train_pairs.size());
    for (std::size_t i = 0; i < train_pairs.size(); ++i) {
      channel.writer()->Write(i);
    }
    channel.writer()->Close();

    {
      thread::Bundle bundle;
      for (std::size_t worker_i = 0; worker_i < num_workers; ++worker_i) {
        bundle.Add([&, worker_i]() {
          std::size_t i;
          while (channel.reader()->Read(&i)) {
            auto instance_or = builders[worker_i].Build(train_pairs[i].surface,
                                                        train_pairs[i].romaji,
                                                        /*is_training=*/true);
            if (!instance_or.ok()) {
              VLOG(1) << "Skipping '" << train_pairs[i].surface
                      << "': " << instance_or.status().message();
              skipped.fetch_add(1, std::memory_order_relaxed);
            } else {
              instances[i] = std::move(*instance_or);
            }
          }
        });
      }
      bundle.JoinAll();
    }
  }

  std::atomic<int> test_skipped{0};
  std::vector<std::unique_ptr<G2PInstance>> test_instances(test_pairs.size());
  const std::size_t num_test_workers =
      std::min<std::size_t>(NumCPUs(), test_pairs.size());
  if (num_test_workers > 0) {
    std::vector<InstanceBuilder> builders;
    builders.reserve(num_test_workers);
    for (std::size_t i = 0; i < num_test_workers; ++i) {
      builders.emplace_back(vocabulary, feature_extractor, collector,
                            shared_data);
    }

    thread::Channel<std::size_t> channel(test_pairs.size());
    for (std::size_t i = 0; i < test_pairs.size(); ++i) {
      channel.writer()->Write(i);
    }
    channel.writer()->Close();

    {
      thread::Bundle bundle;
      for (std::size_t worker_i = 0; worker_i < num_test_workers; ++worker_i) {
        bundle.Add([&, worker_i]() {
          std::size_t i;
          while (channel.reader()->Read(&i)) {
            auto instance_or = builders[worker_i].Build(test_pairs[i].surface,
                                                        test_pairs[i].romaji,
                                                        /*is_training=*/false);
            if (!instance_or.ok()) {
              VLOG(1) << "Skipping '" << test_pairs[i].surface
                      << "': " << instance_or.status().message();
              test_skipped.fetch_add(1, std::memory_order_relaxed);
            } else {
              test_instances[i] = std::move(*instance_or);
            }
          }
        });
      }
      bundle.JoinAll();
    }
  }

  LOG(INFO) << "Converting feature collector to mutable feature indexer...";
  ABSL_ASSIGN_OR_RETURN(
      std::unique_ptr<subako_nlp::MutableFeatureIndexer> mutable_fi_ptr,
      std::move(collector).ToMutableFeatureIndexer());
  subako_nlp::MutableFeatureIndexer& mutable_fi = *mutable_fi_ptr;

  // Repopulate feature vectors with the final feature indexer.
  LOG(INFO) << "Repopulating features...";
  size_t num_train_instances = instances.size();
  size_t num_test_instances = test_instances.size();
  {
    // We can safely repopulate the features in parallel because we've already
    // collected all the feature fingerprints, so `mutable_fi` won't be changed.
    thread::BoundedBundle bundle(NumCPUs());
    for (auto& instance : instances) {
      if (instance == nullptr) {
        --num_train_instances;
        continue;
      }
      bundle.Add(
          [&] { instance->RepopulateFeatures(feature_extractor, mutable_fi); });
    }
    for (auto& instance : test_instances) {
      if (instance == nullptr) {
        --num_test_instances;
        continue;
      }
      bundle.Add(
          [&] { instance->RepopulateFeatures(feature_extractor, mutable_fi); });
    }
    bundle.JoinAll();
  }

  std::vector<subako_nlp::IndexedFloatFeature::IndexType>
      grapheme_edge_feature_ids;
  EdgeScorer::PrecomputeGraphemeEdgeFeatureIds(mutable_fi, num_graphemes,
                                               grapheme_edge_feature_ids);
  shared_data.grapheme_edge_feature_ids = grapheme_edge_feature_ids;

  trainer.Reserve(num_train_instances);
  for (auto& instance : instances) {
    if (instance != nullptr) {
      ABSL_RETURN_IF_ERROR(trainer.Add(std::move(instance)));
    }
  }
  trainer.ReserveTest(num_test_instances);
  for (auto& instance : test_instances) {
    if (instance != nullptr) {
      ABSL_RETURN_IF_ERROR(trainer.AddTest(std::move(instance)));
    }
  }

  LOG(INFO) << "Train instances: " << trainer.size()
            << "  skipped: " << skipped.load();
  LOG(INFO) << "Test instances: " << trainer.test_size()
            << "  skipped: " << test_skipped.load();
  LOG(INFO) << "Margin bonus: " << options.margin_bonus;

  ABSL_ASSIGN_OR_RETURN(
      auto optimizer,
      subako_nlp::ArowFobosOptimizer::Build(
          subako_nlp::ArowFobosOptimizerParams{options.arow, options.fobos}));

  ABSL_RETURN_IF_ERROR(
      trainer.Train(optimizer.get(), mutable_fi.mutable_weight_vector()));

  LOG(INFO) << "Converting weights to the final format...";
  flatbuffers::FlatBufferBuilder fi_fbb;
  ABSL_ASSIGN_OR_RETURN(
      flatbuffers::Offset<subako_nlp::FeatureIndexerData> fi_offset,
      mutable_fi.Save(&fi_fbb));
  fi_fbb.Finish(fi_offset);
  const std::unique_ptr<subako_nlp::FeatureIndexer> fi =
      subako_nlp::FeatureIndexer::New(
          flatbuffers::GetRoot<subako_nlp::FeatureIndexerData>(
              fi_fbb.GetBufferPointer()));

  TrainingResult result;
  LOG(INFO) << "Evaluating full-word accuracy...";
  RescoreInstances(trainer, feature_extractor, *fi);

  std::vector<float> grapheme_edge_weights;
  DirectEdgeScorer edge_scorer =
      BuildDirectEdgeScorer(*fi, num_graphemes, grapheme_edge_weights);
  const double train_acc_unconstrained =
      Evaluate(trainer.x(), edge_scorer,
               /*use_constraint=*/false,
               /*fuzzy_match=*/false, /*errors=*/nullptr, options);
  const double train_acc_constrained =
      Evaluate(trainer.x(), edge_scorer, /*use_constraint=*/true,
               /*fuzzy_match=*/false, /*errors=*/nullptr, options);
  const double train_acc_constrained_fuzzy =
      Evaluate(trainer.x(), edge_scorer, /*use_constraint=*/true,
               /*fuzzy_match=*/true, /*errors=*/nullptr, options);
  const double test_acc_unconstrained =
      Evaluate(trainer.x_test(), edge_scorer,
               /*use_constraint=*/false,
               /*fuzzy_match=*/false, /*errors=*/nullptr, options);
  const double test_acc_constrained =
      Evaluate(trainer.x_test(), edge_scorer,
               /*use_constraint=*/true,
               /*fuzzy_match=*/false, /*errors=*/nullptr, options);
  const double test_acc_constrained_fuzzy =
      Evaluate(trainer.x_test(), edge_scorer,
               /*use_constraint=*/true,
               /*fuzzy_match=*/true, /*errors=*/nullptr, options);

  flatbuffers::FlatBufferBuilder* fi_pruned_fbb;
  flatbuffers::FlatBufferBuilder fi_pruned_fbb_instance;
  if (options.prune_keep_ratio == 1.0f) {
    fi_pruned_fbb = &fi_fbb;
  } else {
    LOG(INFO) << "Pruning weights with keep ratio " << options.prune_keep_ratio;
    ABSL_ASSIGN_OR_RETURN(
        flatbuffers::Offset<subako_nlp::FeatureIndexerData> fi_pruned_offset,
        PruneWeights(options.prune_keep_ratio,
                     flatbuffers::GetRoot<subako_nlp::FeatureIndexerData>(
                         fi_fbb.GetBufferPointer()),
                     fi_pruned_fbb_instance));
    fi_pruned_fbb_instance.Finish(fi_pruned_offset);
    fi_pruned_fbb = &fi_pruned_fbb_instance;
  }
  const std::unique_ptr<subako_nlp::FeatureIndexer> fi_pruned =
      subako_nlp::FeatureIndexer::New(
          flatbuffers::GetRoot<subako_nlp::FeatureIndexerData>(
              fi_pruned_fbb->GetBufferPointer()));

  LOG(INFO) << "Evaluating pruned weights...";
  RescoreInstances(trainer, feature_extractor, *fi_pruned);
  DirectEdgeScorer edge_scorer_pruned =
      BuildDirectEdgeScorer(*fi_pruned, num_graphemes, grapheme_edge_weights);
  const double train_accuracy_constrained_fuzzy_pruned =
      Evaluate(trainer.x(), edge_scorer_pruned,
               /*use_constraint=*/true,
               /*fuzzy_match=*/true, /*errors=*/nullptr, options);
  const double test_accuracy_constrained_fuzzy_pruned =
      Evaluate(trainer.x_test(), edge_scorer_pruned,
               /*use_constraint=*/true,
               /*fuzzy_match=*/true, /*errors=*/nullptr, options);

  flatbuffers::FlatBufferBuilder* fi_quantized_fbb;
  flatbuffers::FlatBufferBuilder fi_quantized_fbb_instance;
  if (options.quantization ==
      subako_nlp::quantization::QuantizationType::NONE) {
    fi_quantized_fbb = fi_pruned_fbb;
  } else {
    LOG(INFO) << "Quantizing weights to "
              << AbslUnparseFlag(options.quantization);
    ABSL_ASSIGN_OR_RETURN(
        flatbuffers::Offset<subako_nlp::FeatureIndexerData> fi_quantized_offset,
        subako_nlp::QuantizeFeatureIndexerData(
            flatbuffers::GetRoot<subako_nlp::FeatureIndexerData>(
                fi_pruned_fbb->GetBufferPointer()),
            options.quantization, &fi_quantized_fbb_instance));
    fi_quantized_fbb_instance.Finish(fi_quantized_offset);
    fi_quantized_fbb = &fi_quantized_fbb_instance;
  }
  const std::unique_ptr<subako_nlp::FeatureIndexer> fi_quantized =
      subako_nlp::FeatureIndexer::New(
          flatbuffers::GetRoot<subako_nlp::FeatureIndexerData>(
              fi_quantized_fbb->GetBufferPointer()));

  LOG(INFO) << "Evaluating pruned and quantized weights...";
  RescoreInstances(trainer, feature_extractor, *fi_quantized);
  DirectEdgeScorer edge_scorer_quantized = BuildDirectEdgeScorer(
      *fi_quantized, num_graphemes, grapheme_edge_weights);
  const double train_accuracy_constrained_fuzzy_pruned_quantized =
      Evaluate(trainer.x(), edge_scorer_quantized,
               /*use_constraint=*/true,
               /*fuzzy_match=*/true, /*errors=*/&result.train_errors, options);
  const double test_accuracy_constrained_fuzzy_pruned_quantized =
      Evaluate(trainer.x_test(), edge_scorer_quantized,
               /*use_constraint=*/true,
               /*fuzzy_match=*/true, /*errors=*/&result.test_errors, options);

  result.metrics = absl::StrCat(
      "metric\tvalue"
      "\ntrain_accuracy_unconstrained\t",
      train_acc_unconstrained, "\ntrain_accuracy_constrained\t",
      train_acc_constrained, "\ntrain_accuracy_constrained_fuzzy\t",
      train_acc_constrained_fuzzy,
      "\ntrain_accuracy_constrained_fuzzy_pruned\t",
      train_accuracy_constrained_fuzzy_pruned,
      "\ntrain_accuracy_constrained_fuzzy_pruned_quantized\t",
      train_accuracy_constrained_fuzzy_pruned_quantized,
      "\ntest_accuracy_unconstrained\t", test_acc_unconstrained,
      "\ntest_accuracy_constrained\t", test_acc_constrained,
      "\ntest_accuracy_constrained_fuzzy\t", test_acc_constrained_fuzzy,
      "\ntest_accuracy_constrained_fuzzy_pruned\t",
      test_accuracy_constrained_fuzzy_pruned,
      "\ntest_accuracy_constrained_fuzzy_pruned_quantized\t",
      test_accuracy_constrained_fuzzy_pruned_quantized, "\ntrain_size\t",
      trainer.size(), "\n", "test_size\t", trainer.test_size(),
      "\ntrain_skipped\t", skipped.load(), "\ntest_skipped\t",
      test_skipped.load(), "\nvocab_spellings\t", vocabulary.num_spellings(),
      "\nvocab_uniq_romaji\t", vocabulary.num_unique_romaji_values(),
      "\nnum_features\t", fi->size(), "\n");

  LOG(INFO) << "Serializing model...";
  auto vocab_nested =
      subako_nlp::CreateVectorFromFlatBufferBuilder(vocab_fbb, &fbb);
  auto fi_nested =
      subako_nlp::CreateVectorFromFlatBufferBuilder(*fi_quantized_fbb, &fbb);
  result.model =
      CreateForeignToKanaModelData(fbb, /*version=*/1, fi_nested, vocab_nested);
  return result;
}

}  // namespace mecari::foreign_to_kana::tools
