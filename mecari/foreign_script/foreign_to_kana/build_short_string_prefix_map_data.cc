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

// Builds a short string prefix map data FlatBuffer from a TSV file.
//
// The output is a FlatBuffer (ShortStringPrefixMapDataFb) that can be embedded
// into the binary via cc_embed_data.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/log/check.h"
#include "absl/log/initialize.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "gloop/util/status/ret_check.h"
#include "mecari/filesystem.h"
#include "mecari/foreign_script/foreign_to_kana/short_string_prefix_map.lite.fbs.h"

ABSL_FLAG(std::string, input,
          "mecari/foreign_script/foreign_to_kana/hiragana_to_romaji.tsv",
          "TSV with key-value mappings");
ABSL_FLAG(std::string, output, "/tmp/short_string_prefix_map_data.bin",
          "Output binary file");
ABSL_FLAG(bool, inverse, false,
          "If true, invert the TSV columns (use column 2 as key, column 1 as "
          "value)");

namespace mecari::foreign_to_kana {
namespace {

// See
// mecari/foreign_script/foreign_to_kana/short_string_prefix_map.h
// for the description of the data format.
absl::Status BuildShortStringPrefixMapData(absl::string_view input_path,
                                           absl::string_view output_path,
                                           bool inverse) {
  std::string contents;
  ABSL_RETURN_IF_ERROR(mecari::filesystem::GetContents(input_path, &contents));

  std::vector<std::pair<std::string, std::string>> pairs;
  for (absl::string_view line : absl::StrSplit(contents, '\n')) {
    if (line.empty()) continue;
    const std::vector<absl::string_view> parts = absl::StrSplit(line, '\t');
    if (parts.size() != 2) continue;
    if (inverse) {
      pairs.emplace_back(std::string(parts[1]), std::string(parts[0]));
    } else {
      pairs.emplace_back(std::string(parts[0]), std::string(parts[1]));
    }
  }

  // Sort primarily by 1st byte, secondarily by key length descending,
  // tertiarily lexicographically by key ascending.
  std::sort(pairs.begin(), pairs.end(), [](const auto& lhs, const auto& rhs) {
    uint8_t l_b0 = lhs.first.empty() ? 0 : static_cast<uint8_t>(lhs.first[0]);
    uint8_t r_b0 = rhs.first.empty() ? 0 : static_cast<uint8_t>(rhs.first[0]);
    if (l_b0 != r_b0) return l_b0 < r_b0;
    if (lhs.first.size() != rhs.first.size()) {
      return lhs.first.size() > rhs.first.size();
    }
    return lhs.first < rhs.first;
  });

  std::vector<KeyShortStringFb> keys_list;
  std::vector<ValueShortStringFb> values_list;
  std::vector<LengthGroupFb> length_groups_list;
  std::vector<FirstByteGroupFb> first_byte_groups_list(256,
                                                       FirstByteGroupFb(0, 0));

  keys_list.reserve(pairs.size());
  values_list.reserve(pairs.size());

  uint32_t max_key_len = 0;
  if (!pairs.empty()) {
    uint8_t current_b0 =
        pairs[0].first.empty() ? 0 : static_cast<uint8_t>(pairs[0].first[0]);
    uint32_t current_len = pairs[0].first.size();
    uint32_t current_offset = 0;
    uint32_t current_count = 0;
    uint16_t lg_start_for_b0 = 0;
    uint16_t lg_count_for_b0 = 0;

    for (uint32_t i = 0; i < pairs.size(); ++i) {
      std::array<uint8_t, 7> k_buf{};
      RET_QCHECK_LE(pairs[i].first.size(), k_buf.size())
          << "Key too long: " << pairs[i].first;
      for (size_t j = 0; j < pairs[i].first.size(); ++j) {
        k_buf[6 - j] = static_cast<uint8_t>(pairs[i].first[j]);
      }
      keys_list.emplace_back(static_cast<uint8_t>(pairs[i].first.size()),
                             k_buf);
      max_key_len =
          std::max(max_key_len, static_cast<uint32_t>(pairs[i].first.size()));

      std::array<uint8_t, 7> v_buf{};
      RET_QCHECK_LE(pairs[i].second.size(), v_buf.size())
          << "Value too long: " << pairs[i].second;
      for (size_t j = 0; j < pairs[i].second.size(); ++j) {
        v_buf[j] = static_cast<uint8_t>(pairs[i].second[j]);
      }
      values_list.emplace_back(v_buf,
                               static_cast<uint8_t>(pairs[i].second.size()));

      uint8_t b0 =
          pairs[i].first.empty() ? 0 : static_cast<uint8_t>(pairs[i].first[0]);
      uint32_t len = pairs[i].first.size();

      if (i == 0) {
        current_count = 1;
      } else if (b0 == current_b0 && len == current_len) {
        current_count++;
      } else {
        length_groups_list.emplace_back(current_len, current_offset,
                                        current_count);
        lg_count_for_b0++;

        if (b0 != current_b0) {
          first_byte_groups_list[current_b0] =
              FirstByteGroupFb(lg_start_for_b0, lg_count_for_b0);
          current_b0 = b0;
          lg_start_for_b0 = length_groups_list.size();
          lg_count_for_b0 = 0;
        }

        current_len = len;
        current_offset = i;
        current_count = 1;
      }
    }
    length_groups_list.emplace_back(current_len, current_offset, current_count);
    lg_count_for_b0++;
    first_byte_groups_list[current_b0] =
        FirstByteGroupFb(lg_start_for_b0, lg_count_for_b0);
  }

  flatbuffers::FlatBufferBuilder fbb;
  auto keys_fb = fbb.CreateVectorOfStructs(keys_list);
  auto values_fb = fbb.CreateVectorOfStructs(values_list);
  auto length_groups_fb = fbb.CreateVectorOfStructs(length_groups_list);
  auto first_byte_groups_fb = fbb.CreateVectorOfStructs(first_byte_groups_list);

  fbb.Finish(CreateShortStringPrefixMapDataFb(
      fbb, keys_fb, values_fb, length_groups_fb, first_byte_groups_fb,
      max_key_len));

  return mecari::filesystem::SetContents(output_path, fbb.GetBufferPointer(),
                                         fbb.GetSize());
}

}  // namespace
}  // namespace mecari::foreign_to_kana

int main(int argc, char* argv[]) {
  absl::ParseCommandLine(argc, argv);
  absl::InitializeLog();
  std::string input_path = absl::GetFlag(FLAGS_input);
  QCHECK(!input_path.empty()) << "--input is required";
  std::string output_path = absl::GetFlag(FLAGS_output);
  QCHECK(!output_path.empty()) << "--output is required";
  CHECK_OK(mecari::foreign_to_kana::BuildShortStringPrefixMapData(
      input_path, output_path, absl::GetFlag(FLAGS_inverse)));
  return 0;
}
