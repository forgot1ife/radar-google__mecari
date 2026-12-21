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

#include "mecari/foreign_script/foreign_to_kana/foreign_to_kana.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/log/check.h"
#include "absl/status/status_matchers.h"
#include "absl/status/statusor.h"
#include "absl/strings/string_view.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/detached_buffer.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "gloop/util/task/status_matchers.h"
#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "mecari/foreign_script/foreign_to_kana/foreign_to_kana_model_data.lite.fbs.h"
#include "mecari/foreign_script/foreign_to_kana/tools/g2p_vocabulary_builder.h"
#include "protobuf-matchers/protocol-buffer-matchers.h"
#include "subako_nlp/flatbuffers/flatbuffers_build.h"
#include "subako_nlp/structured_perceptron/feature_indexer.lite.fbs.h"
#include "subako_nlp/structured_perceptron/mutable_feature_indexer.h"

namespace mecari::foreign_to_kana {
namespace {

using ::absl_testing::IsOk;
using ::absl_testing::IsOkAndHolds;
using ::testing::IsEmpty;
using ::testing::Not;

// Builds a minimal ForeignToKanaModelData FlatBuffer with a hand-crafted
// vocabulary and zero weights. Zero weights mean all paths are scored equally
// so Viterbi just picks the first lexicographically available path.
flatbuffers::DetachedBuffer BuildTestModelBuffer() {
  flatbuffers::FlatBufferBuilder fbb;

  // Build a trivial FeatureIndexerData (empty: zero weights).
  subako_nlp::MutableFeatureIndexer mutable_fi(
      subako_nlp::FeatureIndexerHashFunction::FARMHASH32);
  flatbuffers::FlatBufferBuilder fi_fbb;
  auto fi_offset_or = mutable_fi.Save(fi_fbb);
  QCHECK(fi_offset_or.ok()) << fi_offset_or.status();
  fi_fbb.Finish(*fi_offset_or);
  auto fi_nested = fbb.CreateVector(
      reinterpret_cast<const uint8_t*>(fi_fbb.GetBufferPointer()),
      fi_fbb.GetSize());

  absl::flat_hash_map<std::string,
                      absl::flat_hash_set<std::pair<std::string, float>>>
      vocab = {
          {"a", {{"a", 1.0f}}},   {"aa", {{"aa", 1.0f}}}, {"b", {{"bh", 1.0f}}},
          {"d", {{"do", 1.0f}}},  {"l", {{"ru", 1.0f}}},  {"o", {{"o", 1.0f}}},
          {"or", {{"o-", 1.0f}}}, {"r", {{"ru", 1.0f}}},  {"w", {{"wa", 1.0f}}},
  };

  flatbuffers::FlatBufferBuilder vocab_fbb;
  auto g2p_vocab_offset_or = tools::BuildG2PVocabularyFb(vocab_fbb, vocab);
  QCHECK(g2p_vocab_offset_or.ok()) << g2p_vocab_offset_or.status();
  vocab_fbb.Finish(*g2p_vocab_offset_or);

  auto vocab_nested =
      subako_nlp::CreateVectorFromFlatBufferBuilder(vocab_fbb, &fbb);

  fbb.Finish(
      CreateForeignToKanaModelData(fbb, /*version=*/1, fi_nested, vocab_nested),
      ForeignToKanaModelDataIdentifier());
  return fbb.Release();
}

class ForeignToKanaConverterTest : public ::testing::Test {
 protected:
  void SetUp() override {
    model_buffer_ = BuildTestModelBuffer();
    ABSL_ASSERT_OK_AND_ASSIGN(
        converter_, ForeignToKanaConverter::Create(model_buffer_.data()));
  }

  flatbuffers::DetachedBuffer model_buffer_;
  std::optional<ForeignToKanaConverter> converter_;
};

TEST_F(ForeignToKanaConverterTest, SingleWordWithFullCoverage) {
  ABSL_ASSERT_OK_AND_ASSIGN(std::vector<WordResult> results,
                            converter_->Convert("world"));
  ASSERT_EQ(results.size(), 1);
  EXPECT_EQ(results[0].surface, "world");
  ABSL_EXPECT_OK(results[0].hiragana);
}

TEST_F(ForeignToKanaConverterTest, UnknownWordReturnsError) {
  ABSL_ASSERT_OK_AND_ASSIGN(std::vector<WordResult> results,
                            converter_->Convert("xyz"));
  ASSERT_EQ(results.size(), 1);
  EXPECT_EQ(results[0].surface, "xyz");
  EXPECT_THAT(results[0].hiragana, Not(IsOk()));
}

TEST_F(ForeignToKanaConverterTest, MultipleWhitespaceDelimitedTokens) {
  ABSL_ASSERT_OK_AND_ASSIGN(std::vector<WordResult> results,
                            converter_->Convert("world lord"));
  ASSERT_EQ(results.size(), 2);
  EXPECT_EQ(results[0].surface, "world");
  EXPECT_EQ(results[1].surface, "lord");
  ABSL_EXPECT_OK(results[0].hiragana);
  ABSL_EXPECT_OK(results[1].hiragana);
}

TEST_F(ForeignToKanaConverterTest, EmptyStringReturnsEmpty) {
  EXPECT_THAT(converter_->Convert(""), IsOkAndHolds(IsEmpty()));
}

TEST_F(ForeignToKanaConverterTest, MixedCoverageTokens) {
  // "word" has coverage; "xyz" does not.
  ABSL_ASSERT_OK_AND_ASSIGN(std::vector<WordResult> results,
                            converter_->Convert("word xyz"));
  ASSERT_EQ(results.size(), 2);
  ABSL_EXPECT_OK(results[0].hiragana);            // "word" is covered
  EXPECT_THAT(results[1].hiragana, Not(IsOk()));  // "xyz" is not
}

TEST_F(ForeignToKanaConverterTest, UnconvertibleTokenWithManyPathsFails) {
  // "a" and "aa" split the run of a's in exponentially many ways, and every
  // path is only found to be invalid at the leading "bh".
  const std::string token = "b" + std::string(60, 'a');
  ABSL_ASSERT_OK_AND_ASSIGN(std::vector<WordResult> results,
                            converter_->Convert(token));
  ASSERT_EQ(results.size(), 1);
  EXPECT_THAT(results[0].hiragana, Not(IsOk()));
}

}  // namespace
}  // namespace mecari::foreign_to_kana
