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

#ifndef MECARI_JAPANESE_ANNOTATION_POPULATOR_H_
#define MECARI_JAPANESE_ANNOTATION_POPULATOR_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/status.h"
#include "absl/status/status_builder.h"
#include "absl/status/status_macros.h"
#include "absl/strings/match.h"
#include "absl/strings/str_join.h"
#include "absl/strings/string_view.h"
#include "absl/types/span.h"
#include "gloop/util/status/ret_check.h"
#include "google/protobuf/message.h"
#include "mecari/analyzer_diagnostics.h"
#include "mecari/corpus.pb.h"
#include "mecari/detokenizer.h"
#include "mecari/fuzzy_pron/fuzzy_token_to_node_aligner.h"
#include "mecari/fuzzy_pron/japanese_fuzzy_pron_match.h"
#include "mecari/japanese_lattice_populator.h"
#include "mecari/lexicon/japanese_dictionary_tag.h"
#include "mecari/path_constraint.h"
#include "mecari/pitch_accent/accent_label.h"
#include "mecari/semiotic/japanese_semiotic_type.h"
#include "mecari/span.h"
#include "mecari/special_prons.h"
#include "subako_nlp/unicode/utf8_decode.h"

namespace mecari {

// Matches and/or populates lattice from the annotations provided
// via an AnnotatedSentence.
template <typename LatticeT>
class JapaneseAnnotationPopulator {
 public:
  using NodeT = typename LatticeT::value_type;
  using FuzzyMatchAlignments = std::vector<std::pair<std::size_t, std::size_t>>;

  explicit JapaneseAnnotationPopulator(
      JapaneseLatticePopulator<LatticeT>* lattice_populator,
      const AnnotatedSentence* annotation, LatticeT* lattice,
      TextDictionary* unknown_tokens, AnalyzerDiagnostics* diagnostics)
      : lattice_populator_(lattice_populator),
        annotation_(annotation),
        lattice_(lattice),
        unknown_tokens_(unknown_tokens),
        diagnostics_(diagnostics) {}
  JapaneseAnnotationPopulator(JapaneseAnnotationPopulator&&) noexcept = default;

  absl::Status Populate(bool copy_text = false) {
    RET_CHECK(lattice_ != nullptr);
    RET_CHECK(annotation_ != nullptr);

    // If the annotation has no constraints, use the fast path of simply
    // populating the lattice.
    if (!SentenceHasConstraint(*annotation_)) {
      ABSL_RETURN_IF_ERROR(lattice_->SetText(annotation_->tokens(0).surface(),
                                             copy_text, diagnostics_));
      ABSL_RETURN_IF_ERROR(lattice_populator_->PopulateNodes());
    } else {
      ABSL_RETURN_IF_ERROR(lattice_->SetText(Detokenize(*annotation_),
                                             /*copy_text=*/true, diagnostics_));
      ABSL_RETURN_IF_ERROR(CalculateTokenSpans());
      ABSL_RETURN_IF_ERROR(PopulateBoundaryConstraints());
      ABSL_RETURN_IF_ERROR(lattice_populator_->PopulateNodes());
      ABSL_RETURN_IF_ERROR(MatchOrInsertFromAnnotation());
      lattice_->set_sentence_path_constraint(
          SentencePathConstraint(*annotation_, std::move(spans_)));
    }
    ABSL_RETURN_IF_ERROR(lattice_populator_->PostProcess());
    return lattice_populator_->MakeTraversable();
  }

  LatticeT* mutable_lattice() { return lattice_; }
  const std::vector<Span>& token_spans() { return spans_; }

  // Populates boundary constraints from `annotation` to `lattice`.
  absl::Status PopulateBoundaryConstraints() const {
    for (std::size_t i = 0; i < annotation_->tokens_size(); ++i) {
      const auto& token = annotation_->tokens(i);
      const auto& span = spans_[i];
      lattice_->SetBoundaryConstraint(span.begin_ws, LatticeT::BOUNDARY_SPLIT);
      lattice_->SetBoundaryConstraint(span.end, LatticeT::BOUNDARY_SPLIT);

      // Handles this token as one unique token. Intra boundary is
      // not allowed.
      if (token.token_type() == Token::TOKEN) {
        for (int n = span.begin_ws + 1; n < span.end; ++n)
          lattice_->SetBoundaryConstraint(n, LatticeT::BOUNDARY_JOIN);
      }
    }
    return absl::OkStatus();
  }

  absl::Status MatchOrInsertFromAnnotation() const {
    for (int i = 0; i < annotation_->tokens_size(); ++i) {
      const Token& token = annotation_->tokens(i);
      if (!TokenHasConstraint(token)) continue;
      const Span& span = spans_[i];

      if (!token.semiotic_types().empty()) {
        absl::flat_hash_set<JapaneseSemioticType> semiotic_types;
        semiotic_types.reserve(token.semiotic_types().size());
        for (const auto& st : token.semiotic_types()) {
          ABSL_ASSIGN_OR_RETURN(auto node_semiotic_type,
                                JapaneseTokenToNodeSemioticType(st));
          semiotic_types.insert(node_semiotic_type);
        }
        if (token.token_type() == Token::COMPOUND) {
          return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
                 << "Token cannot be both COMPOUND and have semiotic "
                    "constraints: "
                 << google::protobuf::Utf8Format(token);
        }
        ABSL_RETURN_IF_ERROR(AddSemioticConstraint(semiotic_types, span));
      } else if (token.token_type() == Token::COMPOUND) {
        ABSL_RETURN_IF_ERROR(MaybeInsertCompoundNode(span, token));
      } else if (token.token_type() == Token::COMPOUND_PREFER_TAGS) {
        ABSL_RETURN_IF_ERROR(MatchCompoundPreferTags(span, token));
      } else if (token.token_type() == Token::TOKEN) {
        ABSL_RETURN_IF_ERROR(MaybeInsertConstraintNode(span, token));
      } else if (token.token_type() == Token::LITERAL) {
        ABSL_RETURN_IF_ERROR(MaybeInsertLiteralNode(span, token));
      } else if (token.token_type() == Token::PASSTHROUGH) {
        ABSL_RETURN_IF_ERROR(InsertPasshtroughNode(span, token));
      }
    }

    // Finally, mark nodes that violate the boundary constraints as INVALID.
    lattice_->RemoveNodesWithInvalidBoundary();

    return absl::OkStatus();
  }

  //=== The methods below are visible for testing.

  // Finds a matching node at the given `span` with the highest fuzzy match
  // score. When there are no matching nodes at the given span, inserts one
  // instead. Returns true if a new node has been inserted.
  absl::Status MaybeInsertConstraintNode(Span span, const Token& token) const {
    NodeT* oracle_node = nullptr;
    const bool has_accent = TokenHasAccent(token);
    std::string pron = ConcatTokenProns(token);
    if (pron.empty()) pron = std::string(kUnkPron);

    FuzzyMatchAlignments matched_alignments;

    FuzzyTokenToNodeAligner fuzzy_token_to_node_aligner(
        lattice_->mutable_allocator(), token);

    bool node_exists_in_span = false;
    if (pron == kUnkPron) {
      for (auto* node : lattice_->begin_nodes(span.begin_ws)) {
        if (node->end() == span.end) {
          oracle_node = node;
          node_exists_in_span = true;
          break;
        }
      }
    } else {
      // For all nodes consistent with the oracle pronunciation and accents,
      // find one with the highest fuzzy match score.
      int best_oracle_score = 0;
      for (auto* node : lattice_->begin_nodes(span.begin_ws)) {
        if (node->end() != span.end) continue;
        node_exists_in_span = true;
        node->add_attribute(NodeT::INVALID_NODE);
        matched_alignments.clear();
        // Note: Order of the arguments to `FuzzyMatchPron` is important
        // for the correct alignments.
        const int score =
            FuzzyMatchPron(pron, node->concat_pron(),
                           has_accent ? &matched_alignments : nullptr);
        // If we find a better score, populate the node with oracle accents.
        // Where alignments are available, ensure that the within-token pitch
        // accents are consistent with the subnode boundaries.
        if (score > best_oracle_score &&
            (matched_alignments.empty() ||
             fuzzy_token_to_node_aligner.PopulateMatchedAccent(
                 0, 0, matched_alignments, node))) {
          oracle_node = node;
          best_oracle_score = score;
        }
      }
      if (oracle_node) oracle_node->remove_attribute(NodeT::INVALID_NODE);
    }

    if (oracle_node == nullptr) {
      oracle_node = lattice_->Insert(span);
      oracle_node->add_attribute(NodeT::UNK_NODE);
      oracle_node->add_attribute(NodeT::ANNOTATION_INSERTED);
      if (!node_exists_in_span)
        oracle_node->add_attribute(NodeT::COMPOUND_NODE);
      if (pron == kUnkPron) {
        ABSL_RETURN_IF_ERROR(PopulateOovPron(oracle_node));
      } else {
        ABSL_RETURN_IF_ERROR(PopulateNodeFromToken(token, oracle_node));
      }

      if (unknown_tokens_ != nullptr && pron != kUnkPron) {
        auto* unk_token = unknown_tokens_->add_entries();
        unk_token->set_surface(oracle_node->surface());
        unk_token->mutable_pron_parts()->CopyFrom(token.pron_parts());
        unk_token->set_summary("constraint_dummy");
      }
    } else if (pron != kUnkPron) {
      oracle_node->add_attribute(NodeT::ANNOTATION_MATCH);
    }

    return absl::OkStatus();
  }

  // Given the pron constraint for the `span`.
  // keeps the nodes that match the constraint.
  // If no nodes are found, insert the compound as one word just in case.
  absl::Status MaybeInsertCompoundNode(Span span, const Token& token) const {
    std::string pron = ConcatTokenProns(token);
    if (pron.empty()) pron = std::string(kUnkPron);
    const bool token_has_accent = TokenHasAccent(token);

    // All nodes in the span become INVALID_NODE first.
    for (int index = span.begin_ws; index < span.end; ++index) {
      for (auto* node : lattice_->begin_nodes(index)) {
        if (node->end() <= span.end) node->add_attribute(NodeT::INVALID_NODE);
      }
    }

    // Maps the byte index of the concatenated Token pron
    // to the part index and byte index of the pron within that part.
    std::vector<TokenPronPosition> pron_to_position;
    pron_to_position.reserve(pron.size());
    for (std::size_t part_i = 0; part_i < token.pron_parts().size(); ++part_i) {
      const auto& pron = token.pron_parts(part_i).pron();
      for (std::size_t pron_i = 0; pron_i < pron.size(); ++pron_i) {
        pron_to_position.push_back(TokenPronPosition{part_i, pron_i});
      }
    }
    FuzzyTokenToNodeAligner fuzzy_token_to_node_aligner(
        lattice_->mutable_allocator(), token);
    FuzzyMatchAlignments matched_alignments;

    const int size = span.size_ws();
    bool has_constraint = false;

    CompoundNodeMatcherState state;
    auto& enodes = state.enodes;
    enodes.resize(size + 1);
    enodes[0].emplace(nullptr, 0);

    auto node_len = [](const NodeT* node) {
      return node->end() - node->begin();
    };

    auto can_connect = [lattice = lattice_, &has_constraint](
                           const NodeT* lnode, const NodeT* rnode) {
      if (lnode == nullptr || lattice->has_edge(lnode, rnode)) {
        has_constraint = true;
        return true;
      }
      return false;
    };

    const auto match_wildcard = [](bool is_wildcard,
                                   int* pron_consumed) -> bool {
      if (is_wildcard) {
        *pron_consumed = 1;
        return true;
      }
      return false;
    };
    const auto match_any_sil = [](bool is_any_sil, bool prev_any_sil,
                                  NodeT* node, int* pron_consumed) -> bool {
      if ((prev_any_sil || is_any_sil) && IsSilNode(node)) {
        *pron_consumed = is_any_sil ? kAnySil.size() : 0;
        return true;
      }
      return false;
    };
    const auto match_empty_pron = [](absl::string_view suffix, NodeT* node,
                                     int& pron_consumed) -> bool {
      if (node->prons_eq(kEmptyPron) || node->prons_eq(kUnkPron)) {
        pron_consumed =
            absl::StartsWith(suffix, kEmptyPron) ? kEmptyPron.size() : 0;
        return true;
      }
      return false;
    };

    const absl::string_view pron_view = pron;
    if (pron == kUnkPron) {
      // Check whether there is at least one valid path in the span.
      for (int index = 0; index < size; ++index) {
        for (const auto& ln : enodes[index]) {
          for (NodeT* rnode : lattice_->begin_nodes(span.begin_ws + index)) {
            NodeT* lnode = ln.first;
            if (rnode->end() > span.end || !can_connect(lnode, rnode)) continue;
            const int enode_index = index + node_len(rnode);
            state.AddMatch(1, 1, enode_index, lnode, rnode);
          }
        }
      }
    } else {
      // Nodes with the highest fuzzy match score for each span.
      using PronEndAndNodeEnd = std::pair</*pron_end*/ int, /*node_end*/ int>;
      struct ScoreAndNodes {
        int score = 0;
        std::vector<NodeT*> nodes;
      };
      absl::flat_hash_map<PronEndAndNodeEnd, ScoreAndNodes> best_nodes;

      // Follow the pron constraint.
      for (int index = 0; index < size; ++index) {
        for (const auto& ln : enodes[index]) {
          NodeT* lnode = ln.first;
          const auto pron_offset = ln.second;
          const auto suffix = pron_view.substr(pron_offset);
          const bool is_wildcard = absl::StartsWith(suffix, kUnkPron);
          const bool is_any_sil = IsAnySilPrefix(suffix);
          const bool prev_any_sil =
              !is_any_sil && PrecededByAnySil(pron_view, pron_offset);
          for (auto* rnode : lattice_->begin_nodes(span.begin_ws + index)) {
            if (rnode->end() > span.end || rnode->subnodes.empty() ||
                !can_connect(lnode, rnode)) {
              continue;
            }
            // Finds the *prefix* match here.
            matched_alignments.clear();
            const int node_end = index + node_len(rnode);
            int pron_consumed = 0;
            int fuzzy_match_score = 0;
            if (match_wildcard(is_wildcard, &pron_consumed) ||
                // Match consecutive silences for any-sil.
                (match_any_sil(is_any_sil, prev_any_sil, rnode,
                               &pron_consumed)) ||
                // Match rnode as prefix of the suffix:
                ((fuzzy_match_score = FuzzyMatchPronPrefix(
                      suffix, rnode->concat_pron(), &pron_consumed,
                      token_has_accent ? &matched_alignments : nullptr)) > 0 &&
                 (matched_alignments.empty() ||
                  (
                      // Performance optimization: Avoid validating accent
                      // boundaries if we're going to skip the node anyway.
                      (best_nodes[{node_end, pron_offset + pron_consumed}]
                           .score <= fuzzy_match_score) &&
                      (!(node_end == size &&
                         pron_offset + pron_consumed != pron.size())) &&
                      fuzzy_token_to_node_aligner.CanPopulateMatchedAccent(
                          pron_to_position[pron_offset].part_index,
                          pron_to_position[pron_offset].part_pron_index,
                          matched_alignments, rnode)))) ||
                // Match nodes with empty prons implicitly or via explicit ∅.
                //
                // For any-sil tokens, never match empty prons.
                (!(is_any_sil || prev_any_sil) &&
                 match_empty_pron(suffix, rnode, pron_consumed))) {
              const int pron_end = pron_offset + pron_consumed;
              if (node_end == size && pron_end != pron.size()) continue;

              // If there are multiple fuzzy pron matches for the same token
              // pron and surface, only allow the ones with the highest  score.
              auto& best_nodes_in_span = best_nodes[{node_end, pron_end}];
              if (best_nodes_in_span.score > fuzzy_match_score) continue;
              if (best_nodes_in_span.score < fuzzy_match_score) {
                best_nodes_in_span.score = fuzzy_match_score;
                best_nodes_in_span.nodes.clear();
              }
              best_nodes_in_span.nodes.push_back(rnode);
            }
          }
          for (const auto& it : best_nodes) {
            const int node_end = it.first.first;
            const int pron_end = it.first.second;
            for (NodeT* rnode : it.second.nodes) {
              state.AddMatch(pron_offset, pron_end, node_end, lnode, rnode);
            }
          }
          best_nodes.clear();
        }
      }
    }

    if (enodes[size].empty()) {
      const bool has_node = lattice_->HasNode(span.begin_ws, span.end);
      NodeT* node = lattice_->Insert(span);
      if (pron == kUnkPron) {
        ABSL_RETURN_IF_ERROR(PopulateOovPron(node));
      } else {
        ABSL_RETURN_IF_ERROR(PopulateNodeFromToken(token, node));
      }
      node->add_attribute(NodeT::UNK_NODE);
      node->add_attribute(NodeT::PARTIAL_NODE);
      node->add_attribute(NodeT::ANNOTATION_INSERTED);
      if (!has_node) node->add_attribute(NodeT::COMPOUND_NODE);
      if (unknown_tokens_ != nullptr) {
        auto* unk_token = unknown_tokens_->add_entries();
        unk_token->set_surface(node->surface());
        unk_token->mutable_pron_parts()->CopyFrom(token.pron_parts());
        unk_token->set_summary(has_constraint
                                   ? "compound_dummy:invalid_constraint"
                                   : "compound_dummy:pron_mismatch");
      }
    } else {
      // Right-to-left backtrack.
      absl::flat_hash_set<NodeAndPronEnd> visited;
      std::vector<NodeAndPronEnd> stack;
      for (const NodeAndPronEnd& enode : enodes[size]) stack.push_back(enode);

      while (!stack.empty()) {
        const NodeAndPronEnd node_and_pron_end = stack.back();
        stack.pop_back();
        if (!visited.insert(node_and_pron_end).second) continue;
        NodeT* node = node_and_pron_end.first;
        int pron_end = node_and_pron_end.second;
        // The first enode is a begin marker, a NULL node.
        if (node == nullptr) continue;

        node->remove_attribute(NodeT::PARTIALLY_ALIGNED_NODE);
        node->remove_attribute(NodeT::INVALID_NODE);

        const auto& prev_nodes = state.prev_nodes.at(node_and_pron_end);
        if (prev_nodes.empty())
          return absl::InternalError("Empty prev_nodes during backtracking");
        const std::size_t pron_begin = prev_nodes.begin()->second;

        // Token pron substring corresponding to this node.
        const absl::string_view pron_prefix = pron_view.substr(0, pron_end);
        const absl::string_view pron_substr = pron_prefix.substr(pron_begin);
        if (absl::EndsWith(pron_substr, kUnkPron)) {
          node->add_attribute(NodeT::PARTIAL_NODE);
          node->add_attribute(NodeT::LITERAL_NODE);
          // We do not add ANNOTATION_MATCH here as we shouldn't treat it as
          // such downstream.
        } else {
          node->add_attribute(NodeT::ANNOTATION_MATCH);
          if (IsSilNode(node) && absl::EndsWith(pron_prefix, kAnySil)) {
            node->add_attribute(NodeT::ANY_SIL_NODE);
          } else if (node->prons_eq(kUnkPron) &&
                     absl::c_all_of(
                         prev_nodes, [pron_end, pron_view](
                                         const NodeAndPronEnd& prev_node) {
                           const absl::string_view consumed = pron_view.substr(
                               prev_node.second, pron_end - prev_node.second);
                           return consumed.empty() || consumed == kEmptyPron;
                         })) {
            node->set_pron(kEmptyPron);
          } else if (token_has_accent && !node->prons_eq(kEmptyPron) &&
                     !node->prons_eq(kUnkPron)) {
            // This was a fuzzy match, populate accents if necessary.
            matched_alignments.clear();
            if (FuzzyMatchPron(pron_substr, node->concat_pron(),
                               &matched_alignments) == 0)
              return absl::StatusBuilder(absl::StatusCode::kInternal)
                     << "Fuzzy match pron failed during backtracking: "
                     << google::protobuf::Utf8Format(token);
            const auto token_pos = pron_to_position.at(pron_begin);
            if (!fuzzy_token_to_node_aligner.PopulateMatchedAccent(
                    token_pos.part_index, token_pos.part_pron_index,
                    matched_alignments, node))
              return absl::InternalError(
                  "Accent alignment failed during backtracking");
          }
        }

        // Add previous nodes.
        for (const auto& prev : prev_nodes) {
          stack.push_back(prev);
        }
      }
    }

    return absl::OkStatus();
  }

  // Marks nodes that do not match any given tags as INVALID,
  // as long as it does not make the lattice non-traversable.
  absl::Status MatchCompoundPreferTags(Span span, const Token& token) const {
    if (!token.pron_parts().empty() && (token.pron_parts_size() != 1 ||
                                        token.pron_parts(0).pron() != kUnkPron))
      return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
             << "COMPOUND_PREFER_TAGS token must not have a pronunciation: "
             << google::protobuf::Utf8Format(token);
    if (token.tags().empty())
      return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
             << "COMPOUND_PREFER_TAGS token must have at least one tag: "
             << google::protobuf::Utf8Format(token);

    JapaneseDictionaryTagMaskType tag_mask = 0;
    for (const auto& proto_tag : token.tags()) {
      ABSL_ASSIGN_OR_RETURN(const auto tag,
                            JapaneseDictionaryTagFromProto(proto_tag));
      tag_mask |= static_cast<JapaneseDictionaryTagMaskType>(tag);
    }

    // For now, we only check the other nodes in the same span.
    // This is enough because we currently only use tags for verbatim and emoji.
    absl::flat_hash_set<std::uint32_t> matching_end_indices;
    for (std::uint32_t index = span.begin_ws; index < span.end; ++index) {
      matching_end_indices.clear();
      for (auto* node : lattice_->begin_nodes(index)) {
        if (node->has_any_tag(tag_mask))
          matching_end_indices.insert(node->end());
      }
      for (auto* node : lattice_->begin_nodes(index)) {
        if (!matching_end_indices.contains(node->end())) continue;
        if (!node->has_any_tag(tag_mask))
          node->add_attribute(NodeT::INVALID_NODE);
      }
    }

    return absl::OkStatus();
  }

  absl::Status MaybeInsertLiteralNode(Span span, const Token& token) const {
    bool found = false;
    for (auto& node : lattice_->each_begin_node_in(span.begin_ws, span.end)) {
      if (node.end() > span.end) continue;
      if (node.end() == span.end) found = true;
      node.add_attribute(NodeT::PARTIAL_NODE);
      node.add_attribute(NodeT::LITERAL_NODE);
    }
    if (!found) {
      // It's possible that no nodes exists, e.g. when the LITERAL tokens are
      // over-segmented (e.g. 1,000 as 3 literal tokens).
      NodeT* unk_node = lattice_->Insert(span);
      unk_node->add_attribute(NodeT::UNK_NODE | NodeT::PARTIAL_NODE |
                              NodeT::LITERAL_NODE | NodeT::ANNOTATION_INSERTED);
      for (const auto& part : token.pron_parts()) {
        unk_node->add_pron(part.pron());
      }
    }

    return absl::OkStatus();
  }

  absl::Status InsertPasshtroughNode(Span span, const Token& token) const {
    for (auto& node : lattice_->each_begin_node_in(span.begin_ws, span.end)) {
      if (node.end() <= span.end) node.add_attribute(NodeT::INVALID_NODE);
    }
    NodeT* unk_node = lattice_->Insert(span);
    unk_node->add_attribute(NodeT::PASSTHROUGH_NODE | NodeT::PARTIAL_NODE |
                            NodeT::LITERAL_NODE | NodeT::UNK_NODE);
    if (token.pron_parts().empty()) {
      unk_node->add_pron(kEmptyPron);
    } else {
      for (const auto& part : token.pron_parts()) {
        unk_node->add_pron(part.pron());
      }
    }
    return absl::OkStatus();
  }

  // Marks all the nodes at the given span that do not have
  // any of the given semiotic types as invalid.
  absl::Status AddSemioticConstraint(
      const absl::flat_hash_set<JapaneseSemioticType>& semiotic_types,
      Span span) const {
    bool found = false;
    for (auto* node : lattice_->begin_nodes(span.begin_ws)) {
      if (node->end() != span.end ||
          !semiotic_types.contains(node->semiotic_type)) {
        node->add_attribute(NodeT::INVALID_NODE);
      } else {
        found = true;
        node->add_attribute(NodeT::ANNOTATION_MATCH);
      }
    }
    if (!found) {
      return absl::StatusBuilder(absl::StatusCode::kUnknown)
             << "No nodes satisfy the given semiotic constraints at ["
             << span.begin_ws << ", " << span.end
             << "), semiotic type constraints: "
             << absl::StrJoin(semiotic_types, ", ", absl::StreamFormatter());
    }
    return absl::OkStatus();
  }

  // Populates the `spans_` vector with a Span for each Token.
  absl::Status CalculateTokenSpans() {
    using ::subako_nlp::Utf8StrLen;

    Span span;
    spans_.reserve(annotation_->tokens_size());
    for (const auto& token : annotation_->tokens()) {
      RET_CHECK(!token.surface().empty())
          << google::protobuf::Utf8Format(token) << "\n"
          << google::protobuf::Utf8Format(*annotation_);
      span.begin_ws = span.begin;
      if (token.has_preceding_space()) ++span.begin;
      ABSL_ASSIGN_OR_RETURN(const size_t token_surface_len,
                            Utf8StrLen(token.surface()));
      span.end = span.begin + token_surface_len;
      spans_.push_back(span);
      span.begin = span.end;
    }
    RET_CHECK_EQ(span.begin, lattice_->size());
    return absl::OkStatus();
  }

 private:
  // Fuzzy match a pronunciation prefix.
  //
  // Returns a similarity score, or 0 if there is no match.
  // Similarity score is higher when the match is closer to the exact match.
  // If non-null, `matched_alignments` are populated by byte-level
  // span alignments.
  int FuzzyMatchPronPrefix(absl::string_view pron, absl::string_view prefix,
                           int* consumed,
                           FuzzyMatchAlignments* matched_alignments) const {
    return FuzzyPronStartsWith(pron, prefix, consumed, matched_alignments);
  }

  int FuzzyMatchPron(absl::string_view a, absl::string_view b,
                     FuzzyMatchAlignments* matched_alignments) const {
    int consumed = 0;
    const int result =
        FuzzyMatchPronPrefix(a, b, &consumed, matched_alignments);
    if (consumed == a.size()) return result;
    return 0;
  }

  absl::Status PopulateNodeFromToken(const Token& token, NodeT* node) const {
    node->subnodes.resize(token.pron_parts_size());
    for (int i = 0; i < token.pron_parts_size(); ++i) {
      const auto& pron_part = token.pron_parts(i);
      auto& subnode = node->subnodes[i];
      ABSL_ASSIGN_OR_RETURN(
          const absl::string_view pron,
          lattice_->mutable_allocator()->AllocateString(pron_part.pron()));
      subnode.set_pron(pron);
      subnode.set_lex_accent_type(
          absl::MakeConstSpan(pron_part.lex_accent_type()));
      if (pron_part.has_accent()) {
        if constexpr (std::is_base_of_v<JapaneseSubNodeAccentLabelData,
                                        typename NodeT::value_type>) {
          if (subnode.accent_label == nullptr)
            subnode.accent_label =
                lattice_->mutable_allocator()->template New<AccentLabel>();
        }
        subnode.set_oracle_accent(pron_part.accent().begin_group(),
                                  pron_part.accent().type());
      }
    }
    return absl::OkStatus();
  }

  using NodeAndPronEnd = std::pair<NodeT*, /*pron_end*/ int>;

  struct CompoundNodeMatcherState {
    // Vector indices are lattice positions.
    // Elements are pairs of a pron offset and a node.
    std::vector<absl::flat_hash_set<NodeAndPronEnd>> enodes;

    // Value is the set of valid left pron offsets for a node.
    absl::flat_hash_map<NodeAndPronEnd, absl::flat_hash_set<NodeAndPronEnd>>
        prev_nodes;

    void AddMatch(int pron_begin, int pron_end, int enode_index, NodeT* lnode,
                  NodeT* rnode) {
      rnode->add_attribute(NodeT::PARTIALLY_ALIGNED_NODE);
      enodes[enode_index].insert({rnode, pron_end});
      prev_nodes[{rnode, pron_end}].insert({lnode, pron_begin});
    }
  };

  static bool PrecededByAnySil(absl::string_view str, int offset) {
    return offset >= kAnySil.size() &&
           IsAnySilPrefix(str.substr(offset - kAnySil.size()));
  }

  struct TokenPronPosition {
    std::size_t part_index;       // index into Token.pron_parts
    std::size_t part_pron_index;  // index into Token.pron_parts.pron
  };

  static bool TokenHasAccent(const Token& token) {
    return !token.pron_parts().empty() &&
           absl::c_any_of(token.pron_parts(), [](const Token::PronPart& part) {
             return part.has_accent();
           });
  }

  static std::string ConcatTokenProns(const Token& token) {
    std::size_t len = 0;
    for (const auto& part : token.pron_parts()) len += part.pron().size();
    std::string result;
    result.reserve(len);
    for (const auto& part : token.pron_parts()) result.append(part.pron());
    return result;
  }

  absl::Status PopulateOovPron(NodeT* node) const {
    return lattice_populator_->PopulateOovPron(node);
  }

  JapaneseLatticePopulator<LatticeT>* lattice_populator_;
  const AnnotatedSentence* annotation_;
  LatticeT* lattice_;
  TextDictionary* unknown_tokens_ = nullptr;
  AnalyzerDiagnostics* diagnostics_ = nullptr;

  // Spans corresponding to annotation_->tokens().
  std::vector<Span> spans_;
};

}  // namespace mecari

#endif  // MECARI_JAPANESE_ANNOTATION_POPULATOR_H_
