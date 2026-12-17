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

#include "mecari/corpus/fix_ja_sentence_accents.h"

#include "absl/base/log_severity.h"
#include "absl/log/scoped_mock_log.h"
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
using ::testing::_;

TEST(FixAccentsOnInvalidMoraTest, LeavesValidAccentsUnchanged) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "今日"
      pron_parts {
        pron: "きょー"
        accent { begin_group: true type: 1 }
      }
    }
    tokens {
      surface: "、"
      pron_parts { pron: "sil-m" }
    }
    tokens {
      surface: "席"
      pron_parts {
        pron: "せき"
        accent { begin_group: true type: 0 }
      }
    }
    tokens {
      surface: "。"
      pron_parts { pron: "∅" }
    }
  )pb");
  const AnnotatedSentence expected = sentence;
  FixAccentsOnInvalidMora(&sentence);
  EXPECT_THAT(sentence, EqualsProto(expected));
}

TEST(FixAccentsOnInvalidMoraTest, ShiftsSingleInvalidMora) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "かん"
      pron_parts {
        pron: "かん"
        accent { begin_group: true type: 2 }
      }
    }
    tokens {
      surface: "かー"
      pron_parts {
        pron: "かー"
        accent { begin_group: true type: 2 }
      }
    }
    tokens {
      surface: "かっ"
      pron_parts {
        pron: "かっ"
        accent { begin_group: true type: 2 }
      }
    }
  )pb");
  FixAccentsOnInvalidMora(&sentence);
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "かん"
                  pron_parts {
                    pron: "かん"
                    accent { begin_group: true type: 1 }
                  }
                }
                tokens {
                  surface: "かー"
                  pron_parts {
                    pron: "かー"
                    accent { begin_group: true type: 1 }
                  }
                }
                tokens {
                  surface: "かっ"
                  pron_parts {
                    pron: "かっ"
                    accent { begin_group: true type: 1 }
                  }
                }
              )pb"));
}

TEST(FixAccentsOnInvalidMoraTest,
     ShiftsConsecutiveInvalidMorasInSingleStepAndWarning) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "グリーン"
      pron_parts {
        pron: "ぐりーん"
        accent { begin_group: true type: 4 }
      }
    }
    tokens {
      surface: "席"
      pron_parts {
        pron: "せき"
        accent { begin_group: false type: 0 }
      }
    }
  )pb");

  absl::ScopedMockLog log(absl::MockLogDefault::kDisallowUnexpected);
  EXPECT_CALL(log, Log(absl::LogSeverity::kWarning, _,
                       "Adjusted invalid down-pitch on ん "
                       "[^ぐりーん! -> ^ぐり!ーん] in sentence:\nグリーン席"))
      .Times(1);
  log.StartCapturingLogs();

  FixAccentsOnInvalidMora(&sentence);
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "グリーン"
                  pron_parts {
                    pron: "ぐりーん"
                    accent { begin_group: true type: 2 }
                  }
                }
                tokens {
                  surface: "席"
                  pron_parts {
                    pron: "せき"
                    accent { begin_group: false type: 0 }
                  }
                }
              )pb"));
}

TEST(FixAccentsOnInvalidMoraTest, ShiftsAllConsecutiveInvalidMoraCombinations) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "かーん"
      pron_parts {
        pron: "かーん"
        accent { begin_group: true type: 3 }
      }
    }
    tokens {
      surface: "かんー"
      pron_parts {
        pron: "かんー"
        accent { begin_group: true type: 3 }
      }
    }
    tokens {
      surface: "かっん"
      pron_parts {
        pron: "かっん"
        accent { begin_group: true type: 3 }
      }
    }
    tokens {
      surface: "かっー"
      pron_parts {
        pron: "かっー"
        accent { begin_group: true type: 3 }
      }
    }
    tokens {
      surface: "かーー"
      pron_parts {
        pron: "かーー"
        accent { begin_group: true type: 3 }
      }
    }
    tokens {
      surface: "きょーん"
      pron_parts {
        pron: "きょーん"
        accent { begin_group: true type: 3 }
      }
    }
    tokens {
      surface: "グリーン席"
      pron_parts {
        pron: "ぐりーんせき"
        accent { begin_group: true type: 4 }
      }
    }
  )pb");
  FixAccentsOnInvalidMora(&sentence);
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "かーん"
                  pron_parts {
                    pron: "かーん"
                    accent { begin_group: true type: 1 }
                  }
                }
                tokens {
                  surface: "かんー"
                  pron_parts {
                    pron: "かんー"
                    accent { begin_group: true type: 1 }
                  }
                }
                tokens {
                  surface: "かっん"
                  pron_parts {
                    pron: "かっん"
                    accent { begin_group: true type: 1 }
                  }
                }
                tokens {
                  surface: "かっー"
                  pron_parts {
                    pron: "かっー"
                    accent { begin_group: true type: 1 }
                  }
                }
                tokens {
                  surface: "かーー"
                  pron_parts {
                    pron: "かーー"
                    accent { begin_group: true type: 1 }
                  }
                }
                tokens {
                  surface: "きょーん"
                  pron_parts {
                    pron: "きょーん"
                    accent { begin_group: true type: 1 }
                  }
                }
                tokens {
                  surface: "グリーン席"
                  pron_parts {
                    pron: "ぐりーんせき"
                    accent { begin_group: true type: 2 }
                  }
                }
              )pb"));
}

TEST(FixAccentsOnInvalidMoraTest, DropsAccentWhenNoPrecedingValidMoraInPhrase) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "ン"
      pron_parts {
        pron: "ん"
        accent { begin_group: true type: 1 }
      }
    }
    tokens {
      surface: "ーー"
      pron_parts {
        pron: "ーー"
        accent { begin_group: true type: 2 }
      }
    }
    tokens {
      surface: "っん"
      pron_parts {
        pron: "っん"
        accent { begin_group: true type: 2 }
      }
    }
    tokens {
      surface: "ーんか"
      pron_parts {
        pron: "ーんか"
        accent { begin_group: true type: 2 }
      }
    }
  )pb");
  FixAccentsOnInvalidMora(&sentence);
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "ン"
                  pron_parts {
                    pron: "ん"
                    accent { begin_group: true type: 0 }
                  }
                }
                tokens {
                  surface: "ーー"
                  pron_parts {
                    pron: "ーー"
                    accent { begin_group: true type: 0 }
                  }
                }
                tokens {
                  surface: "っん"
                  pron_parts {
                    pron: "っん"
                    accent { begin_group: true type: 0 }
                  }
                }
                tokens {
                  surface: "ーんか"
                  pron_parts {
                    pron: "ーんか"
                    accent { begin_group: true type: 0 }
                  }
                }
              )pb"));
}

TEST(FixAccentsOnInvalidMoraTest,
     DoesNotWrapAroundToEndOfSentenceWhenFirstPartLacksBeginGroup) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "ーん"
      pron_parts {
        pron: "ーん"
        accent { begin_group: false type: 2 }
      }
    }
    tokens {
      surface: "席"
      pron_parts {
        pron: "せき"
        accent { begin_group: false type: 0 }
      }
    }
  )pb");
  FixAccentsOnInvalidMora(&sentence);
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "ーん"
                  pron_parts {
                    pron: "ーん"
                    accent { begin_group: false type: 0 }
                  }
                }
                tokens {
                  surface: "席"
                  pron_parts {
                    pron: "せき"
                    accent { begin_group: false type: 0 }
                  }
                }
              )pb"));
}

TEST(FixAccentsOnInvalidMoraTest, ShiftsAcrossTokenBoundaries) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "グリー"
      pron_parts {
        pron: "ぐりー"
        accent { begin_group: true type: 0 }
      }
    }
    tokens {
      surface: "ン"
      pron_parts {
        pron: "ん"
        accent { begin_group: false type: 1 }
      }
    }
  )pb");

  absl::ScopedMockLog log(absl::MockLogDefault::kDisallowUnexpected);
  EXPECT_CALL(log, Log(absl::LogSeverity::kWarning, _,
                       "Adjusted invalid down-pitch on ん "
                       "[^ぐりー ん! -> ^ぐり!ー ん] in sentence:\nグリーン"))
      .Times(1);
  log.StartCapturingLogs();

  FixAccentsOnInvalidMora(&sentence);
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "グリー"
                  pron_parts {
                    pron: "ぐりー"
                    accent { begin_group: true type: 2 }
                  }
                }
                tokens {
                  surface: "ン"
                  pron_parts {
                    pron: "ん"
                    accent { begin_group: false type: 0 }
                  }
                }
              )pb"));
}

TEST(FixAccentsOnInvalidMoraTest,
     ShiftsAcrossMultipleInvalidPartsInSamePhrase) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "か"
      pron_parts {
        pron: "か"
        accent { begin_group: true type: 0 }
      }
    }
    tokens {
      surface: "ー"
      pron_parts {
        pron: "ー"
        accent { begin_group: false type: 0 }
      }
    }
    tokens {
      surface: "ん"
      pron_parts {
        pron: "ん"
        accent { begin_group: false type: 1 }
      }
    }
  )pb");
  FixAccentsOnInvalidMora(&sentence);
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "か"
                  pron_parts {
                    pron: "か"
                    accent { begin_group: true type: 1 }
                  }
                }
                tokens {
                  surface: "ー"
                  pron_parts {
                    pron: "ー"
                    accent { begin_group: false type: 0 }
                  }
                }
                tokens {
                  surface: "ん"
                  pron_parts {
                    pron: "ん"
                    accent { begin_group: false type: 0 }
                  }
                }
              )pb"));
}

TEST(FixAccentsOnInvalidMoraTest, ShiftsAcrossPronPartsWithinSingleToken) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "かーん"
      pron_parts {
        pron: "かー"
        accent { begin_group: true type: 0 }
      }
      pron_parts {
        pron: "ん"
        accent { begin_group: false type: 1 }
      }
    }
  )pb");
  FixAccentsOnInvalidMora(&sentence);
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "かーん"
                  pron_parts {
                    pron: "かー"
                    accent { begin_group: true type: 1 }
                  }
                  pron_parts {
                    pron: "ん"
                    accent { begin_group: false type: 0 }
                  }
                }
              )pb"));
}

TEST(FixAccentsOnInvalidMoraTest, StopsAtPhraseBoundary) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "か"
      pron_parts {
        pron: "か"
        accent { begin_group: true type: 0 }
      }
    }
    tokens {
      surface: "ー"
      pron_parts {
        pron: "ー"
        accent { begin_group: true type: 0 }
      }
    }
    tokens {
      surface: "ん"
      pron_parts {
        pron: "ん"
        accent { begin_group: false type: 1 }
      }
    }
  )pb");
  FixAccentsOnInvalidMora(&sentence);
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "か"
                  pron_parts {
                    pron: "か"
                    accent { begin_group: true type: 0 }
                  }
                }
                tokens {
                  surface: "ー"
                  pron_parts {
                    pron: "ー"
                    accent { begin_group: true type: 0 }
                  }
                }
                tokens {
                  surface: "ん"
                  pron_parts {
                    pron: "ん"
                    accent { begin_group: false type: 0 }
                  }
                }
              )pb"));
}

TEST(FixAccentsOnInvalidMoraTest, SkipsEmptyPronPartsWhenShiftingLeft) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "かー"
      pron_parts {
        pron: "かー"
        accent { begin_group: true type: 0 }
      }
    }
    tokens {
      surface: "・"
      pron_parts { pron: "∅" }
    }
    tokens {
      surface: "ん"
      pron_parts {
        pron: "ん"
        accent { begin_group: false type: 1 }
      }
    }
  )pb");
  FixAccentsOnInvalidMora(&sentence);
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "かー"
                  pron_parts {
                    pron: "かー"
                    accent { begin_group: true type: 1 }
                  }
                }
                tokens {
                  surface: "・"
                  pron_parts { pron: "∅" }
                }
                tokens {
                  surface: "ん"
                  pron_parts {
                    pron: "ん"
                    accent { begin_group: false type: 0 }
                  }
                }
              )pb"));
}

TEST(FixAccentsOnInvalidMoraTest, StopsAtSilenceAndZeroMoraParts) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "か"
      pron_parts {
        pron: "か"
        accent { begin_group: true type: 0 }
      }
    }
    tokens {
      surface: "、"
      pron_parts { pron: "sil-s" }
    }
    tokens {
      surface: "ん"
      pron_parts {
        pron: "ん"
        accent { begin_group: false type: 1 }
      }
    }
    tokens {
      surface: "、"
      pron_parts {
        pron: "sil"
        accent { begin_group: true type: 0 }
      }
    }
    tokens {
      surface: "ー"
      pron_parts {
        pron: "ー"
        accent { begin_group: false type: 1 }
      }
    }
  )pb");
  FixAccentsOnInvalidMora(&sentence);
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "か"
                  pron_parts {
                    pron: "か"
                    accent { begin_group: true type: 0 }
                  }
                }
                tokens {
                  surface: "、"
                  pron_parts { pron: "sil-s" }
                }
                tokens {
                  surface: "ん"
                  pron_parts {
                    pron: "ん"
                    accent { begin_group: false type: 0 }
                  }
                }
                tokens {
                  surface: "、"
                  pron_parts {
                    pron: "sil"
                    accent { begin_group: true type: 0 }
                  }
                }
                tokens {
                  surface: "ー"
                  pron_parts {
                    pron: "ー"
                    accent { begin_group: false type: 0 }
                  }
                }
              )pb"));
}

TEST(FixAccentsOnInvalidMoraTest, DoesNotOverwriteExistingAccentOnPrevPart) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "か"
      pron_parts {
        pron: "か"
        accent { begin_group: true type: 1 }
      }
    }
    tokens {
      surface: "ー"
      pron_parts {
        pron: "ー"
        accent { begin_group: false type: 0 }
      }
    }
    tokens {
      surface: "ん"
      pron_parts {
        pron: "ん"
        accent { begin_group: false type: 1 }
      }
    }
  )pb");
  FixAccentsOnInvalidMora(&sentence);
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "か"
                  pron_parts {
                    pron: "か"
                    accent { begin_group: true type: 1 }
                  }
                }
                tokens {
                  surface: "ー"
                  pron_parts {
                    pron: "ー"
                    accent { begin_group: false type: 0 }
                  }
                }
                tokens {
                  surface: "ん"
                  pron_parts {
                    pron: "ん"
                    accent { begin_group: false type: 0 }
                  }
                }
              )pb"));
}

TEST(FixAccentsOnInvalidMoraTest, IgnoresOutOfBoundsAccentSafely) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "か"
      pron_parts {
        pron: "か"
        accent { begin_group: true type: 5 }
      }
    }
    tokens {
      surface: "。"
      pron_parts {
        pron: "∅"
        accent { begin_group: false type: 1 }
      }
    }
  )pb");
  const AnnotatedSentence expected = sentence;
  FixAccentsOnInvalidMora(&sentence);
  EXPECT_THAT(sentence, EqualsProto(expected));
}

TEST(FixOutOfBoundsAccentsTest, ClampsOutOfBoundsAccentTypes) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "今日"
      pron_parts {
        pron: "きょー"
        accent { begin_group: true type: 5 }
      }
    }
    tokens {
      surface: "席"
      pron_parts {
        pron: "せき"
        accent { begin_group: false type: 2 }
      }
    }
  )pb");
  FixOutOfBoundsAccents(&sentence);
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "今日"
                  pron_parts {
                    pron: "きょー"
                    accent { begin_group: true type: 2 }
                  }
                }
                tokens {
                  surface: "席"
                  pron_parts {
                    pron: "せき"
                    accent { begin_group: false type: 2 }
                  }
                }
              )pb"));
}

TEST(FixupAccentsTest, ClearsSpecialPronAccentsAndEnsuresBeginGroup) {
  AnnotatedSentence sentence = ParseTextProtoOrDie(R"pb(
    tokens {
      surface: "あ"
      pron_parts {
        pron: "あ"
        accent { begin_group: false type: 3 }
      }
    }
    tokens {
      surface: "、"
      pron_parts {
        pron: "sil-m"
        accent { begin_group: true type: 1 }
      }
    }
    tokens {
      surface: "・"
      pron_parts { pron: "∅" }
    }
    tokens {
      surface: "い"
      pron_parts {
        pron: "い"
        accent { begin_group: false type: 1 }
      }
    }
    tokens {
      surface: "?"
      pron_parts {
        pron: "*"
        accent { begin_group: true type: 1 }
      }
    }
  )pb");
  FixupAccents(&sentence);
  EXPECT_THAT(sentence, EqualsProto(R"pb(
                tokens {
                  surface: "あ"
                  pron_parts {
                    pron: "あ"
                    accent { begin_group: true type: 1 }
                  }
                }
                tokens {
                  surface: "、"
                  pron_parts { pron: "sil-m" }
                }
                tokens {
                  surface: "・"
                  pron_parts { pron: "∅" }
                }
                tokens {
                  surface: "い"
                  pron_parts {
                    pron: "い"
                    accent { begin_group: true type: 1 }
                  }
                }
                tokens {
                  surface: "?"
                  pron_parts { pron: "*" }
                }
              )pb"));
}

}  // namespace
}  // namespace mecari
