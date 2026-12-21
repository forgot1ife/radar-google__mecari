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

#include "mecari/japanese_feature_extractor_data_manip.h"

#include <cstdint>
#include <sstream>
#include <string>
#include <utility>

#include "absl/log/check.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "flatbuffers/vector.h"
#include "google/protobuf/repeated_ptr_field.h"
#include "marisa/base.h"
#include "marisa/iostream.h"
#include "marisa/keyset.h"
#include "marisa/trie.h"
#include "mecari/japanese_feature_extractor_config.lite.fbs.h"
#include "mecari/japanese_feature_extractor_config.pb.h"
#include "subako_nlp/flatbuffers/flatbuffers_build.h"

namespace mecari {

namespace {

using ::subako_nlp::CreateVectorFromVector;

flatbuffers::Offset<flatbuffers::Vector<std::uint8_t>> BuildTrie(
    flatbuffers::FlatBufferBuilder* fbb,
    const google::protobuf::RepeatedPtrField<std::string>& strings) {
  marisa::Trie trie;
  marisa::Keyset keyset;
  for (const auto& str : strings) keyset.push_back(str);
  trie.build(keyset, MARISA_MIN_NUM_TRIES);
  std::ostringstream out;
  marisa::write(out, trie);
  const std::string data = std::move(out).str();
  // Marisa requires 8-byte alignment because it stores 64-bit
  // integers for vector lengths.
  fbb->ForceVectorAlignment(data.size(), sizeof(std::uint8_t), 8);
  return fbb->CreateVector(reinterpret_cast<const std::uint8_t*>(data.data()),
                           data.size());
}

}  // namespace

flatbuffers::Offset<JapaneseFeatureExtractorConfig> FromProto(
    flatbuffers::FlatBufferBuilder* fbb,
    const fbsproto::JapaneseFeatureExtractorConfig& proto) {
  return CreateJapaneseFeatureExtractorConfig(
      *fbb, proto.left_context_width(),
      BuildTrie(fbb, proto.salient_dash_tokens()), proto.version());
}

flatbuffers::Offset<JapaneseFeatureExtractorConfig> Copy(
    flatbuffers::FlatBufferBuilder* fbb,
    const JapaneseFeatureExtractorConfig* data) {
  CHECK(data != nullptr);
  const auto salient_dash_tokens_trie_offset =
      data->salient_dash_tokens_trie() != nullptr
          ? CreateVectorFromVector(data->salient_dash_tokens_trie(), fbb,
                                   /*alignment=*/8)
          : flatbuffers::Offset<flatbuffers::Vector<std::uint8_t>>{0};
  return CreateJapaneseFeatureExtractorConfig(*fbb, data->left_context_width(),
                                              salient_dash_tokens_trie_offset,
                                              data->version());
}

}  // namespace mecari
