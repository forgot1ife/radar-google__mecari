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

#include "mecari/lexicon/builder/japanese_pronunciation_list_data_builder.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "absl/container/inlined_vector.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "absl/types/span.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "gloop/util/gtl/unique_array.h"
#include "gloop/util/status/ret_check.h"
#include "google/protobuf/repeated_ptr_field.h"
#include "marisa/base.h"
#include "mecari/corpus.pb.h"
#include "mecari/lexicon/japanese_pronunciation_codebook.h"
#include "mecari/lexicon/japanese_pronunciation_list_data.lite.fbs.h"
#include "subako_nlp/hamlex/builder/shrunk_array_builder.h"
#include "subako_nlp/hamlex/builder/trie_builder.h"
#include "subako_nlp/hamlex/trie.h"
#include "subako_nlp/textproto/textproto_print.h"

namespace mecari {

namespace {

absl::Status EncodePronPart(const mecari::Token::PronPart& part,
                            std::string& out) {
  absl::string_view input = part.pron();
  while (!input.empty()) {
    ABSL_ASSIGN_OR_RETURN(const uint8_t encoded,
                          ToJapanesePronunciationSymbolCode(input),
                          _ << part.pron());
    out += static_cast<char>(encoded);
  }
  for (const uint32_t lex_accent : part.lex_accent_type()) {
    RET_CHECK_LE(lex_accent + kJapanesePronunciationMaxCode + 1, 255);
    const uint8_t encoded = lex_accent + kJapanesePronunciationMaxCode + 1;
    out += static_cast<char>(encoded);
  }
  if (!part.spelling().empty()) {
    out += static_cast<char>(kJapanesePronunciationSpellingSeparator);
    absl::StrAppend(&out, part.spelling());
  }
  return absl::OkStatus();
}

absl::StatusOr<std::string> EncodePronuciationEntriesValue(
    const absl::InlinedVector<const mecari::Token*, 1>& entries) {
  std::string out;
  for (const mecari::Token* entry : entries) {
    const google::protobuf::RepeatedPtrField<mecari::Token::PronPart>&
        pron_parts = entry->pron_parts();
    if (!pron_parts.empty()) {
      for (size_t i = 0; i < pron_parts.size() - 1; ++i) {
        ABSL_RETURN_IF_ERROR(EncodePronPart(pron_parts.Get(i), out))
            << subako_nlp::SingleLineUtf8TextProto(*entry);
        out += static_cast<char>(kJapanesePronunciationPartSeparator);
      }
      ABSL_RETURN_IF_ERROR(
          EncodePronPart(pron_parts.Get(pron_parts.size() - 1), out));
    }
    out += static_cast<char>(kJapanesePronunciationEntrySeparator);
  }
  if (!out.empty()) out.pop_back();
  return out;
}

}  // namespace

absl::StatusOr<flatbuffers::Offset<JapanesePronunciationListDataFb>>
JapanesePronunciationListDataBuilderResult::ToFlatBuffer(
    flatbuffers::FlatBufferBuilder& fbb) const {
  const auto fb_trie = trie_data_.ToFlatBuffer(fbb);
  const auto fb_spelling_to_trie_index =
      subako_nlp::hamlex::BuildShrunkArrayFlatBuffer(
          fbb,
          absl::MakeConstSpan(spelling_to_trie_index_.data(), num_spellings_));
  return CreateJapanesePronunciationListDataFb(fbb, fb_trie,
                                               fb_spelling_to_trie_index);
}

void JapanesePronunciationListDataBuilder::Add(
    absl::Span<const mecari::Token* const> entries) {
  entry_lists_.push_back(absl::InlinedVector<const mecari::Token*, 1>(
      entries.begin(), entries.end()));
}

absl::StatusOr<JapanesePronunciationListDataBuilderResult>
JapanesePronunciationListDataBuilder::Build() && {
  std::vector<std::string> keys;
  keys.reserve(entry_lists_.size());
  for (const absl::InlinedVector<const mecari::Token*, 1>& entries :
       entry_lists_) {
    if (!entries.empty()) {
      ABSL_ASSIGN_OR_RETURN(keys.emplace_back(),
                            EncodePronuciationEntriesValue(entries));
    }
  }
  const int options = MARISA_LABEL_ORDER | MARISA_TINY_CACHE;
  subako_nlp::hamlex::TrieBuilderResult trie_builder_result =
      subako_nlp::hamlex::TrieBuilder::BuildWithSmallestsOptions(
          keys, {options | 4, options | 5});

  subako_nlp::hamlex::Trie pron_trie(trie_builder_result.data());
  const size_t num_prons = pron_trie.size();

  auto spelling_to_trie_index =
      gtl::MakeUniqueArrayForOverwrite<uint64_t>(entry_lists_.size());
  size_t pron_trie_index = 0;
  const size_t num_spellings = spellings_trie_result_->size();
  for (size_t i = 0; i < num_spellings; ++i) {
    spelling_to_trie_index[spellings_trie_result_->id(i)] =
        !entry_lists_[i].empty() ? trie_builder_result.id(pron_trie_index++)
                                 : num_prons;
  }

  return JapanesePronunciationListDataBuilderResult{
      std::move(trie_builder_result), std::move(spelling_to_trie_index),
      num_spellings};
}

}  // namespace mecari
