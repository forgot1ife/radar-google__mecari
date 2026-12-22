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

#include "mecari/corpus/resegment_sentence.h"

#include "absl/status/status_matchers.h"
#include "gloop/util/task/status_matchers.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "mecari/corpus.pb.h"
#include "mecari/japanese_analyzer_linear.h"
#include "mecari/japanese_analyzer_linear_file_loader.h"
#include "mecari/japanese_lattice_mecari.h"
#include "mecari/testing/get_runfiles_dir.h"
#include "mecari/testing/parse_text_proto.h"
#include "protobuf-matchers/protocol-buffer-matchers.h"

namespace mecari {
namespace {

using ::mecari::ParseTextProtoOrDie;
using ::protobuf_matchers::EqualsProto;

constexpr char kTestModelPath[] = "mecari/mecari/corpus/testdata/test.model";

const JapaneseAnalyzerLinear<JapaneseLatticeMecari>& TestAnalyzer() {
  static const auto* const kAnalyzer =
      new JapaneseAnalyzerLinear<JapaneseLatticeMecari>(
          LoadJapaneseAnalyzerLinear(
              ::mecari::testing::GetDataDependencyFilepath(kTestModelPath)));
  return *kAnalyzer;
}

TEST(ResegmentSentenceTest, Basic) {
  const AnnotatedSentence input_sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "Drカー"
      pron_parts {
        pron: "どくたー"
        accent { begin_group: true }
      }
      pron_parts {
        pron: "かー"
        accent { type: 1 }
      }
    }
  )pb");
  TrainingCorpus output, failed;
  ABSL_ASSERT_OK(ResegmentSentence(TestAnalyzer(), input_sentence, "",
                                   /*fallback_without_accents=*/false, &output,
                                   &failed));
  EXPECT_THAT(output, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "Dr"
                    pron_parts {
                      pron: "どくたー"
                      lex_accent_type: 1
                      accent { begin_group: true }
                    }
                    summary: "Drカー:^どくたー >か!ー"
                  }
                  tokens {
                    surface: "カー"
                    pron_parts {
                      pron: "かー"
                      lex_accent_type: 1
                      accent { type: 1 }
                    }
                  }
                }
              )pb"));
  EXPECT_THAT(failed, EqualsProto(R"pb()pb"));
}

TEST(ResegmentSentenceTest, Basic2) {
  const AnnotatedSentence input_sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "Drカー"
      pron_parts {
        pron: "どくたー"
        accent { begin_group: true type: 3 }
      }
      pron_parts {
        pron: "かー"
        accent {}
      }
    }
  )pb");
  TrainingCorpus output, failed;
  ABSL_ASSERT_OK(ResegmentSentence(TestAnalyzer(), input_sentence, "",
                                   /*fallback_without_accents=*/false, &output,
                                   &failed));
  EXPECT_THAT(output, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "Dr"
                    pron_parts {
                      pron: "どくたー"
                      lex_accent_type: 1
                      accent { begin_group: true type: 3 }
                    }
                    summary: "Drカー:^どくた!ー >かー"
                  }
                  tokens {
                    surface: "カー"
                    pron_parts {
                      pron: "かー"
                      lex_accent_type: 1
                      accent {}
                    }
                  }
                }
              )pb"));
  EXPECT_THAT(failed, EqualsProto(R"pb()pb"));
}

TEST(ResegmentSentenceTest, OovEmptyPronEmitsLiteralToken) {
  const AnnotatedSentence input_sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "Dr"
      pron_parts { pron: "どくたー" }
    }
    tokens {
      surface: "†"
      pron_parts { pron: "∅" }
    }
    tokens {
      surface: "‡"
      pron_parts { pron: "∅" }
    }
    tokens {
      surface: "カー"
      pron_parts { pron: "かー" }
    }
  )pb");
  TrainingCorpus output, failed;
  ABSL_ASSERT_OK(ResegmentSentence(TestAnalyzer(), input_sentence, "",
                                   /*fallback_without_accents=*/false, &output,
                                   &failed));
  EXPECT_THAT(output, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "Dr"
                    pron_parts { pron: "どくたー" lex_accent_type: 1 }
                    summary: "Dr†‡カー:どくたー ∅ ∅ かー"
                  }
                  tokens {
                    surface: "†‡"
                    pron_parts { pron: "*" }
                    token_type: LITERAL
                  }
                  tokens {
                    surface: "カー"
                    pron_parts { pron: "かー" lex_accent_type: 1 }
                  }
                }
              )pb"));
  EXPECT_THAT(failed, EqualsProto(R"pb()pb"));
}

TEST(ResegmentSentenceTest, OovImplicitEmptyPronInCompoundEmitsLiteralToken) {
  const AnnotatedSentence input_sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "Dr†カー"
      pron_parts { pron: "どくたー" }
      pron_parts { pron: "かー" }
    }
  )pb");
  TrainingCorpus output, failed;
  ABSL_ASSERT_OK(ResegmentSentence(TestAnalyzer(), input_sentence, "",
                                   /*fallback_without_accents=*/false, &output,
                                   &failed));
  EXPECT_THAT(output, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "Dr"
                    pron_parts { pron: "どくたー" lex_accent_type: 1 }
                    summary: "Dr†カー:どくたー かー"
                  }
                  tokens {
                    surface: "†"
                    pron_parts { pron: "*" }
                    token_type: LITERAL
                  }
                  tokens {
                    surface: "カー"
                    pron_parts { pron: "かー" lex_accent_type: 1 }
                  }
                }
              )pb"));
  EXPECT_THAT(failed, EqualsProto(R"pb()pb"));
}

TEST(ResegmentSentenceTest, DictionaryEmptyPronStaysToken) {
  const AnnotatedSentence input_sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "Dr"
      pron_parts { pron: "どくたー" }
    }
    tokens {
      surface: "・"
      pron_parts { pron: "∅" }
    }
    tokens {
      surface: "カー"
      pron_parts { pron: "かー" }
    }
  )pb");
  TrainingCorpus output, failed;
  ABSL_ASSERT_OK(ResegmentSentence(TestAnalyzer(), input_sentence, "",
                                   /*fallback_without_accents=*/false, &output,
                                   &failed));
  EXPECT_THAT(output, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "Dr"
                    pron_parts { pron: "どくたー" lex_accent_type: 1 }
                    summary: "Dr・カー:どくたー ∅ かー"
                  }
                  tokens {
                    surface: "・"
                    pron_parts { pron: "∅" }
                  }
                  tokens {
                    surface: "カー"
                    pron_parts { pron: "かー" lex_accent_type: 1 }
                  }
                }
              )pb"));
  EXPECT_THAT(failed, EqualsProto(R"pb()pb"));
}

TEST(ResegmentSentenceTest, FailedEmptyPronCompoundStillFails) {
  const AnnotatedSentence input_sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "Drカー"
      pron_parts { pron: "∅" }
    }
  )pb");
  TrainingCorpus output, failed;
  ABSL_ASSERT_OK(ResegmentSentence(TestAnalyzer(), input_sentence, "",
                                   /*fallback_without_accents=*/false, &output,
                                   &failed));
  EXPECT_THAT(output, EqualsProto(R"pb()pb"));
  EXPECT_THAT(failed, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "Drカー"
                    pron_parts { pron: "∅" }
                    token_type: COMPOUND
                    eos: true
                    summary: "!error_compound_node:Drカー:∅"
                  }
                }
              )pb"));
}

TEST(ResegmentSentenceTest, AnnotationInsertedEmptyPronStaysToken) {
  const AnnotatedSentence input_sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "Dr"
      pron_parts { pron: "∅" }
    }
  )pb");
  TrainingCorpus output, failed;
  ABSL_ASSERT_OK(ResegmentSentence(TestAnalyzer(), input_sentence, "",
                                   /*fallback_without_accents=*/false, &output,
                                   &failed));
  EXPECT_THAT(output, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "Dr"
                    pron_parts { pron: "∅" }
                    summary: "Dr:∅"
                  }
                }
              )pb"));
  EXPECT_THAT(failed, EqualsProto(R"pb()pb"));
}

}  // namespace
}  // namespace mecari
