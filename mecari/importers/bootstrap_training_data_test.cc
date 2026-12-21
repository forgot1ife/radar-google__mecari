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

#include "absl/status/status_matchers.h"
#include "gloop/util/task/status_matchers.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "mecari/corpus.pb.h"
#include "mecari/pron_type.h"
#include "mecari/testing/parse_text_proto.h"
#include "protobuf-matchers/protocol-buffer-matchers.h"

namespace mecari::import {
namespace {

using ::mecari::ParseTextProtoOrDie;
using ::protobuf_matchers::EqualsProto;

TEST(MarkNumberTokensAsLiteralTest, MergesValidDigitSeparatorGroups) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "1"
      pron_parts { pron: "わん" }
    }
    tokens { surface: "," }
    tokens { surface: "000" }
  )pb");
  ABSL_ASSERT_OK(MarkNumberTokensAsLiteral(&sentence));
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "1,000"
                  pron_parts { pron: "*" }
                  token_type: LITERAL
                }
              )pb"));
}

TEST(MarkNumberTokensAsLiteralTest, MergesPotentialDecimal) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "F2"
      pron_parts { pron: "えふつー" }
    }
    tokens {
      surface: "."
      pron_parts { pron: "*" }
      token_type: LITERAL
    }
    tokens {
      surface: "8"
      pron_parts { pron: "*" }
      token_type: LITERAL
    }
  )pb");
  ABSL_ASSERT_OK(MarkNumberTokensAsLiteral(&sentence));
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "F2.8"
                  pron_parts { pron: "*" }
                  token_type: LITERAL
                }
              )pb"));
}

TEST(MarkNumberTokensAsLiteralTest, DoesNotMergeInvalidDigitSeparatorGroups) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "1"
      pron_parts { pron: "わん" }
    }
    tokens { surface: "," }
    tokens { surface: "0" }
  )pb");
  ABSL_ASSERT_OK(MarkNumberTokensAsLiteral(&sentence));
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "1"
                  pron_parts { pron: "*" }
                  token_type: LITERAL
                }
                tokens { surface: "," }
                tokens {
                  surface: "0"
                  pron_parts { pron: "*" }
                  token_type: LITERAL
                })pb"));
}

TEST(MarkNumberTokensAsLiteralTest, MergesKanjiNumber) {
  // 1万4,574人
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens { surface: "1" }
    tokens { surface: "万" }
    tokens { surface: "4" }
    tokens { surface: "," }
    tokens { surface: "574" }
    tokens { surface: "人" }
  )pb");
  ABSL_ASSERT_OK(MarkNumberTokensAsLiteral(&sentence));
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "1万4,574"
                  pron_parts { pron: "*" }
                  token_type: LITERAL
                }
                tokens { surface: "人" }
              )pb"));
}

TEST(MarkNumberTokensAsLiteralTest, MergesKanjiNumberWithQuantity) {
  // 8億4,000万
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens { surface: "8" }
    tokens { surface: "億" }
    tokens { surface: "4" }
    tokens { surface: "," }
    tokens { surface: "000" }
    tokens { surface: "万" }
  )pb");
  ABSL_ASSERT_OK(MarkNumberTokensAsLiteral(&sentence));
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "8億4,000万"
                  pron_parts { pron: "*" }
                  token_type: LITERAL
                }
              )pb"));
}

TEST(MarkNumberTokensAsLiteralTest, MergesDecimal) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens { surface: "2" }
    tokens { surface: "." }
    tokens { surface: "5" }
  )pb");
  ABSL_ASSERT_OK(MarkNumberTokensAsLiteral(&sentence));
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "2.5"
                  pron_parts { pron: "*" }
                  token_type: LITERAL
                }
              )pb"));
}

TEST(MarkNumberTokensAsLiteralTest, MergesMultiple) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens { surface: "2" }
    tokens { surface: "." }
    tokens { surface: "5" }
    tokens { surface: "3" has_preceding_space: true }
    tokens { surface: "," }
    tokens { surface: "000" }
  )pb");
  ABSL_ASSERT_OK(MarkNumberTokensAsLiteral(&sentence));
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "2.5"
                  pron_parts { pron: "*" }
                  token_type: LITERAL
                }
                tokens {
                  surface: "3,000"
                  pron_parts { pron: "*" }
                  token_type: LITERAL
                  has_preceding_space: true
                }
              )pb"));
}

TEST(MarkForeignAffixAsLiteralTest, Works) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "z'"
      pron_parts { pron: "*" }
      token_type: LITERAL
    }
    tokens {
      surface: "haus"
      pron_parts { pron: "はうす" }
    }
  )pb");
  ABSL_ASSERT_OK(MarkForeignAffixAsLiteral(&sentence));
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "z'"
                  pron_parts { pron: "*" }
                  token_type: LITERAL
                }
                tokens {
                  surface: "haus"
                  pron_parts { pron: "*" }
                  token_type: LITERAL
                }
              )pb"));
}

TEST(BootstrapTrainingDataTest, FixOriFuriHomographTest) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "猛烈な雨"
      pron_parts { pron: "もーれつなあめ" }
    }
    tokens {
      surface: "が"
      pron_parts { pron: "が" }
    }
    tokens {
      surface: "降り"
      pron_parts { pron: "おり" }
    }
  )pb");
  ABSL_ASSERT_OK(FixOriFuriHomograph(&sentence));
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "猛烈な雨"
                  pron_parts { pron: "もーれつなあめ" }
                }
                tokens {
                  surface: "が"
                  pron_parts { pron: "が" }
                }
                tokens {
                  surface: "降り"
                  pron_parts { pron: "ふり" }
                }
              )pb"));
}

TEST(BootstrapTrainingDataTest, FixAtoKaraHomographTest) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "後"
      pron_parts { pron: "ご" }
    }
    tokens {
      surface: "から"
      pron_parts { pron: "から" }
    }
  )pb");
  ABSL_ASSERT_OK(FixAtoKaraHomograph(sentence));
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "後"
                  pron_parts { pron: "あと" }
                }
                tokens {
                  surface: "から"
                  pron_parts { pron: "から" }
                }
              )pb"));
}

TEST(BootstrapTrainingDataTest, FixNhkPronTest) {
  const AnnotatedSentence input = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "NHK"
      pron_parts { pron: "えぬえいちけー" lex_accent_type: 5 }
    }
    tokens {
      surface: "NHK"
      pron_parts { pron: "えぬえいちけい" }
    }
    tokens {
      surface: "nhk"
      pron_parts { pron: "えぬえーちけー" }
    }
    tokens {
      surface: "NHKニュース"
      pron_parts { pron: "えぬえーちけいにゅーす" }
    }
    tokens { surface: "NHK" }
  )pb");

  {
    AnnotatedSentence sentence = input;
    ABSL_ASSERT_OK(FixNhkPron(PronType::kProns, &sentence));
    EXPECT_THAT(sentence, EqualsProto(R"pb(
                  tokens {
                    surface: "NHK"
                    pron_parts { pron: "えぬえちけー" }
                  }
                  tokens {
                    surface: "NHK"
                    pron_parts { pron: "えぬえちけー" }
                  }
                  tokens {
                    surface: "nhk"
                    pron_parts { pron: "えぬえちけー" }
                  }
                  tokens {
                    surface: "NHKニュース"
                    pron_parts { pron: "えぬえちけーにゅーす" }
                  }
                  tokens { surface: "NHK" }
                )pb"));
  }

  {
    AnnotatedSentence sentence = input;
    ABSL_ASSERT_OK(FixNhkPron(PronType::kReadings, &sentence));
    EXPECT_THAT(sentence, EqualsProto(R"pb(
                  tokens {
                    surface: "NHK"
                    pron_parts { pron: "えぬえちけい" }
                  }
                  tokens {
                    surface: "NHK"
                    pron_parts { pron: "えぬえちけい" }
                  }
                  tokens {
                    surface: "nhk"
                    pron_parts { pron: "えぬえちけい" }
                  }
                  tokens {
                    surface: "NHKニュース"
                    pron_parts { pron: "えぬえちけいにゅーす" }
                  }
                  tokens { surface: "NHK" }
                )pb"));
  }
}

TEST(BootstrapTrainingDataTest, MarkAsciiAsLiteralAsLiteralTest) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "DX"
      pron_parts { pron: "でらっくす" }
    }
  )pb");
  ABSL_ASSERT_OK(MarkAsciiAsLiteral(&sentence));
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "DX"
                  pron_parts { pron: "*" }
                  token_type: LITERAL
                }
              )pb"));
}

TEST(BootstrapTrainingDataTest, FullProcessingTest) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens { surface: "1" }
    tokens { surface: "兆" }
    tokens { surface: "1000" }
    tokens { surface: "億" }
    tokens { surface: "ドル" }
    tokens {
      surface: "am"
      pron_parts { pron: "えーえむ" }
      has_preceding_space: true
    }
    tokens { surface: "3" }
    tokens {
      surface: ":"
      pron_parts { pron: "*" }
      token_type: LITERAL
    }
    tokens { surface: "00" }
    tokens { surface: "、" }
    tokens { surface: "3" }
    tokens {
      surface: "階"
      pron_parts { pron: "かい" }
    }
  )pb");
  ABSL_ASSERT_OK(ApplyBootstrapDataFixes(PronType::kProns, &sentence));
  ABSL_ASSERT_OK(RemoveTokensWithEmptySurface(&sentence));
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "1兆1000億"
                  pron_parts { pron: "*" }
                  token_type: LITERAL
                }
                tokens { surface: "ドル" }
                tokens {
                  surface: "am3:00"
                  has_preceding_space: true
                  pron_parts { pron: "*" }
                  token_type: LITERAL
                }
                tokens { surface: "、" }
                tokens {
                  surface: "3"
                  pron_parts { pron: "さん" }
                }
                tokens {
                  surface: "階"
                  pron_parts { pron: "がい" }
                }
              )pb"));
}

}  // namespace
}  // namespace mecari::import
