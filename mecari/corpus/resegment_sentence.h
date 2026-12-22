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

#ifndef MECARI_CORPUS_RESEGMENT_SENTENCE_H_
#define MECARI_CORPUS_RESEGMENT_SENTENCE_H_

#include <cstddef>
#include <string>

#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/string_view.h"
#include "gloop/util/status/ret_check.h"
#include "google/protobuf/message.h"
#include "mecari/corpus.pb.h"
#include "mecari/corpus/fix_ja_sentence_accents.h"
#include "mecari/corpus/merge_consecutive_literal_tokens.h"
#include "mecari/corpus/sentence_has_accents.h"
#include "mecari/corpus_to_ltsv.h"
#include "mecari/japanese_nodes_to_sentence.h"
#include "mecari/special_prons.h"

namespace mecari {

namespace resegment_sentence_internal {

void ClearAccents(AnnotatedSentence* sentence);
std::string SentenceForSummary(const AnnotatedSentence& sentence);
std::string MakeSummary(absl::string_view summary_prefix,
                        absl::string_view sentence_summary,
                        absl::string_view error_message = "");

}  // namespace resegment_sentence_internal

template <typename AnalyzerT>
absl::Status ResegmentSentence(const AnalyzerT& analyzer,
                               typename AnalyzerT::lattice_type* lattice,
                               bool has_accents,
                               const AnnotatedSentence& sentence_for_analysis,
                               const AnnotatedSentence& original_sentence,
                               absl::string_view summary_prefix,
                               TrainingCorpus* output_corpus,
                               TrainingCorpus* failed_output_corpus) {
  using ::mecari::resegment_sentence_internal::MakeSummary;
  using ::mecari::resegment_sentence_internal::SentenceForSummary;

  const auto add_sentence = [](const AnnotatedSentence& sentence,
                               absl::string_view summary,
                               TrainingCorpus* output) -> absl::Status {
    if (sentence.tokens().empty()) return absl::OkStatus();
    auto* added = output->add_sentences();
    *added = sentence;
    ABSL_RETURN_IF_ERROR(MergeConsecutiveLiteralTokens(added));
    if (!summary.empty()) added->mutable_tokens(0)->set_summary(summary);
    return absl::OkStatus();
  };
  const auto add_failed_token =
      [&add_sentence](const Token& token, absl::string_view summary,
                      TrainingCorpus* output) -> absl::Status {
    AnnotatedSentence sentence;
    *(sentence.add_tokens()) = token;
    sentence.mutable_tokens(0)->set_eos(true);
    return add_sentence(sentence, summary, output);
  };
  const std::string original_sentence_summary =
      SentenceForSummary(original_sentence);

  ABSL_ASSIGN_OR_RETURN(const auto nodes,
                        analyzer.Analyze(sentence_for_analysis, lattice,
                                         /*diagnostics=*/nullptr));
  if (nodes.empty()) {
    LOG(ERROR)
        << "Failed to analyze sentence:\n"
        << ToLTSV(sentence_for_analysis)
               .value_or(google::protobuf::Utf8Format(sentence_for_analysis))
        << "\nProduced from:\n"
        << ToLTSV(original_sentence)
               .value_or(google::protobuf::Utf8Format(original_sentence));
    return add_sentence(
        sentence_for_analysis,
        MakeSummary(summary_prefix, original_sentence_summary, "error_analyze"),
        failed_output_corpus);
  }

  // OOV '*' fallback nodes matched against empty pronunciation are rewritten to
  // kEmptyPron during compound re-segmentation. Emit them as LITERAL tokens so
  // downstream training and evaluation do not turn them into synthetic
  // constraint_dummy nodes or unfixable empty-vs-'*' mismatches.
  using NodeT = typename AnalyzerT::lattice_type::value_type;
  for (NodeT* node : nodes) {
    if (node->has_attribute(NodeT::UNK_NODE) &&
        node->has_attribute(NodeT::ANNOTATION_MATCH) &&
        !node->has_attribute(NodeT::ANNOTATION_INSERTED) &&
        !node->has_attribute(NodeT::LITERAL_NODE) &&
        !node->has_attribute(NodeT::PASSTHROUGH_NODE) &&
        !node->has_semiotic_type() && node->prons_eq(kEmptyPron)) {
      node->remove_attribute(NodeT::ANNOTATION_MATCH);
      node->add_attribute(NodeT::PARTIAL_NODE | NodeT::LITERAL_NODE);
    }
  }

  AnnotatedSentence full_sentence;

  ABSL_RETURN_IF_ERROR(PopulateAnalyzerResult(lattice->text(), nodes,
                                              &full_sentence,
                                              /*use_oracle_accent=*/true));

  // Post analysis, we have a sentence that is a sequence of non-COMPOUND and
  // non-consecutive COMPOUND tokens, e.g.:
  //
  //   TOKEN TOKEN COMPOUND TOKEN TOKEN LITERAL TOKEN ANY_SIL TOKEN
  //
  // The non-"sil" COMPOUND tokens represent tokens that could not be matched to
  // the lattice.
  //
  // Now we split the output into successful and failed sentence, breaking on
  // COMPOUND tokens (i.e. tokens that we were unable to match), e.g.:
  //
  //   successful_sentence: TOKEN TOKEN
  //   failed_sentence: COMPOUND
  //   successful_sentence: TOKEN TOKEN LITERAL TOKEN ANY_SIL TOKEN
  AnnotatedSentence output_sentence;
  for (const auto& token : full_sentence.tokens()) {
    const bool is_any_sil =
        token.pron_parts_size() == 1 && token.pron_parts(0).pron() == kAnySil;
    if (token.token_type() == Token::COMPOUND && !is_any_sil) {
      // in order to utilize the partially annotated part as much as possible.
      ABSL_RETURN_IF_ERROR(
          add_sentence(output_sentence,
                       MakeSummary(summary_prefix, original_sentence_summary),
                       output_corpus));
      ABSL_RETURN_IF_ERROR(add_failed_token(
          token,
          MakeSummary(summary_prefix, original_sentence_summary,
                      has_accents ? "error_compound_accent_node"
                                  : "error_compound_node"),
          failed_output_corpus));
      output_sentence.Clear();
    } else {
      *output_sentence.add_tokens() = token;
    }
  }

  return add_sentence(output_sentence,
                      MakeSummary(summary_prefix, original_sentence_summary),
                      output_corpus);
}

// Merges all COMPOUND and LITERAL tokens while ensuring sil and unk tokens
// remain separate.
//
// Example input token types:
//   TOKEN TOKEN LITERAL LITERAL TOKEN SIL-TOKEN TOKEN
// Output token types:
//   COMPOUND LITERAL COMPOUND SIL-TOKEN TOKEN
void PopulateSentenceForResegmentation(const AnnotatedSentence& input,
                                       AnnotatedSentence* output);

template <typename AnalyzerT>
absl::Status ResegmentSentence(const AnalyzerT& analyzer,
                               const AnnotatedSentence& input_sentence,
                               absl::string_view summary_prefix,
                               bool fallback_without_accents,
                               TrainingCorpus* output_corpus,
                               TrainingCorpus* failed_output_corpus) {
  AnnotatedSentence sentence_for_analysis, failed_accents_sentence;
  typename AnalyzerT::lattice_type lattice;

  auto sentence = input_sentence;
  FixOutOfBoundsAccents(&sentence);

  RET_CHECK_GE(sentence.tokens_size(), 1);
  PopulateSentenceForResegmentation(sentence, &sentence_for_analysis);

  const bool has_accents = SentenceHasAccents(sentence_for_analysis);
  if (has_accents) FixupAccents(&sentence_for_analysis);

  const std::size_t original_success_size = output_corpus->sentences_size();
  const std::size_t original_failed_size =
      failed_output_corpus->sentences_size();
  ABSL_RETURN_IF_ERROR(ResegmentSentence(
      analyzer, &lattice, has_accents, sentence_for_analysis, sentence,
      summary_prefix, output_corpus, failed_output_corpus));
  const bool success =
      original_failed_size == failed_output_corpus->sentences_size();

  if (has_accents) {
    // We fix-up the accents (on ん and ー) after re-segmentation, because
    // re-segmentation might change some "ー" to vowels, making the previously
    // invalid accents valid.
    for (std::size_t i = original_success_size;
         i < output_corpus->sentences_size(); ++i) {
      FixAccentsOnInvalidMora(output_corpus->mutable_sentences(i));
    }
  }

  if (!success && has_accents && fallback_without_accents) {
    // Try again without accents.
    resegment_sentence_internal::ClearAccents(&sentence_for_analysis);
    ABSL_RETURN_IF_ERROR(ResegmentSentence(
        analyzer, &lattice, /*has_accents=*/false, sentence_for_analysis,
        sentence, summary_prefix, output_corpus, failed_output_corpus));
  }
  return absl::OkStatus();
}

}  // namespace mecari

#endif  // MECARI_CORPUS_RESEGMENT_SENTENCE_H_
