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

#include "mecari/importers/import.h"

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/log/check.h"
#include "absl/status/status_matchers.h"
#include "absl/strings/string_view.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "flatbuffers/vector.h"
#include "gloop/util/coding/elias_fano/coding.h"
#include "gloop/util/coding/elias_fano/options.h"
#include "gloop/util/task/status_matchers.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "mecari/corpus.pb.h"
#include "mecari/pron_converter/pron_aligner_data.h"
#include "mecari/pron_converter/pron_aligner_data.lite.fbs.h"
#include "mecari/pron_type.h"
#include "protobuf-matchers/protocol-buffer-matchers.h"

namespace mecari::import {
namespace {

flatbuffers::FlatBufferBuilder MakeTestPronAlignerDataBuffer() {
  const std::vector<std::pair<absl::string_view, absl::string_view>> kPairs = {
      {"い", "い"}, {"う", "う"}, {"ゆ", "ゆ"}, {"ー", "ー"},
      {"あ", "あ"}, {"こ", "こ"}, {"み", "み"}, {"よ", "よ"},
      {"ろ", "ろ"}, {"ふ", "ふ"}, {"ふ", "う"}, {"ふ", "ー"},
  };
  std::vector<uint64_t> fps;
  fps.reserve(kPairs.size());
  for (const auto& [surface, pron] : kPairs) {
    fps.push_back(
        japanese_pron_aligner::PronAlignerData::Fingerprint(surface, pron));
  }
  absl::c_sort(fps);

  elias_fano::Encoder2 encoder(static_cast<elias_fano::Options::Index>(
      elias_fano::Options::ZEROS | elias_fano::Options::ONES));
  for (const uint64_t fp : fps) {
    CHECK(encoder.Append(fp));
  }
  const absl::string_view encoded_fps = encoder.Finalize();

  flatbuffers::FlatBufferBuilder fbb;
  fbb.ForceVectorAlignment(encoded_fps.size(), sizeof(uint8_t), 8);
  const flatbuffers::Offset<flatbuffers::Vector<uint8_t>> fb_fps =
      fbb.CreateVector(reinterpret_cast<const uint8_t*>(encoded_fps.data()),
                       encoded_fps.size());
  const flatbuffers::Offset<flatbuffers::Vector<uint16_t>> fb_costs =
      fbb.CreateVector<uint16_t>(fps.size(), [](std::size_t) { return 0; });
  fbb.Finish(
      japanese_pron_aligner::CreatePronAlignerDataFbs(fbb, fb_fps, fb_costs));
  return fbb;
}

TEST(ImportTest, InitializeTokenTenjiSayIu) {
  const flatbuffers::FlatBufferBuilder fbb = MakeTestPronAlignerDataBuffer();
  ABSL_ASSERT_OK_AND_ASSIGN(
      const japanese_pron_aligner::PronAlignerData aligner_data,
      japanese_pron_aligner::PronAlignerData::FromFlatBuffer(
          {fbb.GetBufferPointer(), fbb.GetSize()}));

  auto get_pron = [&](absl::string_view surface, absl::string_view reading,
                      absl::string_view pron, PronType pron_type) {
    Token token;
    EXPECT_TRUE(InitializeToken(surface, reading, pron, pron_type, &token,
                                &aligner_data));
    return token.pron_parts(0).pron();
  };

  EXPECT_EQ(get_pron("言う", "ユウ", "ユー", PronType::kTenji), "いう");
  EXPECT_EQ(get_pron("言う", "ユー", "ユー", PronType::kTenji), "いう");
  EXPECT_EQ(get_pron("言う", "イウ", "イウ", PronType::kTenji), "いう");
  EXPECT_EQ(get_pron("言う", "イウ", "ユー", PronType::kTenji), "いう");
  EXPECT_EQ(get_pron("言う", "ユウ", "", PronType::kTenji), "いう");
  EXPECT_EQ(get_pron("言う", "ユウ", "ユウ", PronType::kTenji), "いう");
  EXPECT_EQ(get_pron("云う", "ユウ", "ユー", PronType::kTenji), "いう");
  EXPECT_EQ(get_pron("いう", "ユウ", "ユー", PronType::kTenji), "いう");
  EXPECT_EQ(get_pron("ゆう", "ユウ", "ユー", PronType::kTenji), "ゆー");

  // Non-Tenji modes are unchanged.
  EXPECT_EQ(get_pron("言う", "ユウ", "ユー", PronType::kProns), "ゆー");
  EXPECT_EQ(get_pron("言う", "ユウ", "ユー", PronType::kReadings), "ゆう");
}

TEST(ImportTest, LoadUnidicDictionarySkipsCorruptedVolitionalEntries) {
  const flatbuffers::FlatBufferBuilder fbb = MakeTestPronAlignerDataBuffer();
  ABSL_ASSERT_OK_AND_ASSIGN(
      const japanese_pron_aligner::PronAlignerData aligner_data,
      japanese_pron_aligner::PronAlignerData::FromFlatBuffer(
          {fbb.GetBufferPointer(), fbb.GetSize()}));

  const std::string csv_path = testing::TempDir() + "/unidic_corrupted.csv";
  {
    std::ofstream out(csv_path);
    ASSERT_TRUE(out.is_open());
    // Three corrupted UniDic 意志推量形 entries (よふ/こふ/ろふ) plus an
    // archaic よふ entry (orth=よふ, lemma=様, pron=ヨー) excluded in kProns
    // while kept as literal よふ in kReadings and kTenji.
    out << "よふ,10825,11493,14070,動詞,非自立可能,*,*,上一段-マ行,意志推量形,"
           "ミル,見る,よふ,ミヨー,覯,ミル,和,*,*,*,*,*,*,用,ミヨフ,ミル,"
           "ミヨウ,ミル,1,C1,M1@1,10148501652644454,36920\n"
        << "こふ,6614,6733,13902,動詞,一般,*,*,五段-カ行,意志推量形,アク,明く,"
           "こふ,アコー,翌,アク,和,*,*,*,*,*,*,用,アコフ,アク,アコウ,アク,0,"
           "C4,M1@1,121504792715878,442\n"
        << "ろふ,13975,14728,11148,動詞,非自立可能,*,*,五段-ラ行,意志推量形,"
           "アル,有る,ろふ,アロー,存,アル,和,*,*,*,*,*,*,用,アロフ,アル,"
           "アロウ,アル,1,C3,M1@1,334260393353830,1216\n"
        << "よふ,18387,20592,7849,形状詞,助動詞語幹,*,*,*,*,ヨウ,様,よふ,ヨー,"
           "よふ,ヨー,漢,*,*,*,*,*,*,助動,ヨフ,ヨフ,ヨウ,ヨウ,1,C3,*,"
           "10720797052248576,39002\n"
        // UniDic letter-sequence NISA reading is excluded across all pron
        // types.
        << "ＮＩＳＡ,16667,18212,5697,名詞,普通名詞,一般,*,*,*,"
           "エヌアイエスエー,ＮＩＳＡ,ＮＩＳＡ,エヌアイエスエー,ＮＩＳＡ,"
           "エヌアイエスエー,記号,*,*,*,*,*,*,体,エヌアイエスエー,"
           "エヌアイエスエー,エヌアイエスエー,エヌアイエスエー,7,C1,*,"
           "25200815132254720,91680\n";
  }

  for (const PronType pron_type :
       {PronType::kProns, PronType::kReadings, PronType::kTenji}) {
    TextDictionary dict;
    ABSL_ASSERT_OK(
        LoadUnidicDictionary(csv_path, pron_type, &dict, &aligner_data));
    if (pron_type == PronType::kProns) {
      EXPECT_EQ(dict.entries_size(), 0);
    } else {
      ASSERT_EQ(dict.entries_size(), 1);
      EXPECT_EQ(dict.entries(0).surface(), "よふ");
      EXPECT_EQ(dict.entries(0).pron_parts(0).pron(), "よふ");
    }
  }
}

}  // namespace
}  // namespace mecari::import
