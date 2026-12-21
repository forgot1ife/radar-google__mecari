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

#include "absl/status/status.h"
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

TEST(FixupCorpusPronsTest, FixNonHiraganaInProns) {
  TrainingCorpus corpus = ParseTextProtoOrDie(R"pb(
    sentences {
      tokens {
        surface: "ペン"
        pron_parts { pron: "ぺん" }
      }
      tokens {
        surface: "ベル"
        pron_parts { pron: "ベる" }
      }
      tokens {
        surface: "ペー"
        pron_parts { pron: "ペ－―" }
      }
    }
  )pb");
  FixNonHiraganaInProns(corpus);
  EXPECT_THAT(corpus, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "ペン"
                    pron_parts { pron: "ぺん" }
                  }
                  tokens {
                    surface: "ベル"
                    pron_parts { pron: "べる" }
                  }
                  tokens {
                    surface: "ペー"
                    pron_parts { pron: "ぺーー" }
                  }
                }
              )pb"));
}

TEST(FixupCorpusPronsTest, MergeBasicElongationAndYoon) {
  TrainingCorpus corpus = ParseTextProtoOrDie(R"pb(
    sentences {
      tokens {
        surface: "ちゅ"
        pron_parts { pron: "ちゅ" }
      }
      tokens {
        surface: "うに"
        pron_parts { pron: "ーに" }
      }
      tokens {
        surface: "ハツラツ"
        pron_parts { pron: "はつらつ" }
      }
      tokens {
        surface: "ぅ"
        pron_parts { pron: "ぅ" }
        has_preceding_space: true
      }
    }
  )pb");
  ABSL_ASSERT_OK(MergePronsStartingWithYoon(corpus));
  EXPECT_THAT(corpus, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "ちゅうに"
                    pron_parts { pron: "ちゅーに" }
                  }
                  tokens {
                    surface: "ハツラツ ぅ"
                    pron_parts { pron: "はつらつぅ" }
                  }
                }
              )pb"));
}

TEST(FixupCorpusPronsTest, MergeConsecutiveYoonTokens) {
  TrainingCorpus corpus = ParseTextProtoOrDie(R"pb(
    sentences {
      tokens {
        surface: "き"
        pron_parts {
          pron: "き"
          accent { begin_group: true }
        }
      }
      tokens {
        surface: "ゃ"
        pron_parts { pron: "ゃ" }
      }
      tokens {
        surface: "ー"
        pron_parts {
          pron: "ー"
          accent { type: 1 }
        }
      }
    }
  )pb");
  ABSL_ASSERT_OK(MergePronsStartingWithYoon(corpus));
  EXPECT_THAT(corpus, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "きゃー"
                    pron_parts {
                      pron: "きゃー"
                      accent { begin_group: true type: 2 }
                    }
                  }
                }
              )pb"));
}

TEST(FixupCorpusPronsTest, MergeCoalescedAndNonCoalescedYoonAccents) {
  TrainingCorpus corpus = ParseTextProtoOrDie(R"pb(
    sentences {
      # Coalesces き + ゃ -> きゃ (1 mora), down-pitch stays on mora 1.
      tokens {
        surface: "き"
        pron_parts {
          pron: "き"
          lex_accent_type: 1
          accent { begin_group: true }
        }
      }
      tokens {
        surface: "ゃ"
        pron_parts {
          pron: "ゃ"
          accent { type: 1 }
        }
      }
    }
    sentences {
      # Coalesces あき + ゃく -> あきゃく (3 moras), down-pitch on く = mora 3.
      tokens {
        surface: "あき"
        pron_parts {
          pron: "あき"
          accent { begin_group: true }
        }
      }
      tokens {
        surface: "ゃく"
        pron_parts {
          pron: "ゃく"
          accent { type: 2 }
        }
      }
    }
    sentences {
      # Does not coalesce after っ: きっ + ゃ -> きっゃ (3 moras), mora 3.
      tokens {
        surface: "きっ"
        pron_parts {
          pron: "きっ"
          accent { begin_group: true }
        }
      }
      tokens {
        surface: "ゃ"
        pron_parts {
          pron: "ゃ"
          accent { type: 1 }
        }
      }
    }
    sentences {
      # Does not coalesce elongation: ちゅ + ーに -> ちゅーに (3 moras), mora 3.
      tokens {
        surface: "ちゅ"
        pron_parts {
          pron: "ちゅ"
          accent { begin_group: true }
        }
      }
      tokens {
        surface: "うに"
        pron_parts {
          pron: "ーに"
          accent { type: 2 }
        }
      }
    }
  )pb");
  ABSL_ASSERT_OK(MergePronsStartingWithYoon(corpus));
  EXPECT_THAT(corpus, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "きゃ"
                    pron_parts {
                      pron: "きゃ"
                      accent { begin_group: true type: 1 }
                    }
                  }
                }
                sentences {
                  tokens {
                    surface: "あきゃく"
                    pron_parts {
                      pron: "あきゃく"
                      accent { begin_group: true type: 3 }
                    }
                  }
                }
                sentences {
                  tokens {
                    surface: "きっゃ"
                    pron_parts {
                      pron: "きっゃ"
                      accent { begin_group: true type: 3 }
                    }
                  }
                }
                sentences {
                  tokens {
                    surface: "ちゅうに"
                    pron_parts {
                      pron: "ちゅーに"
                      accent { begin_group: true type: 3 }
                    }
                  }
                }
              )pb"));
}

TEST(FixupCorpusPronsTest, MergePreservesOtherPronPartsOnMultiPartTokens) {
  TrainingCorpus corpus = ParseTextProtoOrDie(R"pb(
    sentences {
      tokens {
        surface: "2013"
        pron_parts { pron: "にせん" }
        pron_parts { pron: "じゅー" }
        pron_parts { pron: "さん" }
      }
      tokens {
        surface: "ー"
        pron_parts { pron: "ー" }
      }
    }
    sentences {
      tokens {
        surface: "ちゅ"
        pron_parts {
          pron: "ちゅ"
          accent { begin_group: true }
        }
      }
      tokens {
        surface: "うにあ"
        pron_parts { pron: "ーに" }
        pron_parts {
          pron: "あ"
          accent { begin_group: true type: 1 }
        }
      }
    }
  )pb");
  ABSL_ASSERT_OK(MergePronsStartingWithYoon(corpus));
  EXPECT_THAT(corpus, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "2013ー"
                    pron_parts { pron: "にせん" }
                    pron_parts { pron: "じゅー" }
                    pron_parts { pron: "さんー" }
                  }
                }
                sentences {
                  tokens {
                    surface: "ちゅうにあ"
                    pron_parts {
                      pron: "ちゅーに"
                      accent { begin_group: true }
                    }
                    pron_parts {
                      pron: "あ"
                      accent { begin_group: true type: 1 }
                    }
                  }
                }
              )pb"));
}

TEST(FixupCorpusPronsTest, SkipsInvalidPrecedingTokens) {
  TrainingCorpus corpus = ParseTextProtoOrDie(R"pb(
    sentences {
      # Leading yoon token has no prev.
      tokens {
        surface: "ぅ"
        pron_parts { pron: "ぅ" }
      }
      # Preceded by LITERAL.
      tokens {
        surface: "、"
        pron_parts { pron: "*" }
        token_type: LITERAL
      }
      tokens {
        surface: "ぁ"
        pron_parts { pron: "ぁ" }
      }
      # Preceded by UNK (*).
      tokens {
        surface: "x"
        pron_parts { pron: "*" }
      }
      tokens {
        surface: "ぃ"
        pron_parts { pron: "ぃ" }
      }
      # Preceded by empty pron_parts.
      tokens { surface: "y" }
      tokens {
        surface: "ぇ"
        pron_parts { pron: "ぇ" }
      }
      # Preceded by sil.
      tokens {
        surface: "…"
        pron_parts { pron: "sil" }
      }
      tokens {
        surface: "ぉ"
        pron_parts { pron: "ぉ" }
      }
      # Preceded by ∅.
      tokens {
        surface: "・"
        pron_parts { pron: "∅" }
      }
      tokens {
        surface: "ゃ"
        pron_parts { pron: "ゃ" }
      }
    }
    sentences {
      # Earlier valid merge followed by a skipped yoon token (warning path).
      tokens {
        surface: "あ"
        pron_parts { pron: "あ" }
      }
      tokens {
        surface: "ー"
        pron_parts { pron: "ー" }
      }
      tokens {
        surface: "…"
        pron_parts { pron: "sil" }
      }
      tokens {
        surface: "ぅ"
        pron_parts { pron: "ぅ" }
      }
    }
  )pb");
  ABSL_ASSERT_OK(MergePronsStartingWithYoon(corpus));
  EXPECT_THAT(corpus, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "ぅ"
                    pron_parts { pron: "ぅ" }
                  }
                  tokens {
                    surface: "、"
                    pron_parts { pron: "*" }
                    token_type: LITERAL
                  }
                  tokens {
                    surface: "ぁ"
                    pron_parts { pron: "ぁ" }
                  }
                  tokens {
                    surface: "x"
                    pron_parts { pron: "*" }
                  }
                  tokens {
                    surface: "ぃ"
                    pron_parts { pron: "ぃ" }
                  }
                  tokens { surface: "y" }
                  tokens {
                    surface: "ぇ"
                    pron_parts { pron: "ぇ" }
                  }
                  tokens {
                    surface: "…"
                    pron_parts { pron: "sil" }
                  }
                  tokens {
                    surface: "ぉ"
                    pron_parts { pron: "ぉ" }
                  }
                  tokens {
                    surface: "・"
                    pron_parts { pron: "∅" }
                  }
                  tokens {
                    surface: "ゃ"
                    pron_parts { pron: "ゃ" }
                  }
                }
                sentences {
                  tokens {
                    surface: "あー"
                    pron_parts { pron: "あー" }
                  }
                  tokens {
                    surface: "…"
                    pron_parts { pron: "sil" }
                  }
                  tokens {
                    surface: "ぅ"
                    pron_parts { pron: "ぅ" }
                  }
                }
              )pb"));
}

TEST(FixupCorpusPronsTest, InvalidAccentsReturnError) {
  {
    TrainingCorpus corpus = ParseTextProtoOrDie(R"pb(
      sentences {
        tokens {
          surface: "あ"
          pron_parts {
            pron: "あ"
            accent { begin_group: true }
          }
        }
        tokens {
          surface: "ー"
          pron_parts {
            pron: "ー"
            accent { begin_group: true }
          }
        }
      }
    )pb");
    EXPECT_EQ(MergePronsStartingWithYoon(corpus).code(),
              absl::StatusCode::kInvalidArgument);
  }
  {
    TrainingCorpus corpus = ParseTextProtoOrDie(R"pb(
      sentences {
        tokens {
          surface: "あ"
          pron_parts {
            pron: "あ"
            accent { begin_group: true type: 1 }
          }
        }
        tokens {
          surface: "ー"
          pron_parts {
            pron: "ー"
            accent { type: 1 }
          }
        }
      }
    )pb");
    EXPECT_EQ(MergePronsStartingWithYoon(corpus).code(),
              absl::StatusCode::kInvalidArgument);
  }
  {
    TrainingCorpus corpus = ParseTextProtoOrDie(R"pb(
      sentences {
        tokens {
          surface: "あ"
          pron_parts { pron: "あ" }
        }
        tokens {
          surface: "ー"
          pron_parts {
            pron: "ー"
            accent { type: 1 }
          }
        }
      }
    )pb");
    EXPECT_EQ(MergePronsStartingWithYoon(corpus).code(),
              absl::StatusCode::kInvalidArgument);
  }
}

TEST(FixupCorpusPronsTest, FixNonHiraganaBeforeMergeNormalizesFullwidthDash) {
  TrainingCorpus corpus = ParseTextProtoOrDie(R"pb(
    sentences {
      tokens {
        surface: "ちゅ"
        pron_parts {
          pron: "ちゅ"
          accent { begin_group: true }
        }
      }
      tokens {
        surface: "う"
        pron_parts {
          pron: "－"
          accent { type: 1 }
        }
      }
    }
  )pb");
  FixNonHiraganaInProns(corpus);
  ABSL_ASSERT_OK(MergePronsStartingWithYoon(corpus));
  EXPECT_THAT(corpus, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "ちゅう"
                    pron_parts {
                      pron: "ちゅー"
                      accent { begin_group: true type: 2 }
                    }
                  }
                }
              )pb"));
}

TEST(FixupCorpusPronsTest, StripSummariesClearsAllTokens) {
  TrainingCorpus corpus = ParseTextProtoOrDie(R"pb(
    sentences {
      tokens {
        surface: "あ"
        pron_parts { pron: "あ" }
        summary: "file:1"
      }
      tokens {
        surface: "い"
        pron_parts { pron: "い" }
        summary: "extra"
      }
    }
    sentences {
      tokens {
        surface: "う"
        pron_parts { pron: "う" }
        summary: "file:2"
      }
    }
  )pb");
  StripSummaries(corpus);
  EXPECT_THAT(corpus, EqualsProto(R"pb(
                sentences {
                  tokens {
                    surface: "あ"
                    pron_parts { pron: "あ" }
                  }
                  tokens {
                    surface: "い"
                    pron_parts { pron: "い" }
                  }
                }
                sentences {
                  tokens {
                    surface: "う"
                    pron_parts { pron: "う" }
                  }
                }
              )pb"));
}

}  // namespace
}  // namespace mecari
