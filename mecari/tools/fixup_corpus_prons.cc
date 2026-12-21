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

#include "mecari/tools/fixup_corpus_prons.h"

#include <cstddef>
#include <utility>
#include <vector>

#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_replace.h"
#include "google/protobuf/message.h"
#include "mecari/corpus.pb.h"
#include "mecari/corpus_to_ltsv.h"
#include "mecari/japanese_mcorpus_format.h"
#include "mecari/japanese_moras.h"
#include "mecari/japanese_util.h"
#include "mecari/proto_util.h"
#include "mecari/special_prons.h"

namespace mecari {
namespace {

void FixNonHiraganaInToken(Token& token) {
  for (auto& part : *token.mutable_pron_parts()) {
    absl::StrReplaceAll({{"ベ", "べ"}, {"ペ", "ぺ"}, {"－", "ー"}, {"―", "ー"}},
                        part.mutable_pron());
  }
}

absl::Status MergeAppendPronPart(const Token::PronPart& pron_part,
                                 Token::PronPart& prev_part) {
  if (pron_part.has_accent()) {
    if (pron_part.accent().begin_group()) {
      return absl::InvalidArgumentError("Invalid annotation ^ on yoon");
    }
    if (pron_part.accent().type() != 0) {
      if (prev_part.accent().type() != 0) {
        return absl::InvalidArgumentError("Multiple !");
      } else if (!prev_part.has_accent()) {
        return absl::InvalidArgumentError(
            "Invalid accent annotation: Down-pitch without "
            "phrase start");
      }
    }
  }
  const bool adjust_accent =
      pron_part.has_accent() && pron_part.accent().type() != 0;
  const std::size_t prev_moras =
      adjust_accent ? LengthInMora(prev_part.pron()) : 0;
  prev_part.mutable_pron()->append(pron_part.pron());
  prev_part.clear_lex_accent_type();
  if (adjust_accent) {
    const std::size_t added_moras = LengthInMora(pron_part.pron());
    const std::size_t merged_moras = LengthInMora(prev_part.pron());
    const std::size_t coalesced = (prev_moras + added_moras) - merged_moras;
    prev_part.mutable_accent()->set_type(prev_moras +
                                         pron_part.accent().type() - coalesced);
  }
  return absl::OkStatus();
}

}  // namespace

void FixNonHiraganaInProns(TrainingCorpus& corpus) {
  for (auto& sentence : *corpus.mutable_sentences()) {
    for (auto& token : *sentence.mutable_tokens()) {
      FixNonHiraganaInToken(token);
    }
  }
}

absl::Status MergePronsStartingWithYoon(TrainingCorpus& corpus) {
  std::vector<int> to_delete;
  for (auto& sentence : *corpus.mutable_sentences()) {
    bool modified = false;
    const auto original_sentence = sentence;
    Token* prev = nullptr;
    for (int i = 0; i < sentence.tokens_size(); ++i) {
      auto& token = *sentence.mutable_tokens(i);
      if (token.pron_parts().empty() || token.token_type() == Token::LITERAL ||
          !japanese_util::StartsWithHiraganaYoon(token.pron_parts(0).pron())) {
        prev = &token;
        continue;
      }
      if (prev == nullptr || prev->token_type() == Token::LITERAL ||
          IsUnkToken(*prev) || prev->pron_parts().empty() ||
          IsSpecialPron(prev->pron_parts(prev->pron_parts_size() - 1).pron())) {
        prev = &token;
        LOG(WARNING) << "Token starting with yoon/elongation has no annotated "
                        "preceding token:\n"
                     << SerializeMcorpusLine(original_sentence)
                            .value_or(google::protobuf::Utf8Format(
                                original_sentence));
        continue;
      }
      auto& prev_last_part =
          *prev->mutable_pron_parts(prev->pron_parts_size() - 1);
      ABSL_RETURN_IF_ERROR(
          MergeAppendPronPart(token.pron_parts(0), prev_last_part))
          << " after "
          << ToString(prev->pron_parts(), kMCorpusSentenceFlags)
                 .value_or(google::protobuf::Utf8Format(prev_last_part))
          << " in:\n"
          << SerializeMcorpusLine(original_sentence)
                 .value_or(google::protobuf::Utf8Format(original_sentence));

      for (int p = 1; p < token.pron_parts_size(); ++p) {
        *prev->add_pron_parts() = std::move(*token.mutable_pron_parts(p));
      }
      if (token.has_preceding_space()) *prev->mutable_surface() += ' ';
      prev->mutable_surface()->append(token.surface());
      modified = true;
      to_delete.push_back(i);
    }
    RemoveAt(sentence.mutable_tokens(), to_delete);
    to_delete.clear();

    if (modified) {
      LOG(INFO) << "Modified sentence:\n"
                << SerializeMcorpusLine(original_sentence)
                       .value_or(
                           google::protobuf::Utf8Format(original_sentence))
                << "\n"
                << SerializeMcorpusLine(sentence).value_or(
                       google::protobuf::Utf8Format(sentence));
    }
  }
  return absl::OkStatus();
}

void StripSummaries(TrainingCorpus& corpus) {
  for (auto& sentence : *corpus.mutable_sentences()) {
    for (auto& token : *sentence.mutable_tokens()) {
      token.clear_summary();
    }
  }
}

}  // namespace mecari
