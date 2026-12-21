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

#include <sstream>
#include <string>

#include "absl/status/status_matchers.h"
#include "gloop/util/task/status_matchers.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "mecari/corpus.pb.h"
#include "mecari/testing/parse_text_proto.h"
#include "protobuf-matchers/protocol-buffer-matchers.h"

namespace mecari {
namespace {

using ::mecari::ParseTextProtoOrDie;
using ::protobuf_matchers::EqualsProto;

TEST(ParseMcorpusTest, PronOnlyWithComments) {
  TrainingCorpus corpus;
  constexpr char kMcorpus[] = R"(
# comment

Six{しっくす}-{}Gun{がん} \({sil-s}2013{にせん じゅー さん}\){sil-s} # inline
)";
  ABSL_ASSERT_OK(
      ParseMcorpus(kMcorpus, /*add_line_summary=*/true, "basic-test", &corpus));
  EXPECT_THAT(corpus, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "Six"
                    pron_parts { pron: "しっくす" }
                    summary: "basic-test:4"
                  }
                  tokens {
                    surface: "-"
                    pron_parts { pron: "∅" }
                  }
                  tokens {
                    surface: "Gun"
                    pron_parts { pron: "がん" }
                  }
                  tokens {
                    surface: "("
                    pron_parts { pron: "sil-s" }
                    has_preceding_space: true
                  }
                  tokens {
                    surface: "2013"
                    pron_parts { pron: "にせん" }
                    pron_parts { pron: "じゅー" }
                    pron_parts { pron: "さん" }
                  }
                  tokens {
                    surface: ")"
                    pron_parts { pron: "sil-s" }
                  }
                }
              )pb"));
}

TEST(ParseMcorpusTest, WithPitchAccents) {
  TrainingCorpus corpus;
  constexpr char kMcorpus[] = "箸(^は!し)です(です)!{sil}";
  ABSL_ASSERT_OK(
      ParseMcorpus(kMcorpus, /*add_line_summary=*/true, "basic-test", &corpus));
  EXPECT_THAT(corpus, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "箸"
                    pron_parts {
                      pron: "はし"
                      accent { begin_group: true type: 1 }
                    }
                    summary: "basic-test:1"
                  }
                  tokens {
                    surface: "です"
                    pron_parts {
                      pron: "です"
                      accent {}
                    }
                  }
                  tokens {
                    surface: "!"
                    pron_parts { pron: "sil" }
                    token_type: COMPOUND
                  }
                }
              )pb"));
}

TEST(ParseMcorpusTest, Unannotated) {
  TrainingCorpus corpus;
  constexpr char kMcorpus[] = "[『]{sil}ハインツ[・]{}マーラー[』!]{sil}";
  ABSL_ASSERT_OK(
      ParseMcorpus(kMcorpus, /*add_line_summary=*/true, "basic-test", &corpus));
  EXPECT_THAT(corpus, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "『"
                    pron_parts { pron: "sil" }
                    token_type: COMPOUND
                    summary: "basic-test:1"
                  }
                  tokens {
                    surface: "ハインツ"
                    pron_parts { pron: "*" }
                    token_type: LITERAL
                  }
                  tokens {
                    surface: "・"
                    pron_parts { pron: "∅" }
                  }
                  tokens {
                    surface: "マーラー"
                    pron_parts { pron: "*" }
                    token_type: LITERAL
                  }
                  tokens {
                    surface: "』!"
                    pron_parts { pron: "sil" }
                    token_type: COMPOUND
                  }
                }
              )pb"));
}

TEST(ParseMcorpusTest, UnannotatedFollowedBySpaceAndExplicit) {
  TrainingCorpus corpus;
  ABSL_ASSERT_OK(
      ParseMcorpus("☆ [-]{sil-s}\n", /*add_line_summary=*/false, "", &corpus));
  EXPECT_THAT(corpus, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "☆"
                    pron_parts { pron: "*" }
                    token_type: LITERAL
                  }
                  tokens {
                    surface: "-"
                    pron_parts { pron: "sil-s" }
                    has_preceding_space: true
                  }
                }
              )pb"));
}

TEST(ParseMcorpusTest, ExplicitAnnotatedWithSpaceInBetween) {
  TrainingCorpus corpus;
  ABSL_ASSERT_OK(ParseMcorpus("[a]{sil} [b]{sil}", /*add_line_summary=*/false,
                              "", &corpus));
  EXPECT_THAT(corpus, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "a"
                    pron_parts { pron: "sil" }
                    token_type: COMPOUND
                  }
                  tokens {
                    surface: "b"
                    pron_parts { pron: "sil" }
                    has_preceding_space: true
                    token_type: COMPOUND
                  }
                }
              )pb"));
}

TEST(ParseMcorpusTest, PrecededByCompoundSil) {
  TrainingCorpus corpus;
  ABSL_ASSERT_OK(ParseMcorpus("[-]{sil} [テロップ](^て!ろっぷ)",
                              /*add_line_summary=*/false, "", &corpus));
  EXPECT_THAT(corpus, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "-"
                    pron_parts { pron: "sil" }
                    token_type: COMPOUND
                  }
                  tokens {
                    surface: "テロップ"
                    pron_parts {
                      pron: "てろっぷ"
                      accent { begin_group: true type: 1 }
                    }
                    has_preceding_space: true
                  }
                }
              )pb"));
}

TEST(SerializeMcorpusTest, BasicTest) {
  const TrainingCorpus corpus = ParseTextProtoOrDie(R"textproto(
                sentences {
                  tokens {
                    surface: "Six"
                    pron_parts { pron: "しっくす" }
                    summary: "basic-test:4"
                  }
                  tokens {
                    surface: "-"
                    pron_parts { pron: "∅" }
                  }
                  tokens {
                    surface: "Gun"
                    pron_parts { pron: "がん" }
                  }
                  tokens {
                    surface: "("
                    pron_parts { pron: "sil-s" }
                    has_preceding_space: true
                  }
                  tokens {
                    surface: "2013"
                    pron_parts { pron: "にせん" }
                    pron_parts { pron: "じゅー" }
                    pron_parts { pron: "さん" }
                  }
                  tokens {
                    surface: ")"
                    pron_parts { pron: "sil-s" }
                  }
                }
                sentences {
                  tokens {
                    surface: "箸"
                    pron_parts {
                      pron: "はし"
                      accent { begin_group: true type: 1 }
                    }
                    summary: "basic-test:1"
                  }
                  tokens {
                    surface: "です"
                    pron_parts {
                      pron: "です"
                      accent {}
                    }
                  }
                  tokens {
                    surface: "!"
                    pron_parts { pron: "sil" }
                    token_type: COMPOUND
                  }
                }
                sentences {
                  tokens {
                    surface: "Six"
                    pron_parts { pron: "しっくす" }
                    summary: "basic-test:4"
                  }
                  tokens {
                    surface: "-"
                    pron_parts { pron: "∅" }
                  }
                  tokens {
                    surface: "Gun"
                    pron_parts { pron: "がん" }
                  }
                  tokens {
                    surface: "("
                    pron_parts { pron: "sil-s" }
                    has_preceding_space: true
                  }
                  tokens {
                    surface: "2013"
                    pron_parts { pron: "にせん" }
                    pron_parts { pron: "じゅー" }
                    pron_parts { pron: "さん" }
                  }
                  tokens {
                    surface: ")"
                    pron_parts { pron: "sil-s" }
                  }
                }
              )textproto");
  std::ostringstream out;
  ABSL_ASSERT_OK(SerializeMcorpus(corpus, &out));
  EXPECT_EQ(out.str(), R"(# basic-test:4
Six{しっくす}-{}Gun{がん} \({sil-s}2013{にせん じゅー さん}\){sil-s}

# basic-test:1
箸(^は!し)です(です)!{sil}

# basic-test:4
Six{しっくす}-{}Gun{がん} \({sil-s}2013{にせん じゅー さん}\){sil-s}
)");
}

TEST(SerializeMcorpusLineTest, UnknownPron) {
  const AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "☆"
      pron_parts { pron: "*" }
    }
    tokens {
      surface: "-"
      pron_parts { pron: "sil-s" }
      has_preceding_space: true
    }
  )pb");
  ABSL_ASSERT_OK_AND_ASSIGN(const std::string out,
                            SerializeMcorpusLine(sentence));
  EXPECT_EQ(out, "☆ [-]{sil-s}\n");
}

TEST(SerializeMcorpusLineTest, UnannotatedPron) {
  const AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens { surface: "Test" token_type: COMPOUND }
  )pb");
  ABSL_ASSERT_OK_AND_ASSIGN(const std::string out,
                            SerializeMcorpusLine(sentence));
  EXPECT_EQ(out, "Test\n");
}

TEST(SerializeMcorpusLineTest, MinimalExplicitSpans) {
  const AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "平均"
      pron_parts { pron: "へーきん" }
    }
    tokens {
      surface: "年齢"
      pron_parts { pron: "ねんれー" }
    }
    tokens {
      surface: "八十歳"
      pron_parts { pron: "*" }
      token_type: LITERAL
    }
    tokens {
      surface: "の"
      pron_parts { pron: "の" }
    }
    tokens {
      surface: "男性"
      pron_parts { pron: "だんせー" }
      has_preceding_space: true
    }
    tokens {
      surface: "。"
      pron_parts { pron: "*" }
      token_type: LITERAL
    }
  )pb");
  ABSL_ASSERT_OK_AND_ASSIGN(const std::string out,
                            SerializeMcorpusLine(sentence));
  EXPECT_EQ(out,
            "平均{へーきん}年齢{ねんれー}八十歳[の]{の} 男性{だんせー}。\n");

  TrainingCorpus round_tripped;
  ABSL_ASSERT_OK(
      ParseMcorpus(out, /*add_line_summary=*/false, "", &round_tripped));
  ASSERT_EQ(round_tripped.sentences_size(), 1);
  EXPECT_THAT(round_tripped.sentences(0), EqualsProto(sentence));
}

TEST(SerializeMcorpusLineTest, MinimalExplicitSpansWithEmptySurfaceAndAccent) {
  {
    const AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
      tokens {
        surface: "a"
        pron_parts { pron: "えー" }
      }
      tokens {
        surface: ""
        pron_parts { pron: "あ" }
        has_preceding_space: true
      }
      tokens {
        surface: "b"
        pron_parts { pron: "びー" }
      }
    )pb");
    ABSL_ASSERT_OK_AND_ASSIGN(const std::string out,
                              SerializeMcorpusLine(sentence));
    EXPECT_EQ(out, "a{えー} []{あ}b{びー}\n");

    TrainingCorpus round_tripped;
    ABSL_ASSERT_OK(
        ParseMcorpus(out, /*add_line_summary=*/false, "", &round_tripped));
    ASSERT_EQ(round_tripped.sentences_size(), 1);
    EXPECT_THAT(round_tripped.sentences(0), EqualsProto(sentence));
  }

  {
    const AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
      tokens {
        surface: "平均"
        pron_parts {
          pron: "へーきん"
          accent { begin_group: true }
        }
      }
      tokens {
        surface: "八十歳"
        pron_parts { pron: "*" }
        token_type: LITERAL
      }
      tokens {
        surface: "の"
        pron_parts { pron: "の" }
      }
      tokens {
        surface: "男性"
        pron_parts {
          pron: "だんせー"
          accent { begin_group: true type: 1 }
        }
        has_preceding_space: true
      }
      tokens {
        surface: "。"
        pron_parts { pron: "*" }
        token_type: LITERAL
      }
    )pb");
    ABSL_ASSERT_OK_AND_ASSIGN(const std::string out,
                              SerializeMcorpusLine(sentence));
    EXPECT_EQ(out, "平均(^へーきん)八十歳[の]{の} 男性(^だ!んせー)。\n");

    TrainingCorpus round_tripped;
    ABSL_ASSERT_OK(
        ParseMcorpus(out, /*add_line_summary=*/false, "", &round_tripped));
    ASSERT_EQ(round_tripped.sentences_size(), 1);
    EXPECT_THAT(round_tripped.sentences(0), EqualsProto(sentence));
  }
}

}  // namespace
}  // namespace mecari
