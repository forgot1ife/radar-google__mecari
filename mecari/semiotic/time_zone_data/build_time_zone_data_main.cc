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

#include <cstddef>
#include <cstdint>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/container/inlined_vector.h"
#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/log/check.h"
#include "absl/log/initialize.h"
#include "absl/status/status.h"
#include "absl/status/status_builder.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/escaping.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "flatbuffers/string.h"
#include "gloop/util/status/ret_check.h"
#include "marisa/iostream.h"
#include "marisa/keyset.h"
#include "marisa/trie.h"
#include "mecari/filesystem.h"
#include "mecari/io.h"
#include "mecari/japanese_pron_and_lex_accent.h"
#include "mecari/pitch_accent/japanese_pitch_accent_annotation_parser.h"
#include "mecari/semiotic/time_zone_data/time_zone_data.lite.fbs.h"

ABSL_FLAG(std::string, time_zones, "",
          "Paths to files with time zone symbols.");
ABSL_FLAG(
    std::string, time_zone_prons, "",
    "Paths to files with mappings from time zone symbols to pronunciations.");
ABSL_FLAG(std::string, output, "", "Output path for the TimeZoneDataBuffer.");

namespace mecari {
namespace {

// Parses a 2-column TSV file.
// The TSV file may contain #-comments.
// Initial # can be escaped as \#.
absl::Status AddMappingsFromTsvFile(
    absl::string_view path, std::unique_ptr<filesystem::ReadableFile> file,
    absl::flat_hash_map<std::string, std::pair<std::string, std::string>>*
        out) {
  std::string line_buffer;
  std::size_t line_num = 0;
  while (file->ReadLine(&line_buffer)) {
    ++line_num;
    absl::string_view line = line_buffer;
    if (line.empty() || line.front() == '#') continue;
    if (absl::StartsWith(line, "\\#")) line.remove_prefix(1);
    std::vector<std::string> fields =
        absl::StrSplit(line, '\t', absl::SkipEmpty());
    if (fields.size() != 2 && fields.size() != 3) {
      return absl::InvalidArgumentError(
          absl::StrCat("Expected 2 or 3 fields in ", path, ":", line_num, "\n",
                       absl::Utf8SafeCHexEscape(line_buffer)));
    }
    (*out)[fields[0]].first = std::move(fields[1]);
    if (fields.size() == 3) (*out)[fields[0]].second = std::move(fields[2]);
  }
  return absl::OkStatus();
}

absl::StatusOr<
    absl::flat_hash_map<std::string, std::pair<std::string, std::string>>>
LoadMappingsFromTsvFiles(absl::string_view paths_patterns) {
  absl::flat_hash_map<std::string, std::pair<std::string, std::string>> result;
  ABSL_ASSIGN_OR_RETURN(auto filenames, io::GetFilenames(paths_patterns));
  for (const absl::string_view path : filenames) {
    ABSL_ASSIGN_OR_RETURN(auto file, filesystem::NewReadableFileAsStatusOr(
                                         path, /*is_binary=*/true));
    ABSL_RETURN_IF_ERROR(
        AddMappingsFromTsvFile(path, std::move(file), &result));
  }
  return result;
}

// Loads newline-separated strings from a text file.
// The text file may contain #-comments.
// Initial # can be escaped as \#.
absl::Status AddStringsFromTxtFile(
    absl::string_view path, std::unique_ptr<filesystem::ReadableFile> file,
    std::vector<std::string>* out) {
  std::string line_buffer;
  std::size_t line_num = 0;
  while (file->ReadLine(&line_buffer)) {
    ++line_num;
    absl::string_view line = line_buffer;
    if (line.empty() || line.front() == '#') continue;
    if (absl::StartsWith(line, "\\#")) line.remove_prefix(1);
    out->push_back(std::string(line));
  }
  return absl::OkStatus();
}

absl::StatusOr<std::vector<std::string>> LoadStringsFromTxtFiles(
    absl::string_view paths_patterns) {
  std::vector<std::string> result;
  ABSL_ASSIGN_OR_RETURN(auto filenames, io::GetFilenames(paths_patterns));
  for (const absl::string_view path : filenames) {
    ABSL_ASSIGN_OR_RETURN(auto file, filesystem::NewReadableFileAsStatusOr(
                                         path, /*is_binary=*/true));
    ABSL_RETURN_IF_ERROR(AddStringsFromTxtFile(path, std::move(file), &result));
  }
  return result;
}

absl::Status ValidatePron(absl::string_view pron) {
  absl::InlinedVector<PronAndLexAccents, 4> parsed;
  ABSL_RETURN_IF_ERROR(ParsePronWithLexicalAccents(pron, &parsed));
  for (const auto& part : parsed) {
    ABSL_RETURN_IF_ERROR(ValidateLexicalAccentBounds(part))
        << " for " << absl::Utf8SafeCHexEscape(pron);
    if (part.accents.size() > 1) {
      return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
             << "More than one lexical accent for: "
             << absl::Utf8SafeCHexEscape(pron);
    }
  }
  return absl::OkStatus();
}

struct TimeZoneInfo {
  std::vector<std::string> pron_parts;
  std::vector<std::string> spellings;
};

absl::Status Run() {
  const std::string output_path = absl::GetFlag(FLAGS_output);
  if (output_path.empty())
    return absl::InvalidArgumentError("--output_path is required");

  absl::flat_hash_map<std::string, TimeZoneInfo> data;

  ABSL_ASSIGN_OR_RETURN(
      auto time_zones_surfaces,
      LoadStringsFromTxtFiles(absl::GetFlag(FLAGS_time_zones)));
  ABSL_ASSIGN_OR_RETURN(
      const auto time_zones_prons,
      LoadMappingsFromTsvFiles(absl::GetFlag(FLAGS_time_zone_prons)));
  absl::c_sort(time_zones_surfaces);

  marisa::Keyset keyset;
  for (const auto& surface : time_zones_surfaces) keyset.push_back(surface);
  marisa::Trie trie;
  trie.build(keyset);

  std::vector<TimeZoneInfo> tz_infos(keyset.num_keys());
  for (std::size_t i = 0; i < keyset.num_keys(); ++i) {
    const auto pron_it = time_zones_prons.find(keyset[i].str());
    if (pron_it == time_zones_prons.end()) continue;
    ABSL_RETURN_IF_ERROR(ValidatePron(pron_it->second.first));
    TimeZoneInfo& info = tz_infos[keyset[i].id()];
    const auto& [pron_parts, spellings] = pron_it->second;
    info.pron_parts = absl::StrSplit(pron_parts, ' ', absl::SkipEmpty());
    info.spellings = absl::StrSplit(spellings, ' ', absl::SkipEmpty());
    if (!info.spellings.empty()) {
      RET_CHECK_EQ(info.spellings.size(), info.pron_parts.size())
          << keyset[i].str();
    }
  }

  flatbuffers::FlatBufferBuilder fbb;
  std::vector<flatbuffers::Offset<TimeZoneDataBufferEntry>> entries;
  entries.reserve(tz_infos.size());
  std::vector<flatbuffers::Offset<flatbuffers::String>> pron_offsets;
  std::vector<flatbuffers::Offset<flatbuffers::String>> spelling_offsets;
  for (const auto& tz_info : tz_infos) {
    pron_offsets.clear();
    for (const auto& pron_part : tz_info.pron_parts) {
      pron_offsets.push_back(fbb.CreateSharedString(pron_part));
    }
    spelling_offsets.clear();
    for (const auto& spelling : tz_info.spellings) {
      spelling_offsets.push_back(fbb.CreateSharedString(spelling));
    }
    entries.push_back(
        CreateTimeZoneDataBufferEntry(fbb, fbb.CreateVector(pron_offsets),
                                      fbb.CreateVector(spelling_offsets)));
  }

  // Marisa requires alignof(uint64_t) alignment, as it stores 64-bit
  // integers for vector lengths.
  std::ostringstream out;
  marisa::write(out, trie);
  const std::string trie_index_data = std::move(out).str();
  fbb.ForceVectorAlignment(trie_index_data.size(), sizeof(std::uint8_t), 8);
  const auto trie_offset = fbb.CreateVector(
      reinterpret_cast<const std::uint8_t*>(trie_index_data.data()),
      trie_index_data.size());

  fbb.Finish(
      CreateTimeZoneDataBuffer(fbb, fbb.CreateVector(entries), trie_offset));
  return filesystem::SetContents(output_path, fbb.GetBufferPointer(),
                                 fbb.GetSize());
}

}  // namespace
}  // namespace mecari

int main(int argc, char* argv[]) {
  absl::ParseCommandLine(argc, argv);
  absl::InitializeLog();
  QCHECK_OK(mecari::Run());
  return 0;
}
