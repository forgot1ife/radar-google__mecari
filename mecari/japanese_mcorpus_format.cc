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

#include "mecari/japanese_mcorpus_format.h"

#include <cstddef>
#include <ostream>
#include <sstream>
#include <string>
#include <utility>
#include <variant>

#include "absl/algorithm/container.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_replace.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "mecari/corpus.pb.h"
#include "mecari/corpus_to_ltsv.h"
#include "mecari/mcorpus/cst.h"
#include "mecari/mcorpus/cst_parse.h"
#include "mecari/mcorpus/cst_print.h"
#include "mecari/pitch_accent/japanese_corpus_pitch_accent.h"
#include "mecari/pitch_accent/japanese_pitch_accent_annotation_parser.h"
#include "mecari/special_prons.h"

namespace mecari {

namespace {

class LoadCstTokenVisitor {
 public:
  explicit LoadCstTokenVisitor(AnnotatedSentence* sentence)
      : sentence_(sentence) {}

  absl::Status operator()(const mcorpus::Cst::TokenUnannotated& t) {
    if (t.text.empty())
      return absl::InvalidArgumentError("empty mcorpus::Cst::TokenUnannotated");
    auto& token = *AddToken(t);
    token.add_pron_parts()->set_pron(kUnkPron);
    token.set_token_type(Token::LITERAL);
    return absl::OkStatus();
  }

  absl::Status operator()(const mcorpus::Cst::TokenWithPron& t) {
    auto& token = *AddToken(t);
    for (const absl::string_view pron :
         absl::StrSplit(t.pron, ' ', absl::SkipEmpty())) {
      token.add_pron_parts()->set_pron(pron);
    }
    if (token.pron_parts().empty()) {
      token.add_pron_parts()->set_pron(kEmptyPron);
    } else if (token.pron_parts_size() == 1 &&
               token.pron_parts(0).pron() == kAnySil) {
      token.set_token_type(Token::COMPOUND);
    }
    return absl::OkStatus();
  }

  absl::Status operator()(const mcorpus::Cst::TokenWithPronAndAccent& t) {
    auto& token = *AddToken(t);
    if (!t.pron.empty()) {
      ABSL_RETURN_IF_ERROR(
          ParsePronWithInlineAccents(t.pron, token.mutable_pron_parts()));
      PopulateFlatAccentsInPronParts(token.mutable_pron_parts());
    }
    if (token.pron_parts().empty()) {
      token.add_pron_parts()->set_pron(kEmptyPron);
    } else if (token.pron_parts_size() == 1 &&
               token.pron_parts(0).pron() == kAnySil) {
      token.set_token_type(Token::COMPOUND);
    }
    return absl::OkStatus();
  }

 private:
  bool RemovePrevTrailingSpace() {
    if (prev_ == nullptr) return false;
    std::string& prev_text = *prev_->mutable_surface();
    if (!absl::EndsWith(prev_text, " ")) return false;
    absl::StripTrailingAsciiWhitespace(&prev_text);
    if (prev_text.empty() && prev_->token_type() == Token::LITERAL) {
      sentence_->mutable_tokens()->RemoveLast();
      prev_ = nullptr;
    }
    return true;
  }

  template <typename T>
  Token* AddToken(const T& t) {
    Token* token;
    if (prev_ != nullptr && prev_->surface().empty() &&
        prev_->token_type() == Token::LITERAL) {
      // If the previous token is unannotated and has an empty surface (e.g. a
      // whitespace token), merge it with this token.
      token = prev_;
      token->clear_pron_parts();
      token->set_token_type(Token::TOKEN);
      prev_ = nullptr;
    } else {
      token = sentence_->add_tokens();
    }
    if (RemovePrevTrailingSpace() ||
        (!t.text.empty() && absl::ascii_isspace(t.text[0]))) {
      token->set_has_preceding_space(true);
      token->set_surface(absl::StripLeadingAsciiWhitespace(t.text));
    } else {
      token->set_surface(t.text);
    }

    prev_ = token;
    return token;
  }

  AnnotatedSentence* sentence_ = nullptr;
  Token* prev_ = nullptr;
};  // namespace

bool TokenHasAccent(const Token& token) {
  return !token.pron_parts().empty() &&
         absl::c_any_of(token.pron_parts(), [](const Token::PronPart& part) {
           return part.has_accent();
         });
}

std::string GetSentenceComment(const AnnotatedSentence& sentence) {
  std::string comment;
  for (const auto& token : sentence.tokens()) {
    if (token.summary().empty()) continue;
    if (!comment.empty()) comment.append("; ");
    comment.append(token.summary());
  }
  if (!comment.empty()) comment.insert(0, " ");
  return comment;
}

bool IsUnannotated(const Token& token) {
  return token.pron_parts().empty() || token.token_type() == Token::LITERAL ||
         IsUnkToken(token);
}

absl::Status ParseMcorpusSentence(const mcorpus::Cst::Line& line,
                                  AnnotatedSentence* sentence) {
  LoadCstTokenVisitor visitor(sentence);
  for (const auto& cst_token : line.tokens)
    ABSL_RETURN_IF_ERROR(std::visit(visitor, cst_token));
  return absl::OkStatus();
}

}  // namespace

absl::Status ParseMcorpusSentence(absl::string_view contents,
                                  AnnotatedSentence* sentence) {
  ABSL_ASSIGN_OR_RETURN(const auto line, mcorpus::ParseLineToCst(contents));
  return ParseMcorpusSentence(line, sentence);
}

absl::Status ParseMcorpus(absl::string_view contents, bool add_line_summary,
                          absl::string_view summary_prefix,
                          TrainingCorpus* corpus) {
  mcorpus::Cst cst;
  ABSL_RETURN_IF_ERROR(mcorpus::ParseCorpusToCst(contents, &cst));

  std::size_t line_num = 0;
  for (const auto& line : cst.lines) {
    ++line_num;
    if (line.tokens.empty()) continue;
    auto& sentence = *corpus->add_sentences();
    ABSL_RETURN_IF_ERROR(ParseMcorpusSentence(line, &sentence));
    if (add_line_summary) {
      sentence.mutable_tokens(0)->set_summary(
          absl::StrCat(summary_prefix, ":", line_num));
    }
  }
  return absl::OkStatus();
}

absl::Status SerializeMcorpusLine(const AnnotatedSentence& sentence,
                                  std::ostream* out) {
  mcorpus::Cst::Line line;

  mcorpus::Cst::Token* prev = nullptr;
  for (const auto& token : sentence.tokens()) {
    const bool prev_is_unannotated =
        prev != nullptr &&
        std::holds_alternative<mcorpus::Cst::TokenUnannotated>(*prev);
    const bool explicit_span = prev_is_unannotated || token.surface().empty();
    std::string token_text;
    if (token.has_preceding_space()) {
      // If the span is explicit, attach the space to the previous unannotated
      // token, or insert one.
      if (!IsUnannotated(token) && explicit_span) {
        token_text = token.surface();
        if (prev_is_unannotated) {
          std::get<mcorpus::Cst::TokenUnannotated>(*prev).text += ' ';
        } else {
          auto& space_token = line.tokens.emplace_back();
          space_token = mcorpus::Cst::TokenUnannotated{" "};
        }
      } else {
        token_text = absl::StrCat(" ", token.surface());
      }
    } else {
      token_text = token.surface();
    }
    auto& mcorpus_token = line.tokens.emplace_back();
    ABSL_ASSIGN_OR_RETURN(std::string token_pron,
                          ToString(token.pron_parts(), kMCorpusSentenceFlags));
    absl::StrReplaceAll({{kEmptyPron, ""}}, &token_pron);
    if (IsUnannotated(token)) {
      mcorpus_token = mcorpus::Cst::TokenUnannotated{std::move(token_text)};
    } else if (TokenHasAccent(token)) {
      mcorpus_token = mcorpus::Cst::TokenWithPronAndAccent{
          std::move(token_text), std::move(token_pron), explicit_span};
    } else {
      mcorpus_token = mcorpus::Cst::TokenWithPron{
          std::move(token_text), std::move(token_pron), explicit_span};
    }
    prev = &mcorpus_token;
  }
  (*out) << line;
  return absl::OkStatus();
}

absl::StatusOr<std::string> SerializeMcorpusLine(
    const AnnotatedSentence& sentence) {
  std::ostringstream out;
  ABSL_RETURN_IF_ERROR(SerializeMcorpusLine(sentence, &out));
  return out.str();
}

absl::Status SerializeMcorpus(const TrainingCorpus& corpus, std::ostream* out) {
  bool prev_comment = false;
  for (const auto& sentence : corpus.sentences()) {
    std::string comment = GetSentenceComment(sentence);
    const bool has_comment = !comment.empty();
    if (has_comment) {
      if (!prev_comment && &sentence != &corpus.sentences(0))
        (*out) << "\n";  // blank line
      mcorpus::Cst::Line comment_line;
      comment_line.comment = mcorpus::Cst::Comment{"", std::move(comment)};
      (*out) << comment_line;
    }

    ABSL_RETURN_IF_ERROR(SerializeMcorpusLine(sentence, out));

    if (has_comment &&
        &sentence != &corpus.sentences(corpus.sentences_size() - 1))
      (*out) << "\n";
    prev_comment = has_comment;
  }
  return absl::OkStatus();
}

absl::StatusOr<std::string> SerializeMcorpus(const TrainingCorpus& corpus) {
  std::ostringstream out;
  ABSL_RETURN_IF_ERROR(SerializeMcorpus(corpus, &out));
  return out.str();
}

}  // namespace mecari
