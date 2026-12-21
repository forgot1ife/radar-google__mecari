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

#include "mecari/importers/bootstrap_training_data.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/flat_hash_map.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/string_view.h"
#include "mecari/corpus.pb.h"
#include "mecari/corpus/merge_consecutive_literal_tokens.h"
#include "mecari/japanese_lattice_populator.h"
#include "mecari/pron_type.h"
#include "mecari/proto_util.h"
#include "mecari/semiotic/japanese_numeric_spans.h"
#include "mecari/semiotic/japanese_time_verbalization.h"
#include "mecari/span.h"
#include "mecari/special_prons.h"
#include "mecari/text.h"
#include "re2/re2.h"
#include "subako_nlp/unicode/utf8_decode.h"

namespace mecari::import {

using ::subako_nlp::UnsafeFirstUtf8CodePoint;
using ::subako_nlp::UnsafeLastUtf8CodePoint;
using ::subako_nlp::Utf8StrLen;

absl::Status MarkInvalidBoundaryTokensAsLiteral(AnnotatedSentence* sentence) {
  Token* prev = nullptr;
  // If the analyzer would not have a boundary here, make the whole thing
  // literal.
  for (auto& token : *sentence->mutable_tokens()) {
    if (prev != nullptr && !token.has_preceding_space() &&
        !IsJapaneseLatticeBoundaryAllowed(
            UnsafeLastUtf8CodePoint(prev->surface()),
            UnsafeFirstUtf8CodePoint(token.surface()))) {
      prev->clear_pron_parts();
      prev->add_pron_parts()->set_pron(kUnkPron);
      prev->set_token_type(Token::LITERAL);
      token.clear_pron_parts();
      token.add_pron_parts()->set_pron(kUnkPron);
      token.set_token_type(Token::LITERAL);
    }
    prev = &token;
  }
  return absl::OkStatus();
}

absl::Status MarkNumberTokensAsLiteral(AnnotatedSentence* sentence) {
  std::string sentence_string;
  std::vector<Span> token_spans;
  token_spans.reserve(sentence->tokens_size());
  {
    std::uint32_t begin = 0;
    for (const auto& token : sentence->tokens()) {
      Span token_span{begin, begin, 0};
      if (token.has_preceding_space()) {
        sentence_string += ' ';
        ++token_span.begin;
      }
      sentence_string.append(token.surface());
      ABSL_ASSIGN_OR_RETURN(std::size_t len, Utf8StrLen(token.surface()));
      token_span.end = token_span.begin + len;
      token_spans.push_back(token_span);
      begin = token_span.end;
    }
  }
  Text text;
  ABSL_RETURN_IF_ERROR(text.Set(sentence_string));

  int cur_token = 0;
  std::vector<std::pair<int, int>> ranges_to_delete;
  const auto num_spans = FindNumericSpans(text);
  for (int cur_span = 0; cur_span < num_spans.size(); ++cur_span) {
    // Find the first token that overlaps with this number.
    while (cur_token < token_spans.size() &&
           token_spans[cur_token].begin_ws <
               num_spans[cur_span].span.begin_ws &&
           token_spans[cur_token].end < num_spans[cur_span].span.end)
      ++cur_token;
    if (cur_token == token_spans.size()) break;

    // Decimal integer part is followed by a fractional part.
    // Expand the span to cover both.
    if (num_spans[cur_span].is_decimal_int) ++cur_span;

    // Find the last token that covers this number.
    int end_token = cur_token;
    while (token_spans[end_token].end < num_spans[cur_span].span.end)
      ++end_token;

    if (token_spans[end_token].end != num_spans[cur_span].span.end) continue;

    // Recognize some time intervals and mark them as literal.
    static const LazyRE2 kTimePeriod = {R"((?i)[ap]\.?[m]\.?)"};
    if (num_spans[cur_span].digits.size() <= 2) {
      if (cur_token != 0 && num_spans[cur_span].as_int() <= kMaxTimeHour &&
          RE2::FullMatch(sentence->tokens(cur_token - 1).surface(),
                         *kTimePeriod)) {
        --cur_token;
      } else if (end_token != sentence->tokens_size() - 1 &&
                 num_spans[cur_span].as_int() <= 60 &&
                 RE2::FullMatch(sentence->tokens(end_token + 1).surface(),
                                *kTimePeriod)) {
        ++end_token;
      }
    }

    auto& token = *sentence->mutable_tokens(cur_token);
    const absl::string_view surface = text.utf8_slice(
        token_spans[cur_token].begin, token_spans[end_token].end);
    token.set_surface(surface);
    token.set_token_type(Token::LITERAL);
    token.mutable_pron_parts()->Clear();
    token.add_pron_parts()->set_pron(kUnkPron);

    ranges_to_delete.emplace_back(cur_token + 1, end_token + 1);
    cur_token = end_token + 1;
  }
  mecari::RemoveSubranges(sentence->mutable_tokens(), ranges_to_delete);
  return absl::OkStatus();
}

absl::Status MarkForeignAffixAsLiteral(AnnotatedSentence* sentence) {
  Token* prev = nullptr;
  for (auto& token : *sentence->mutable_tokens()) {
    if (prev != nullptr && prev->token_type() == Token::LITERAL &&
        prev->surface().size() > 1 && absl::EndsWith(prev->surface(), "'") &&
        !token.has_preceding_space() &&
        absl::c_any_of(token.surface(), absl::ascii_isalpha)) {
      token.clear_pron_parts();
      token.add_pron_parts()->set_pron(kUnkPron);
      token.set_token_type(Token::LITERAL);
    }
    prev = &token;
  }
  return absl::OkStatus();
}

absl::Status FixParenthesizedDayOfTheWeek(PronType pron_type,
                                          AnnotatedSentence* sentence) {
  static const auto* const kDays =
      new absl::flat_hash_map<absl::string_view, absl::string_view>{
          {"月", "げつよーび"}, {"火", "かよーび"},   {"水", "すいよーび"},
          {"木", "もくよーび"}, {"金", "きんよーび"}, {"土", "どよーび"},
          {"日", "にちよーび"},
  };
  static const auto* const kDaysReadings =
      new absl::flat_hash_map<absl::string_view, absl::string_view>{
          {"月", "げつようび"}, {"火", "かようび"},   {"水", "すいようび"},
          {"木", "もくようび"}, {"金", "きんようび"}, {"土", "どようび"},
          {"日", "にちようび"},
  };
  const auto surface = [sentence](int i) {
    return absl::string_view(sentence->tokens(i).surface());
  };
  const auto& days =
      *(pron_type != PronType::kReadings ? kDays : kDaysReadings);
  for (int i = 3; i < sentence->tokens_size() - 1; ++i) {
    auto& token = *sentence->mutable_tokens(i);
    auto it = days.find(token.surface());
    if (it == days.end()) continue;
    if (surface(i - 2) == "日" && surface(i - 1) == "(" &&
        surface(i + 1) == ")") {
      token.clear_pron_parts();
      token.add_pron_parts()->set_pron(it->second);
    }
  }
  return absl::OkStatus();
}

absl::Status FixOriFuriHomograph(AnnotatedSentence* sentence) {
  for (std::size_t i = 2; i < sentence->tokens_size(); ++i) {
    auto& token = *sentence->mutable_tokens(i);
    if (!(absl::StartsWith(token.surface(), "降り") &&
          absl::StartsWith(token.pron_parts(0).pron(), "おり")))
      continue;

    const auto& prev_token = sentence->tokens(i - 1);
    if (prev_token.surface() != "が" && prev_token.surface() != "は") continue;

    const auto& prev_prev_token = sentence->tokens(i - 2);
    absl::string_view prev_prev_token_surface = prev_prev_token.surface();
    absl::string_view prev_prev_token_last_pron =
        prev_prev_token.pron_parts(prev_prev_token.pron_parts_size() - 1)
            .pron();
    if (!((absl::EndsWith(prev_prev_token_surface, "雨") &&
           (absl::EndsWith(prev_prev_token_last_pron, "あめ") ||
            // e.g. 小雨{こさめ}
            absl::EndsWith(prev_prev_token_last_pron, "さめ"))) ||
          (absl::EndsWith(prev_prev_token_surface, "雪") &&
           absl::EndsWith(prev_prev_token_last_pron, "ゆき"))))
      continue;

    token.mutable_pron_parts(0)->set_pron(
        "ふり" +
        token.pron_parts(0).pron().substr(absl::string_view("おり").size()));
  }
  return absl::OkStatus();
}

absl::Status FixAtoKaraHomograph(AnnotatedSentence& sentence) {
  if (sentence.tokens_size() < 2) return absl::OkStatus();
  for (size_t i = 0; i < sentence.tokens_size() - 1; ++i) {
    Token& token = *sentence.mutable_tokens(i);
    const Token& next_token = sentence.tokens(i + 1);
    if (token.surface() == "後" && token.pron_parts().size() == 1 &&
        token.pron_parts(0).pron() == "ご" && next_token.surface() == "から") {
      token.mutable_pron_parts(0)->set_pron("あと");
    }
  }
  return absl::OkStatus();
}

absl::Status FixFloorKaiSandhi(AnnotatedSentence* sentence) {
  for (std::size_t i = 2; i < sentence->tokens_size(); ++i) {
    Token& token = *sentence->mutable_tokens(i);
    if (!((token.surface() == "階" || token.surface() == "F") &&
          token.pron_parts(0).pron() == "かい")) {
      continue;
    }

    Token& prev_token = *sentence->mutable_tokens(i - 1);
    if (prev_token.surface() == "3") {
      prev_token.mutable_pron_parts(0)->set_pron("さん");
      prev_token.clear_token_type();
    } else if (prev_token.surface() == "何") {
      prev_token.mutable_pron_parts(0)->set_pron("なん");
    } else {
      continue;
    }
    token.mutable_pron_parts(0)->set_pron("がい");
  }
  return absl::OkStatus();
}

absl::Status CanonicalizeCurrencyProns(PronType pron_type,
                                       AnnotatedSentence* sentence) {
  for (auto& token : *sentence->mutable_tokens()) {
    if (token.surface() == "米ドル" &&
        token.pron_parts(0).pron() == "あめりかどる") {
      auto& part = *token.mutable_pron_parts(0);
      part.clear_lex_accent_type();
      part.set_pron(pron_type == PronType::kProns ? "べーどる" : "べいどる");
    } else if (token.surface() == "英ポンド" &&
               token.pron_parts(0).pron() == "いぎりすぽんど") {
      auto& part = *token.mutable_pron_parts(0);
      part.clear_lex_accent_type();
      part.set_pron(pron_type == PronType::kProns ? "えーぽんど"
                                                  : "えいぽんど");
    }
  }
  return absl::OkStatus();
}

absl::Status FixNhkPron(PronType pron_type, AnnotatedSentence* sentence) {
  for (auto& token : *sentence->mutable_tokens()) {
    if (token.pron_parts().empty()) continue;
    if (absl::StartsWith(absl::AsciiStrToUpper(token.surface()), "NHK") &&
        (absl::StartsWith(token.pron_parts(0).pron(), "えぬえいちけー") ||
         absl::StartsWith(token.pron_parts(0).pron(), "えぬえいちけい") ||
         absl::StartsWith(token.pron_parts(0).pron(), "えぬえーちけー") ||
         absl::StartsWith(token.pron_parts(0).pron(), "えぬえーちけい"))) {
      auto& part = *token.mutable_pron_parts(0);
      part.clear_lex_accent_type();
      part.mutable_pron()->replace(
          0, absl::string_view("えぬえいちけー").size(),
          pron_type == PronType::kProns ? "えぬえちけー" : "えぬえちけい");
    }
  }
  return absl::OkStatus();
}

absl::Status MarkAsciiAsLiteral(AnnotatedSentence* sentence) {
  for (Token& token : *sentence->mutable_tokens()) {
    if (absl::c_all_of(token.surface(), [](char c) {
          return absl::ascii_isalpha(static_cast<unsigned char>(c));
        })) {
      token.clear_pron_parts();
      token.add_pron_parts()->set_pron(kUnkPron);
      token.set_token_type(Token::LITERAL);
    }
  }
  return absl::OkStatus();
}

absl::Status ApplyBootstrapDataFixes(PronType pron_type,
                                     AnnotatedSentence* sentence) {
  ABSL_RETURN_IF_ERROR(MarkInvalidBoundaryTokensAsLiteral(sentence));
  ABSL_RETURN_IF_ERROR(MarkNumberTokensAsLiteral(sentence));
  ABSL_RETURN_IF_ERROR(MarkForeignAffixAsLiteral(sentence));
  ABSL_RETURN_IF_ERROR(FixParenthesizedDayOfTheWeek(pron_type, sentence));
  ABSL_RETURN_IF_ERROR(FixOriFuriHomograph(sentence));
  ABSL_RETURN_IF_ERROR(FixAtoKaraHomograph(*sentence));
  ABSL_RETURN_IF_ERROR(FixFloorKaiSandhi(sentence));
  ABSL_RETURN_IF_ERROR(CanonicalizeCurrencyProns(pron_type, sentence));
  ABSL_RETURN_IF_ERROR(FixNhkPron(pron_type, sentence));
  ABSL_RETURN_IF_ERROR(MarkAsciiAsLiteral(sentence));
  return MergeConsecutiveLiteralTokens(sentence);
}

absl::Status RemoveTokensWithEmptySurface(AnnotatedSentence* sentence) {
  std::vector<std::size_t> to_remove;
  for (std::size_t i = 0; i < sentence->tokens().size(); ++i) {
    auto& token = *sentence->mutable_tokens(i);
    if (token.surface().empty()) {
      to_remove.push_back(i);
      if (token.has_preceding_space() && i + 1 < sentence->tokens().size())
        sentence->mutable_tokens(i + 1)->set_has_preceding_space(true);
    }
  }
  mecari::RemoveAt(sentence->mutable_tokens(), to_remove);
  return absl::OkStatus();
}

}  // namespace mecari::import
