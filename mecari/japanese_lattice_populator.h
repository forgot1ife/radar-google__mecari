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

#ifndef MECARI_JAPANESE_LATTICE_POPULATOR_H_
#define MECARI_JAPANESE_LATTICE_POPULATOR_H_

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/flat_hash_set.h"
#include "absl/status/status.h"
#include "absl/status/status_builder.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/string_view.h"
#include "absl/types/span.h"
#include "gloop/util/gtl/unique_array.h"
#include "mecari/analyzer_diagnostics.h"
#include "mecari/char_category/char_category.h"
#include "mecari/char_category/japanese_char_categories.h"
#include "mecari/counter_suffix/japanese_apply_number_suffix.h"
#include "mecari/foreign_script/japanese_transliterator.h"
#include "mecari/japanese_lattice_populator_resources.h"
#include "mecari/japanese_util.h"
#include "mecari/lexicon/japanese_lexicon.h"
#include "mecari/lexicon/japanese_pronunciation_list_data.h"
#include "mecari/mecab_mozc/japanese_node_mecab.h"
#include "mecari/mecab_mozc/mecab_context_info.h"
#include "mecari/pron_type.h"
#include "mecari/semiotic/japanese_ascii_verbalization.h"
#include "mecari/semiotic/japanese_numeric_spans.h"
#include "mecari/semiotic/japanese_populate_base_prefixed_digits.h"
#include "mecari/semiotic/japanese_populate_dates.h"
#include "mecari/semiotic/japanese_populate_fractions.h"
#include "mecari/semiotic/japanese_populate_money.h"
#include "mecari/semiotic/japanese_populate_numbers.h"
#include "mecari/semiotic/japanese_populate_ratios.h"
#include "mecari/semiotic/japanese_populate_times.h"
#include "mecari/semiotic/japanese_semiotic_populator.h"
#include "mecari/semiotic/url_matcher.h"
#include "mecari/span.h"
#include "mecari/special_prons.h"
#include "mecari/text.h"
#include "mecari/util.h"
#include "subako_nlp/text_matchers/text_matchers.h"
#include "subako_nlp/unicode/utf8_fold_case.h"
#include "subako_nlp/unicode/utf8_normalize.h"
#include "unicode/uchar.h"
#include "unicode/uscript.h"
#include "unicode/utypes.h"

namespace mecari {

// Whether the given surface is considered for populating an LSEQ node.
bool IsJapaneseLseqCandidate(absl::string_view surface);

// Prohibits splits that result in a word starting with "ーゃゅょ" etc.
bool IsJapaneseKanaBoundaryAllowed(char32_t cp1, char32_t cp2);

// Whether a node can be split between the given code points.
bool IsJapaneseLatticeBoundaryAllowed(char32_t cp1, char32_t cp2);

bool ShouldAttemptTransliteration(const JapaneseCharacterCategories& categories,
                                  size_t begin, size_t end);

namespace japanese_lattice_populator_internal {

bool IsLatticeBoundaryAllowed(char32_t cp1, char32_t cp2, UScriptCode script1,
                              UScriptCode script2, std::int8_t cat1,
                              std::int8_t cat2);

// Matches unknown (OOV) nodes.
subako_nlp::text_matchers::MatchResult MatchUnknown(const Text& text, int from);

}  // namespace japanese_lattice_populator_internal

// Returns the unknown (OOVs) surface starting from `from`.
// Returns empty string if no unknown word candidates exist from `from`.
inline absl::string_view FindOovSpan(const Text& text, int from = 0) {
  const auto match =
      japanese_lattice_populator_internal::MatchUnknown(text, from);
  if (match.ok()) {
    return text.utf8_slice(from, match.pos);
  } else {
    return "";
  }
}

// Populate a Japanese lattice. Thread-compatible.
template <typename LatticeT>
class JapaneseLatticePopulator {
 public:
  using NodeT = typename LatticeT::value_type;

  // `lattice` must not be nullptr.
  // If any of the other arguments except `diagnostics` are nullptr,
  // only `IsValidNode` can be called.
  JapaneseLatticePopulator(JapaneseLatticePopulatorResources resources,
                           LatticeT* lattice,
                           AnalyzerDiagnostics* diagnostics = nullptr)
      : resources_(resources),
        lattice_(lattice),
        diagnostics_(diagnostics),
        semiotic_populator_(lattice, resources.pron_type) {}
  JapaneseLatticePopulator(JapaneseLatticePopulator&&) noexcept = default;
  JapaneseLatticePopulator& operator=(JapaneseLatticePopulator&&) noexcept =
      default;

  // Populates nodes. lattice->SetText() must be called in advance.
  absl::Status PopulateNodes() {
    PopulateValidBoundaries();
    ABSL_RETURN_IF_ERROR(PopulateDictionaryMatches());
    ABSL_RETURN_IF_ERROR(PopulateAfterDictionary());
    ABSL_RETURN_IF_ERROR(PopulateUnknownNodes());
    ABSL_RETURN_IF_ERROR(PopulateFallback());
    return PopulateFinal();
  }

  // Call this method to apply final constraints once all the nodes have been
  // populated, including nodes populated outside this class.
  //
  // This method removes invalid geminate edges from the lattice,
  // e.g. ..っ -> あ...
  absl::Status PostProcess() { return RemoveInvalidGeminateEdges(); }

  // For Kana surfaces, derives the pron for Kana.
  absl::Status PopulateOovPron(NodeT* node) {
    if (japanese_util::IsKana(node->surface())) {
      ABSL_ASSIGN_OR_RETURN(
          const absl::string_view pron,
          lattice_->mutable_allocator()->AllocateString(
              japanese_util::KanaToHiraganaReading(node->surface())));
      node->set_pron(pron);
      return absl::OkStatus();
    }

    if (!ShouldAttemptTransliteration(lattice_->text_analysis().char_categories,
                                      node->begin(), node->end())) {
      node->set_pron(kUnkPron);
      return absl::OkStatus();
    }

    const bool transliterated =
        resources_.japanese_transliterator != nullptr &&
        resources_.japanese_transliterator
            ->Transliterate(lattice_, node, diagnostics_)
            .ok();
    ABSL_ASSIGN_OR_RETURN(bool lseq_populated, PopulateLseq(node));
    if (!transliterated && !lseq_populated) node->set_pron(kUnkPron);
    return absl::OkStatus();
  }

  // Return true when the substring at `span` can be added to
  // the lattice. E.g. we want to suppress the ASCII token "his" in "this".
  bool IsValidNode(Span span) const {
    return valid_boundaries_[span.begin_ws] && valid_boundaries_[span.end];
  }

  // Returns the end position of unknown node.
  // Returns -1 if no token needs to be inserted.
  static Span FindUnknownNode(const LatticeT& lattice, int begin_pos) {
    Span result;
    const int size = lattice.text().size();
    for (int i = begin_pos; i < size; ++i) {
      const auto match =
          japanese_lattice_populator_internal::MatchUnknown(lattice.text(), i);
      if (match.ok()) {
        result.begin = i;
        result.end = match.pos;
        result.begin_ws = lattice.FindLastPrecedingSpace(result.begin);
        return result;
      }
    }
    return result;
  }

  // Visible for testing.
  void PopulateValidBoundaries() {
    const auto& text = lattice_->text();
    if (text.empty()) return;
    valid_boundaries_ = gtl::MakeUniqueArrayForOverwrite<bool>(text.size() + 1);
    valid_boundaries_[0] = true;
    UErrorCode err = UErrorCode::U_ZERO_ERROR;
    char32_t prev_cp = text.code_point(0);
    UScriptCode prev_script = uscript_getScript(prev_cp, &err);
    std::uint8_t prev_cat = u_charType(prev_cp);
    for (std::size_t i = 1, n = text.size(); i < n; ++i) {
      const char32_t cp = text.code_point(i);
      const UScriptCode script = uscript_getScript(cp, &err);
      const std::uint8_t cat = u_charType(cp);

      // We intentionally do not constrain on BOUNDARY_JOIN.
      //
      // During training, BOUNDARY_JOIN-violating nodes must be populated
      // so that the model learns not to pick them at inference time.
      //
      // At inference time, these nodes must be populated as they may affect
      // feature generation, e.g. the "longest preceding node surface" feature.
      valid_boundaries_[i] =
          lattice_->GetBoundaryConstraint(i) == LatticeT::BOUNDARY_SPLIT ||
          IsValidBoundary(prev_cp, cp, prev_script, script, prev_cat, cat);
      prev_cp = cp;
      prev_script = script;
      prev_cat = cat;
    }
    valid_boundaries_[text.size()] = true;
  }

  // Visible for testing.
  // Attempt to make the lattice traversable via PopulateUnknown.
  // Inserts single character and * nodes.
  absl::Status PopulateFallback() {
    while (true) {
      // We try to insert UNKs until finding all nodes are connected to
      // neighbors.
      bool inserted = false;

      for (int pos = 0; pos < lattice_->size();) {
        const bool has_right_node = !lattice_->begin_nodes(pos).empty();
        const bool has_left_node = !lattice_->end_nodes(pos).empty();
        const int begin = lattice_->SkipWhitespaces(pos);
        if (!has_left_node && has_right_node) {
          Span span = Span::Build(pos, pos, pos);
          // IsValidNode true if span.begin == 0, so this while loop must
          // finish.
          while (span.begin_ws > 0) {
            span.begin_ws = lattice_->FindLastPrecedingSpace(span.begin_ws - 1);
            span.begin = lattice_->SkipWhitespaces(span.begin_ws);
            if (span.size() > 0 && IsValidNode(span)) {
              ABSL_RETURN_IF_ERROR(PopulateUnknown(span));
              inserted = true;
              break;
            }
            if (span.begin_ws == pos) break;
          }
        } else if (has_left_node && !has_right_node) {
          Span span = Span::Build(pos, begin, begin + 1);
          // IsValidNode true if span.end == lattice_->size(), so this while
          // loop must finish.
          while (span.end <= lattice_->size()) {
            if (span.size() > 0 && IsValidNode(span)) {
              ABSL_RETURN_IF_ERROR(PopulateUnknown(span));
              inserted = true;
              break;
            }
            ++span.end;
          }
        }
        pos = begin + 1;
      }

      if (!inserted) break;
    }
    return absl::OkStatus();
  }

  // Last-resort attempt to make the lattice traversable.
  //
  // Traverses the lattice from left-to-right and gradually inserts
  // nodes in allowed positions.
  // Worst case: Inserts a single UNK node covering the entire input.
  //
  // This method is not called by any other methods in this class.
  // If you want to ensure the lattice is traversable, call it last (after
  // `PostProcess()`).
  absl::Status MakeTraversable() {
    // Whether the index is reachable in the left-to-right traversal.
    auto reachable_end = gtl::MakeUniqueArray<bool>(lattice_->size() + 1);
    reachable_end[0] = true;
    uint32_t prev_max_reachable_end = 0;
    uint32_t max_reachable_end = 0;
    while (true) {
      // Find furthest reachable node to the right.
      for (const NodeT& node :
           lattice_->each_begin_node_in(max_reachable_end, lattice_->size())) {
        if (node.begin() > max_reachable_end) break;
        if (reachable_end[node.begin()]) {
          reachable_end[node.end()] = true;
          max_reachable_end = std::max(max_reachable_end, node.end());
        }
      }
      if (max_reachable_end == lattice_->size()) break;
      Span span = Span::Build(max_reachable_end, max_reachable_end,
                              max_reachable_end + 1);

      // Expand the span to all the following whitespace;
      span.begin = lattice_->SkipWhitespaces(span.begin_ws);
      span.end = std::max(span.end, span.begin + 1);

      // Expand the span to the nearest valid and connected left boundary:
      while (
          !(valid_boundaries_[span.begin_ws] && reachable_end[span.begin_ws]) &&
          span.begin_ws > 0) {
        --span.begin_ws;
      }

      // Include leading whitespace:
      span.begin = lattice_->SkipWhitespaces(span.begin_ws);
      if (span.begin_ws != 0) {
        span.begin_ws = lattice_->FindLastPrecedingSpace(span.begin_ws);
      }
      span.end = std::max(span.end, span.begin + 1);

      // Expand the span to the nearest valid right boundary:
      while (!valid_boundaries_[span.end] && span.end < lattice_->size()) {
        ++span.end;
      }
      // Expand beyond trailing whitespace:
      if (span.end != lattice_->size()) {
        span.end = lattice_->SkipWhitespaces(span.end);
      }

      if (!IsValidNode(span)) {
        return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
               << "Failed to make the lattice traversable (expanded span is "
                  "invalid: "
               << span << ")";
      }

      NodeT* node = lattice_->Insert(span);
      ABSL_RETURN_IF_ERROR(PopulateOovPron(node));
      node->add_attribute(NodeT::UNK_NODE);
      max_reachable_end = span.end;
      reachable_end[max_reachable_end] = true;
      if (max_reachable_end == lattice_->size()) break;
      if (prev_max_reachable_end == max_reachable_end) {
        return absl::StatusBuilder(absl::StatusCode::kInternal)
               << "Failed to make the lattice traversable";
      }
      prev_max_reachable_end = max_reachable_end;
    }
    return absl::OkStatus();
  }

 private:
  // Whether a node can be inserted starting at `cp2`.
  bool IsValidBoundary(char32_t cp1, char32_t cp2, UScriptCode script1,
                       UScriptCode script2, std::int8_t cat1,
                       std::int8_t cat2) const {
    return japanese_lattice_populator_internal::IsLatticeBoundaryAllowed(
               cp1, cp2, script1, script2, cat1, cat2) &&
           IsJapaneseKanaBoundaryAllowed(cp1, cp2);
  }

  // Populates Japanese semiotic classes.
  absl::Status PopulateAfterDictionary() {
    const auto numeric_spans = FindNumericSpans(
        lattice_->text(), lattice_->text_analysis().char_categories,
        resources_.pron_type == PronType::kTenji
            ? KanjiNumbersMode::kPureSubMyriadOnly
            : KanjiNumbersMode::kAll);
    PopulateNumbers(numeric_spans, &semiotic_populator_);
    if (resources_.pron_type != PronType::kTenji) {
      PopulateFractions(numeric_spans, &semiotic_populator_);
      PopulateRatios(numeric_spans, &semiotic_populator_);
      PopulateBasePrefixedDigits(numeric_spans, &semiotic_populator_);
      PopulateTimes(resources_.time_zone_data, numeric_spans,
                    &semiotic_populator_);
      PopulateDates(numeric_spans, &semiotic_populator_);
      if (resources_.monetary_data != nullptr) {
        PopulateMoney(*resources_.monetary_data, numeric_spans,
                      &semiotic_populator_);
      }
    }
    PopulateIterationMark();
    return absl::OkStatus();
  }

  // 1. Cleans up nodes marked for deletion by the semiotic populators.
  // 2. Populates number counter suffix sandhi nodes.
  absl::Status PopulateFinal() {
    semiotic_populator_.Finish();

    if (resources_.suffix_word_verbalizer != nullptr) {
      std::vector<std::string> suffix_word_diagnostics;
      ABSL_RETURN_IF_ERROR(ApplyNumberSuffix(
          *resources_.suffix_word_verbalizer, resources_.pron_type, lattice_,
          diagnostics_ != nullptr ? &suffix_word_diagnostics : nullptr));
      if (!suffix_word_diagnostics.empty()) {
        diagnostics_->sections.push_back(
            AnalyzerDiagnostics::Section{"Number Counter Suffixes"});
        auto& section = diagnostics_->sections.back();
        for (auto& message : suffix_word_diagnostics)
          section.AddMessage(message);
      }
    }

    return absl::OkStatus();
  }

  // Populates all dictionary matches satisfying `IsValidNode`.
  absl::Status PopulateDictionaryMatches() {
    if (resources_.dictionary == nullptr) return absl::OkStatus();
    for (Span span; span.begin < lattice_->size(); ++span.begin) {
      if (SkipPrecedingSpaces(&span)) break;
      const auto prefix = lattice_->slice(span.begin, lattice_->size());
      for (auto [surface, values] : resources_.dictionary->PrefixSearch(prefix))
        PopulateDictionaryPrefixMatches(values, span, prefix, surface);
    }
    return absl::OkStatus();
  }

  // Populates OOV nodes (as matched by `FindUnknownNode`).
  absl::Status PopulateUnknownNodes() {
    for (Span cur; (cur = FindUnknownNode(*lattice_, cur.end)).found();) {
      const auto* longest_begin_node =
          lattice_->longest_begin_node(cur.begin_ws);
      if (longest_begin_node != nullptr) {
        if (longest_begin_node->end() >= cur.end) {
          cur.end = longest_begin_node->end();
          continue;
        }
        // If there is a possessive "'s", do not insert an OOV.
        if (longest_begin_node->end() + 2 == cur.end) {
          const auto* longest_next_node =
              lattice_->longest_begin_node(longest_begin_node->end());
          if (longest_next_node != nullptr &&
              longest_next_node->surface() == "'s") {
            cur.end = longest_next_node->end();
            continue;
          }
        }
      }

      // Do not insert unknown words for semiotic tokens.
      const NodeT* semiotic_node =
          lattice_->FindLongestSemioticNodeBeginAt(cur.begin_ws);
      if (semiotic_node != nullptr) {
        if (cur.end < semiotic_node->end()) cur.end = semiotic_node->end();
        continue;
      }
      if (lattice_->HasSemioticNodeEndAt(cur.end)) continue;

      // If there is a known word at the span begin, do not insert OOV.
      bool allow_oov = lattice_->begin_nodes(cur.begin_ws).empty();

      // Allow transliteration if this looks like a foreign word with a "'"
      // character.
      if (!allow_oov && u_hasBinaryProperty(lattice_->code_point(cur.begin),
                                            UCHAR_CASE_SENSITIVE)) {
        const absl::string_view surface = lattice_->slice(cur.begin, cur.end);
        const auto quote_pos = surface.find('\'');
        allow_oov = quote_pos != absl::string_view::npos &&
                    quote_pos != surface.size() - 1;
      }

      if (IsValidNode(cur))
        ABSL_RETURN_IF_ERROR(PopulateUnknown(cur, allow_oov));
    }
    return absl::OkStatus();
  }

  // Populates nodes for an out-of-vocabulary surface in the given span.
  absl::Status PopulateUnknown(Span span, bool allow_oov = true) {
    std::string transformed_buf;
    const auto find_and_insert_transformed =
        [this](Span cur, absl::string_view original,
               absl::string_view transformed) -> bool {
      if (original == transformed) return false;
      return IsValidNode(cur) && resources_.dictionary != nullptr &&
             PopulateDictionaryExactMatches(
                 (*resources_.dictionary)[transformed], cur);
    };

    // Try to look up case-folded word from dictionary.
    bool has_transformed = false;
    const absl::string_view prefix = lattice_->slice(span.begin, span.end);
    transformed_buf.clear();
    ABSL_RETURN_IF_ERROR(subako_nlp::Utf8FoldCase(prefix, transformed_buf));
    has_transformed =
        find_and_insert_transformed(span, prefix, transformed_buf);

    // Try to look up NFKC-normalized word from dictionary.
    if (!has_transformed) {
      transformed_buf.clear();
      ABSL_RETURN_IF_ERROR(
          subako_nlp::Utf8NormalizeToNFKC(prefix, &transformed_buf));
      has_transformed =
          find_and_insert_transformed(span, prefix, transformed_buf);
    }

    if (!has_transformed && allow_oov) {
      NodeT* node = lattice_->Insert(span);
      ABSL_RETURN_IF_ERROR(PopulateOovPron(node));
      node->add_attribute(NodeT::UNK_NODE);
    }

    return absl::OkStatus();
  }

  bool PopulateDictionaryValue(const HamlexJapaneseLexicon::Entry& entry,
                               Span span) {
    NodeT& node = *lattice_->Insert(span);
    for (const JapanesePronunciationListData::PronunciationPart& part :
         entry.pronunciation) {
      auto& subnode = node.subnodes.emplace_back();
      auto& allocator = *lattice_->mutable_allocator();
      const auto pron = allocator.AllocateString(part.pron);
      if (!pron.ok()) return false;
      subnode.set_pron(*pron);
      subnode.set_lex_accent_type(absl::MakeConstSpan(part.accents));
      if (!part.spelling.empty()) {
        const auto spelling = allocator.AllocateString(part.spelling);
        if (!spelling.ok()) return false;
        subnode.set_spelling(*spelling);
      }
    }
    if (entry.pronunciation.empty()) node.add_pron("*");

    node.set_tags(entry.tags);

    if constexpr (std::is_base_of_v<JapaneseNodeMecab, NodeT>) {
      if (entry.mecab_context_info.has_value()) {
        const DictionaryMecabContextInfo& info = *entry.mecab_context_info;
        node.score = -info.cost;
        node.lid = info.lid;
        node.rid = info.rid;
      }
    }

    return true;
  }

  // Inserts nodes corresponding to prefix matches of dictionary entries.
  bool PopulateDictionaryPrefixMatches(
      const HamlexJapaneseLexicon::EntriesIteratorRange& entries, Span span,
      absl::string_view prefix, absl::string_view surface) {
    const auto get_end_pos = [this](int begin_pos, const char* end) {
      int pos = begin_pos + 1;
      while (lattice_->text().utf8_slice(pos).data() < end) ++pos;
      return pos;
    };

    bool inserted = false;
    for (const HamlexJapaneseLexicon::Entry& entry : entries) {
      span.end = get_end_pos(span.begin, prefix.data() + surface.size());
      if (!IsValidNode(span)) continue;
      inserted = PopulateDictionaryValue(entry, span) || inserted;
    }
    return inserted;
  }

  // Inserts nodes corresponding to exact surface matches of dictionary entries.
  bool PopulateDictionaryExactMatches(
      const HamlexJapaneseLexicon::EntriesIteratorRange& entries, Span span) {
    bool inserted = false;
    for (const HamlexJapaneseLexicon::Entry& entry : entries) {
      inserted = PopulateDictionaryValue(entry, span) || inserted;
    }
    return inserted;
  }

  // Skip preceding white spaces.
  // Returns true if the result is EOS.
  bool SkipPrecedingSpaces(Span* span) {
    span->begin_ws = span->begin;
    span->begin = lattice_->SkipWhitespaces(span->begin);
    return span->begin == lattice_->size();
  }

  // Populates nodes for 々, which repeats the previous character.
  void PopulateIterationMark() {
    const auto& text = lattice_->text();
    const std::size_t len = text.size();
    for (std::size_t i = 1; i < len; ++i) {
      if (text.code_point(i) != U'々') continue;
      for (auto* node : lattice_->end_nodes(i)) {
        if (node->begin() != i - 1 || node->subnodes.size() != 1) continue;
        const auto& subnode = node->subnodes[0];
        if (IsSpecialPron(subnode.pron())) continue;
        auto* inserted = lattice_->Insert(i, i + 1);

        // TODO: Apply rendaku and gemination.
        inserted->set_pron(subnode.pron());
        inserted->subnodes[0].set_spelling("々");
        inserted->subnodes[0].copy_lex_accent_type_from(subnode);
        lattice_->add_constraint(node, inserted);
      }
    }
  }

  static bool IsGeminate(char32_t cp) { return cp == U'っ' || cp == U'ッ'; }

  static bool PronEndsWithGeminate(const NodeT* node) {
    return !node->subnodes.empty() &&
           absl::EndsWith(node->subnodes.back().pron(), "っ");
  }

  static bool IsRemovableGeminate(const NodeT* node) {
    return PronEndsWithGeminate(node) &&
           !node->has_attribute(NodeT::ANNOTATION_INSERTED) &&
           !node->has_attribute(NodeT::ANNOTATION_MATCH) &&
           !node->has_attribute(NodeT::PASSTHROUGH_NODE);
  }

  absl::Status RemoveInvalidGeminateEdges() {
    const std::size_t len = lattice_->size();
    if (len == 0) return absl::OkStatus();
    const auto& text = lattice_->text();
    for (std::size_t i = 1; i < len; ++i) {
      // If the surface is explicitly geminated, do nothing.
      if (IsGeminate(text.code_point(i - 1))) continue;
      ABSL_RETURN_IF_ERROR(RemoveInvalidGeminateEdgesAt(i));
    }

    // Remove sentence-final geminates:
    if (!IsGeminate(text.code_point(len - 1))) {
      const auto& end_nodes = lattice_->end_nodes(len);
      std::vector<NodeT*> geminate_nodes;
      std::size_t valid_end_nodes = 0;
      std::size_t valid_geminate_nodes = 0;
      for (auto* node : end_nodes) {
        const bool is_valid = !node->has_attribute(NodeT::INVALID_NODE);
        if (is_valid) ++valid_end_nodes;
        if (IsRemovableGeminate(node)) {
          geminate_nodes.push_back(node);
          if (is_valid) ++valid_geminate_nodes;
        }
      }
      if (!geminate_nodes.empty() &&
          geminate_nodes.size() != end_nodes.size() &&
          (valid_end_nodes == 0 || valid_geminate_nodes < valid_end_nodes)) {
        lattice_->DeleteNodes(std::move(geminate_nodes));
      }
    }

    return absl::OkStatus();
  }

  // Removes edges between っ nodes and non-consonants if there are other
  // possible connections at the boundary.
  // Required: 0 < pos < len.
  absl::Status RemoveInvalidGeminateEdgesAt(std::size_t pos) {
    // Find nodes that end with っ.
    const auto& lnodes = lattice_->end_nodes(pos);
    absl::flat_hash_set<NodeT*> geminate_lnodes;
    std::size_t valid_lnodes = 0;
    std::size_t valid_geminate_lnodes = 0;
    for (auto* node : lnodes) {
      const bool is_valid = !node->has_attribute(NodeT::INVALID_NODE);
      if (is_valid) ++valid_lnodes;
      if (IsRemovableGeminate(node)) {
        geminate_lnodes.insert(node);
        if (is_valid) ++valid_geminate_lnodes;
      }
    }
    if (geminate_lnodes.empty()) return absl::OkStatus();

    // Only remove these edges if there are other valid edges possible.
    if (geminate_lnodes.size() == lnodes.size()) return absl::OkStatus();
    if (valid_lnodes > 0 && valid_geminate_lnodes == valid_lnodes) {
      return absl::OkStatus();
    }

    // Find nodes that cannot be preceded by a っ.
    std::vector<NodeT*> invalid_rnodes;
    const auto& rnodes = lattice_->begin_nodes(pos);
    for (auto* node : rnodes) {
      const absl::string_view pron = node->subnodes.front().pron();
      if (pron != kEmptyPron &&
          !japanese_util::StartsWithGeminatableHiragana(pron))
        invalid_rnodes.push_back(node);
    }
    if (invalid_rnodes.empty()) return absl::OkStatus();

    lattice_->RemoveEdges(geminate_lnodes, absl::MakeSpan(invalid_rnodes));

    return absl::OkStatus();
  }

  absl::StatusOr<bool> PopulateLseq(NodeT* node) {
    if (!absl::c_all_of(node->surface(), absl::ascii_isalpha)) return false;

    const std::size_t surface_begin = node->end() - node->surface().size();

    if (!IsJapaneseLseqCandidate(node->surface())) {
      // Always populate OOV LSEQ in URLs.
      const auto& text_analysis = lattice_->text_analysis();
      if (text_analysis.codepoint_url_type.empty() ||
          text_analysis.codepoint_url_type[surface_begin] == UrlSpan::NONE)
        return false;
    }

    NodeT* lseq_node;
    if (node->subnodes.empty() || node->prons_eq(kUnkPron)) {
      lseq_node = node;
      lseq_node->subnodes.clear();
    } else {
      lseq_node = lattice_->Insert(node->begin(), surface_begin, node->end());
      lseq_node->add_attribute(NodeT::UNK_NODE);
    }
    lseq_node->subnodes.reserve(node->surface().size());
    for (const char& c : node->surface()) {
      const auto pron_and_accent = VerbalizeAsciiLetter(c).value();
      lseq_node->add_pron(pron_and_accent.pron, absl::string_view(&c, 1),
                          {pron_and_accent.accent});
    }
    lseq_node->add_attribute(NodeT::LSEQ);
    return true;
  }

  JapaneseLatticePopulatorResources resources_;
  LatticeT* lattice_ = nullptr;
  AnalyzerDiagnostics* diagnostics_ = nullptr;
  gtl::UniqueArray<bool> valid_boundaries_;
  SemioticLatticePopulator<LatticeT> semiotic_populator_;
};

}  // namespace mecari

#endif  // MECARI_JAPANESE_LATTICE_POPULATOR_H_
