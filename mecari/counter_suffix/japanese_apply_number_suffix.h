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

#ifndef MECARI_COUNTER_SUFFIX_JAPANESE_APPLY_NUMBER_SUFFIX_H_
#define MECARI_COUNTER_SUFFIX_JAPANESE_APPLY_NUMBER_SUFFIX_H_

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/status.h"
#include "absl/status/status_builder.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/string_view.h"
#include "absl/types/span.h"
#include "mecari/counter_suffix/suffix_word_verbalizer.h"
#include "mecari/pron_type.h"
#include "mecari/semiotic/japanese_numeric_spans.h"
#include "mecari/semiotic/japanese_semiotic_type.h"
#include "mecari/text.h"
#include "subako_nlp/mallocator/mallocator.h"

namespace mecari {

namespace apply_number_suffix_internal {

using ::mecari::counter_suffix::SuffixWordVerbalizer;

template <typename NodeT>
struct SandhiInfo {
  NodeT* existing_lnode = nullptr;
  NodeT* existing_rnode = nullptr;
  absl::string_view num_pron;
  absl::string_view suf_pron;
};

template <typename NodeT>
struct SandhiResults {
  absl::flat_hash_map<NodeT*, std::vector<std::pair<NodeT*, SandhiInfo<NodeT>>>>
      l_r;
  absl::flat_hash_map<NodeT*, absl::flat_hash_set<NodeT*>> r_l;

  // The keys of `l_r` in the insertion order.
  std::vector<NodeT*> num_nodes;

  bool empty() const { return num_nodes.empty(); }

  void clear() {
    l_r.clear();
    r_l.clear();
    num_nodes.clear();
  }
};

class StringAllocator {
 public:
  explicit StringAllocator(::subako_nlp::MAllocatorOf<char>* allocator)
      : allocator_(allocator) {}

  absl::StatusOr<absl::string_view> GetOrAdd(absl::string_view str) {
    auto it = allocated_.find(str);
    if (it == allocated_.end()) {
      ABSL_ASSIGN_OR_RETURN(str, allocator_->AllocateString(str));
      allocated_.insert(str);
      return str;
    }
    return *it;
  }

 private:
  absl::flat_hash_set<absl::string_view> allocated_;
  ::subako_nlp::MAllocatorOf<char>* allocator_;
};

// Matches standalone Kanji power nodes (十/百/千/万) that are not populated as
// semiotic INTEGER nodes in Tenji mode, such as `2千本`, `3百本`, `1万本`, and
// `一万本`.
template <typename NodeT>
bool IsKanjiPowerNode(const NodeT& node) {
  if (node.surface().empty() || node.subnodes.size() != 1) return false;
  const absl::string_view surface = node.surface();
  const absl::string_view pron = node.subnodes[0].pron();
  return (surface == "十" && (pron == "じゅー" || pron == "じゅっ")) ||
         (surface == "百" &&
          (pron == "ひゃく" || pron == "びゃく" || pron == "ぴゃく" ||
           pron == "ひゃっ" || pron == "びゃっ" || pron == "ぴゃっ")) ||
         (surface == "千" && (pron == "せん" || pron == "ぜん")) ||
         (surface == "万" && pron == "まん");
}

template <typename NodeT>
bool IsNumberNodeForSandhi(const NodeT& node, PronType pron_type) {
  return node.semiotic_type == JapaneseSemioticType::INTEGER ||
         node.semiotic_type == JapaneseSemioticType::FRACTION ||
         node.semiotic_type == JapaneseSemioticType::DECIMAL ||
         (node.surface() == "何" && node.subnodes.size() == 1 &&
          (node.subnodes[0].pron() == "なに" ||
           node.subnodes[0].pron() == "なん")) ||
         absl::StrContains(node.surface(), "数") ||
         absl::StrContains(node.surface(), "いく") ||
         // In Tenji mode, myriad powers (万) and Kanji powers following Arabic
         // digits (e.g. `2千` in `2千本`, `3百` in `3百本`) are not semiotic
         // nodes, but we still want to apply counter sandhi after them.
         (pron_type == PronType::kTenji && IsKanjiPowerNode(node));
}

template <typename LatticeT>
bool IsSuffixNodeForSandhi(const LatticeT& lattice,
                           const typename LatticeT::value_type& node,
                           const SuffixWordVerbalizer& verbalizer) {
  return node.semiotic_type == JapaneseSemioticType::NONE &&
         node.subnodes.size() == 1 && lattice.is_fully_connected_left(&node) &&
         verbalizer.IsCounterSuffix(node.surface(), node.subnodes[0].pron());
}

template <typename LatticeT>
typename LatticeT::value_type* FindExistingSandhiNode(
    LatticeT* lattice, typename LatticeT::value_type* target,
    absl::string_view last_pron) {
  // Try to find a node that already has the desired pron.
  for (auto* node : lattice->begin_nodes(target->begin())) {
    if (node->end() == target->end() &&
        lattice->is_fully_connected_left(node) &&
        node->subnodes.back().pron() == last_pron &&
        node->subnodes.size() == target->subnodes.size()) {
      bool pron_matches = true;
      for (std::size_t i = 0; i < target->subnodes.size() - 1; ++i) {
        if (target->subnodes[i].pron() != node->subnodes[i].pron()) {
          pron_matches = false;
          break;
        }
      }
      if (pron_matches) return node;
    }
  }
  return nullptr;
}

template <typename NodeT>
absl::StatusOr<std::size_t> GetNumDecimalFractionDigits(const Text& text,
                                                        const NodeT* num_node,
                                                        PronType pron_type) {
  if (num_node->semiotic_type != JapaneseSemioticType::DECIMAL) return 0;

  std::size_t surface_end = num_node->end();

  // The subsequent character can sometimes affect the pronunciation.
  // For example, "10・2" is only parsed as decimal if followed by "%".
  if (num_node->end() < text.size()) ++surface_end;

  const std::vector<NumericSpan> spans = FindNumericSpans(
      text.slice(num_node->begin(), surface_end),
      pron_type == PronType::kTenji ? KanjiNumbersMode::kPureSubMyriadOnly
                                    : KanjiNumbersMode::kAll);
  for (const NumericSpan& span : spans) {
    if (span.is_decimal_frac() &&
        span.span.end <= num_node->end() - num_node->begin()) {
      return span.digits.size();
    }
  }
  return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
         << "Failed to analyze as decimal: [" << num_node->surface() << "] in "
         << text.str();
}

template <typename LatticeT>
absl::Status FindAllSandhiAtBoundary(
    const SuffixWordVerbalizer& verbalizer, PronType pron_type,
    LatticeT* lattice, int boundary, StringAllocator* string_allocator,
    SandhiResults<typename LatticeT::value_type>* result,
    std::vector<std::string>* diagnostics) {
  using NodeT = typename LatticeT::value_type;

  result->clear();
  std::string last_num_word_out;
  std::string counter_suffix_out;
  for (auto* num_node : lattice->end_nodes(boundary)) {
    if (!IsNumberNodeForSandhi(*num_node, pron_type)) continue;
    for (auto* suf_node : lattice->begin_nodes(boundary)) {
      if (!IsSuffixNodeForSandhi(*lattice, *suf_node, verbalizer)) continue;
      std::string* diagnostics_str = nullptr;
      if (diagnostics != nullptr) {
        diagnostics->emplace_back();
        diagnostics_str = &diagnostics->back();
      }
      ABSL_ASSIGN_OR_RETURN(
          const std::size_t num_decimal_fraction_digits,
          GetNumDecimalFractionDigits(lattice->text(), num_node, pron_type));
      ABSL_ASSIGN_OR_RETURN(
          const bool found,
          verbalizer.Verbalize(
              num_node->surface(), suf_node->surface(),
              num_node->subnodes.back().pron(),
              suf_node->subnodes.front().pron(), num_decimal_fraction_digits,
              /*code_point_before=*/num_node->begin() == 0
                  ? ""
                  : lattice->utf8_code_point(num_node->begin() - 1),
              &last_num_word_out, &counter_suffix_out, diagnostics_str));
      if (diagnostics != nullptr) {
        if (diagnostics->back().empty()) {
          diagnostics->pop_back();
        } else {
          diagnostics->back() =
              absl::StrCat(num_node->DebugString(), "\n",
                           suf_node->DebugString(), "\n", diagnostics->back());
        }
      }
      if (!found) continue;

      SandhiInfo<NodeT> sandhi;
      if (last_num_word_out != num_node->subnodes.back().pron()) {
        sandhi.existing_lnode =
            FindExistingSandhiNode(lattice, num_node, last_num_word_out);
        if (sandhi.existing_lnode != nullptr) {
          sandhi.existing_lnode->add_attribute(NodeT::COUNTER_SANDHI_NUM);
          // Do not set semiotic type yet to avoid interfering with
          // other matches at this location.
        }
        ABSL_ASSIGN_OR_RETURN(sandhi.num_pron,
                              string_allocator->GetOrAdd(last_num_word_out));
      } else {
        sandhi.existing_lnode = num_node;
        sandhi.num_pron = num_node->subnodes.back().pron();
      }
      if (counter_suffix_out != suf_node->subnodes.front().pron()) {
        sandhi.existing_rnode =
            FindExistingSandhiNode(lattice, suf_node, counter_suffix_out);
        ABSL_ASSIGN_OR_RETURN(sandhi.suf_pron,
                              string_allocator->GetOrAdd(counter_suffix_out));
        if (sandhi.existing_rnode != nullptr) {
          sandhi.existing_rnode->add_attribute(NodeT::COUNTER_SANDHI_SUF);
          sandhi.existing_rnode->semiotic_type = suf_node->semiotic_type;
          result->r_l[sandhi.existing_rnode].insert(num_node);
        }
      } else {
        sandhi.existing_rnode = suf_node;
        sandhi.suf_pron = suf_node->subnodes.back().pron();
      }
      result->l_r[num_node].emplace_back(suf_node, sandhi);
      result->r_l[suf_node].insert(num_node);
    }
    if (result->l_r.contains(num_node)) result->num_nodes.push_back(num_node);
  }

  return absl::OkStatus();
}

template <typename NodeT>
std::string FullPron(const NodeT& node, absl::string_view last) {
  auto span = absl::MakeConstSpan(node.subnodes);
  span.remove_suffix(1);
  std::string result =
      absl::StrJoin(span, " ", [](std::string* out, const auto& sub_node) {
        absl::StrAppend(out, sub_node.pron());
      });
  absl::StrAppend(&result, last);
  return result;
}

template <typename LatticeT>
void ApplySandhiAtBoundary(
    LatticeT* lattice, int boundary,
    const SandhiResults<typename LatticeT::value_type>& sandhis,
    StringAllocator* string_allocator) {
  using NodeT = typename LatticeT::value_type;

  const std::size_t lnodes_original_size = lattice->end_nodes(boundary).size();
  const std::size_t rnodes_original_size =
      lattice->begin_nodes(boundary).size();

  // 1. Add all new left (num) prons.
  // 2. Add/update right nodes and their constraints.
  absl::flat_hash_map<std::string, NodeT*> inserted_lnodes, inserted_rnodes;
  absl::flat_hash_set<std::pair<std::string, std::string>> inserted_pron_pairs;
  for (auto* lnode : sandhis.num_nodes) {
    for (const auto& it : sandhis.l_r.at(lnode)) {
      auto* rnode = it.first;
      const auto& info = it.second;

      if (lnode->has_semiotic_type() && info.existing_lnode != nullptr)
        info.existing_lnode->semiotic_type = lnode->semiotic_type;

      // It is possible for different nodes to be modified to the same pron
      // values, so we de-duplicate by the full pronunciation.
      std::string full_l_pron = FullPron(*lnode, info.num_pron);
      std::string full_r_pron = FullPron(*rnode, info.suf_pron);
      if (inserted_pron_pairs.contains({full_l_pron, full_r_pron})) {
        continue;
      } else {
        inserted_pron_pairs.emplace(full_l_pron, full_r_pron);
      }

      auto* l_target = info.existing_lnode;
      if (l_target == nullptr) {
        const auto pron_it = inserted_lnodes.find(full_l_pron);
        if (pron_it != inserted_lnodes.end()) l_target = pron_it->second;
      }
      if (l_target == nullptr) {
        l_target = lattice->CloneNode(lnode);
        l_target->subnodes.back().set_pron(info.num_pron);
        inserted_lnodes[full_l_pron] = l_target;
      }
      auto* r_target = info.existing_rnode;
      if (r_target == nullptr) {
        const auto pron_it = inserted_rnodes.find(full_r_pron);
        if (pron_it != inserted_rnodes.end()) r_target = pron_it->second;
      }
      if (r_target == nullptr) {
        r_target = lattice->CloneNode(rnode);
        r_target->set_pron(info.suf_pron);
        inserted_rnodes[full_r_pron] = r_target;
      }
      lattice->add_constraint(l_target, r_target);
    }
  }

  const absl::Span<NodeT* const> lnodes = lattice->end_nodes(boundary);
  const absl::Span<NodeT* const> rnodes = lattice->begin_nodes(boundary);
  for (std::size_t rnode_i = 0; rnode_i < rnodes_original_size; ++rnode_i) {
    auto* rnode = rnodes[rnode_i];
    // Allow every unmodified left node.
    for (std::size_t i = 0; i < lnodes_original_size; ++i) {
      lattice->add_constraint(lnodes[i], rnode);
    }
    lattice->OptimizePrevConstraints(rnode);
  }
  for (std::size_t i = lnodes_original_size; i < lnodes.size(); ++i)
    lnodes[i]->add_attribute(NodeT::COUNTER_SANDHI_NUM);
  for (std::size_t i = rnodes_original_size; i < rnodes.size(); ++i)
    rnodes[i]->add_attribute(NodeT::COUNTER_SANDHI_SUF);
}

}  // namespace apply_number_suffix_internal

// Applies number and counter suffix sandhi to all numeric nodes starting at
// `num_begin`, using the rules from
// mecari/counter_suffix.
//
// Number suffixes are a bit tricky as we turn a fully connected boundary
// to a fully restricted one by cloning the nodes, setting `prev_constraint` on
// all of them, and removing now unreachable nodes.
//
// An alternative would be to keep a vector of prev constraints for every node
// instead.
template <typename LatticeT>
absl::Status ApplyNumberSuffix(
    const counter_suffix::SuffixWordVerbalizer& verbalizer, PronType pron_type,
    LatticeT* lattice, std::vector<std::string>* diagnostics = nullptr) {
  using NodeT = typename LatticeT::value_type;

  apply_number_suffix_internal::StringAllocator string_allocator(
      lattice->mutable_allocator());
  apply_number_suffix_internal::SandhiResults<NodeT> sandhi_results;
  const int len = lattice->size();
  for (int boundary = 1; boundary < len; ++boundary) {
    ABSL_RETURN_IF_ERROR(apply_number_suffix_internal::FindAllSandhiAtBoundary(
        verbalizer, pron_type, lattice, boundary, &string_allocator,
        &sandhi_results, diagnostics));
    if (!sandhi_results.empty()) {
      apply_number_suffix_internal::ApplySandhiAtBoundary(
          lattice, boundary, sandhi_results, &string_allocator);
    }
  }
  return absl::OkStatus();
}

}  // namespace mecari

#endif  // MECARI_COUNTER_SUFFIX_JAPANESE_APPLY_NUMBER_SUFFIX_H_
