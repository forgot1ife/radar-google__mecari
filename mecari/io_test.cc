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

#include "mecari/io.h"

#include <string>

#include "absl/status/status_matchers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "gloop/util/hash/farmhash.h"
#include "gloop/util/task/status_matchers.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "mecari/corpus.pb.h"
#include "mecari/filesystem.h"
#include "mecari/pron_type.h"
#include "mecari/testing/parse_text_proto.h"
#include "protobuf-matchers/protocol-buffer-matchers.h"

#define EXPECT_NOT_OK(expression) \
  EXPECT_THAT(expression, ::testing::Not(::absl_testing::IsOk()))

namespace mecari {
namespace {

using ::mecari::ParseTextProtoOrDie;
using ::protobuf_matchers::EqualsProto;
using ::protobuf_matchers::proto::IgnoringFields;

std::string GetInlineFilename(absl::string_view text) {
  const std::string filename =
      absl::StrCat(::testing::TempDir(), "/",
                   farmhash::farmhashna::Hash64(text.data(), text.size()));
  filesystem::NewWritableFile(filename)->WriteString(text);
  return filename;
}

}  // namespace

namespace {
Token GetTestToken() {
  Token token;
  token.set_surface("京都");
  auto& pron_part = *token.add_pron_parts();
  pron_part.set_pron("きょうと");
  pron_part.add_lex_accent_type(3);
  pron_part.add_lex_accent_type(0);
  pron_part.mutable_accent()->set_begin_group(true);
  pron_part.mutable_accent()->set_type(2);
  token.set_token_type(Token::COMPOUND);
  token.set_lid(2);
  token.set_rid(3);
  token.set_cost(-10);
  token.set_has_preceding_space(true);
  return token;
}
}  // namespace

TEST(IOTest, FromLTSVTest) {
  const Token token = GetTestToken();
  constexpr char kAccentInlineLTSV[] =
      "surface:京都\tpron:^きょう!と\t"
      "has_preceding_space:true\ttoken_type:COMPOUND\t"
      "cost:-10\tlid:2\trid:3";
  Token t;
  ABSL_EXPECT_OK(io::ParseTokenFromLTSV(kAccentInlineLTSV, &t));
  EXPECT_THAT(token, IgnoringFields({"mecari.Token.PronPart.lex_accent_type"},
                                    protobuf_matchers::EqualsProto(t)));
}

TEST(IOTest, TrainingCorpusIOTest) {
  TrainingCorpus training_corpus;

  ABSL_EXPECT_OK(
      io::LoadTrainingCorpusFromFile(GetInlineFilename("surface:a\tpron:A\n"
                                                       "surface:b\tpron:B\n\n"
                                                       "surface:x\tpron:X\n"
                                                       "surface:y\tpron:Y\n"),
                                     &training_corpus));

  const TrainingCorpus expected = ParseTextProtoOrDie(R"doc(
   sentences {
      tokens { surface: "a" pron_parts { pron: "A" } }
      tokens { surface: "b" pron_parts { pron: "B" } }
   }
   sentences {
      tokens { surface: "x" pron_parts { pron: "X" } }
      tokens { surface: "y" pron_parts { pron: "Y" } }
   }
)doc");

  EXPECT_THAT(training_corpus, EqualsProto(expected));

  EXPECT_NOT_OK(io::LoadTrainingCorpusFromFile("", &training_corpus));
}

TEST(IOTest, TrainingCorpusEOSIOTest) {
  TrainingCorpus training_corpus;

  ABSL_EXPECT_OK(io::LoadTrainingCorpusFromFile(
      GetInlineFilename("surface:a\tpron:A\n"
                        "surface:x\tpron:X\teos:true\n"
                        "surface:b\tpron:B\teos:true\n"
                        "surface:c\tpron:C\teos:true\n"),
      &training_corpus));

  const TrainingCorpus expected = ParseTextProtoOrDie(R"doc(
   sentences {
      tokens { surface: "a" pron_parts { pron: "A" } }
      tokens { surface: "x" pron_parts { pron: "X" } eos:true }
   }
   sentences {
      tokens { surface: "b" pron_parts { pron: "B" } eos:true }
   }
   sentences {
      tokens { surface: "c" pron_parts { pron: "C" } eos:true }
   }
)doc");

  EXPECT_THAT(training_corpus, EqualsProto(expected));
}

TEST(IOTest, TextDictionaryProtoIOTest) {
  constexpr char kSrc[] =
      "surface:a\tpron:A\treading:R\n"
      "surface:b\tpron:B\n"
      "surface:x\tpron:X\n"
      "surface:y\tpron:Y\n";

  ABSL_ASSERT_OK_AND_ASSIGN(const auto text_dictionary,
                            io::LoadTextDictionaryFromFile(
                                GetInlineFilename(kSrc), PronType::kProns));
  EXPECT_THAT(text_dictionary, EqualsProto<TextDictionary>(R"pb(
                entries {
                  surface: "a"
                  pron_parts { pron: "A" }
                  reading_parts { pron: "R" }
                }
                entries {
                  surface: "b"
                  pron_parts { pron: "B" }
                }
                entries {
                  surface: "x"
                  pron_parts { pron: "X" }
                }
                entries {
                  surface: "y"
                  pron_parts { pron: "Y" }
                }
              )pb"));

  ABSL_ASSERT_OK_AND_ASSIGN(const auto text_dictionary_reading_as_pron,
                            io::LoadTextDictionaryFromFile(
                                GetInlineFilename(kSrc), PronType::kReadings));
  EXPECT_THAT(text_dictionary_reading_as_pron, EqualsProto<TextDictionary>(R"pb(
                entries {
                  surface: "a"
                  pron_parts { pron: "R" }
                }
                entries {
                  surface: "b"
                  pron_parts { pron: "B" }
                }
                entries {
                  surface: "x"
                  pron_parts { pron: "X" }
                }
                entries {
                  surface: "y"
                  pron_parts { pron: "Y" }
                }
              )pb"));
}

TEST(IOTest, TextDictionaryTenjiKeepsSayIu) {
  constexpr char kSrc[] =
      "surface:言う\tpron:いう\treading:ゆう\n"
      "surface:言う\tpron:ゆー\treading:ゆう\n"
      "surface:言う\tpron:ゆー\n"
      "surface:言う\tpron:ゆー_0\treading:ゆう_0\n"
      "surface:云う\tpron:ゆう\n"
      "surface:いう\tpron:ゆー\treading:ゆう\n"
      "surface:ゆう\tpron:ゆー\treading:ゆう\n"
      "surface:言う\tpron:ゆー て\n"
      "surface:言う\tpron:ゆー\treading:こと\n";

  ABSL_ASSERT_OK_AND_ASSIGN(const auto text_dictionary,
                            io::LoadTextDictionaryFromFile(
                                GetInlineFilename(kSrc), PronType::kTenji));
  EXPECT_THAT(text_dictionary, EqualsProto<TextDictionary>(R"pb(
                entries {
                  surface: "言う"
                  pron_parts { pron: "いう" }
                }
                entries {
                  surface: "言う"
                  pron_parts { pron: "いう" }
                }
                entries {
                  surface: "言う"
                  pron_parts { pron: "いう" }
                }
                entries {
                  surface: "言う"
                  pron_parts { pron: "いう" lex_accent_type: 0 }
                }
                entries {
                  surface: "云う"
                  pron_parts { pron: "いう" }
                }
                entries {
                  surface: "いう"
                  pron_parts { pron: "いう" }
                }
                entries {
                  surface: "ゆう"
                  pron_parts { pron: "ゆー" }
                }
                entries {
                  surface: "言う"
                  pron_parts { pron: "ゆー" }
                  pron_parts { pron: "て" }
                }
                entries {
                  surface: "言う"
                  pron_parts { pron: "こと" }
                }
              )pb"));

  // Non-Tenji modes are unchanged.
  constexpr char kSayYuuSrc[] = "surface:言う\tpron:ゆー\treading:ゆう\n";
  ABSL_ASSERT_OK_AND_ASSIGN(
      const auto prons_dict,
      io::LoadTextDictionaryFromFile(GetInlineFilename(kSayYuuSrc),
                                     PronType::kProns));
  EXPECT_THAT(prons_dict, EqualsProto<TextDictionary>(R"pb(
                entries {
                  surface: "言う"
                  pron_parts { pron: "ゆー" }
                  reading_parts { pron: "ゆう" }
                }
              )pb"));
  ABSL_ASSERT_OK_AND_ASSIGN(
      const auto readings_dict,
      io::LoadTextDictionaryFromFile(GetInlineFilename(kSayYuuSrc),
                                     PronType::kReadings));
  EXPECT_THAT(readings_dict, EqualsProto<TextDictionary>(R"pb(
                entries {
                  surface: "言う"
                  pron_parts { pron: "ゆう" }
                }
              )pb"));
}

}  // namespace mecari
