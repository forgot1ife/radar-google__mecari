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

#include "mecari/counter_suffix/suffix_word_map_builder.h"

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/status/status_builder.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "absl/types/span.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "flatbuffers/string.h"
#include "gloop/util/csv/parser.h"
#include "gloop/util/gtl/value_or_die.h"
#include "gloop/util/status/ret_check.h"
#include "mecari/corpus.pb.h"
#include "mecari/counter_suffix/suffix_word_map.lite.fbs.h"
#include "mecari/filesystem.h"
#include "mecari/fuzzy_pron/japanese_fuzzy_pron_match.h"
#include "mecari/importers/import.h"
#include "mecari/input_normalization.h"
#include "mecari/japanese_util.h"
#include "mecari/ltsv.h"
#include "mecari/pron_converter/convert_to_tenji_reading.h"
#include "mecari/pron_converter/pron_converter.h"
#include "mecari/pron_type.h"
#include "re2/re2.h"

namespace mecari::counter_suffix {

namespace {

template <typename K, typename V>
std::vector<std::pair<K, const V*>> SortedMapEntries(
    const absl::flat_hash_map<K, V>& map) {
  std::vector<std::pair<K, const V*>> sorted_entries;
  sorted_entries.reserve(map.size());
  for (const auto& [k, v] : map) sorted_entries.emplace_back(k, &v);
  absl::c_sort(sorted_entries);
  return sorted_entries;
}

bool IsExcluded(absl::string_view surface, absl::string_view pron) {
  return (surface == "分" && (pron == "ぶん" || pron == "ぶ")) ||
         (surface == "ナノ" && pron == "なの");
}

class FlatBufferGenerator {
 public:
  explicit FlatBufferGenerator(flatbuffers::FlatBufferBuilder* fbb)
      : fbb_(*fbb) {}

  flatbuffers::Offset<SuffixWordMapData> From(
      const SuffixWordMapBuilder::Entries& entries) {
    std::vector<flatbuffers::Offset<SuffixWordMapEntry>> xs;
    xs.reserve(entries.size());

    // Use sorted entries for output determinism.
    for (const auto& [surface, words] : SortedMapEntries(entries))
      xs.push_back(From(surface, *words));
    return CreateSuffixWordMapData(fbb_, fbb_.CreateVectorOfSortedTables(&xs));
  }

  flatbuffers::Offset<SuffixWordMapEntry> From(
      absl::string_view surface,
      const absl::flat_hash_map<std::string, SuffixWordMapBuilder::EntryInfo>&
          pron_entries) {
    std::vector<flatbuffers::Offset<SuffixWordMapWord>> words;
    words.reserve(pron_entries.size());

    // Use sorted entries for output determinism.
    for (const auto& [pron, entry_info] : SortedMapEntries(pron_entries)) {
      const auto fb_pron = fbb_.CreateSharedString(pron);
      const flatbuffers::Offset<flatbuffers::String> fb_type =
          entry_info->type.empty() ? 0
                                   : fbb_.CreateSharedString(entry_info->type);
      const flatbuffers::Offset<flatbuffers::String> fb_canonical_pron =
          entry_info->canonical_pron.empty()
              ? 0
              : fbb_.CreateSharedString(entry_info->canonical_pron);
      words.push_back(
          CreateSuffixWordMapWord(fbb_, fb_pron, fb_type, fb_canonical_pron));
    }
    const auto fb_surface =
        fbb_.CreateSharedString(surface.data(), surface.size());
    const auto fb_words = fbb_.CreateVectorOfSortedTables(&words);
    return CreateSuffixWordMapEntry(fbb_, fb_surface, fb_words);
  }

 private:
  flatbuffers::FlatBufferBuilder& fbb_;
};

std::string NormalizeSurface(absl::string_view surface) {
  // Lowercase ASCII, so that at runtime matches are case-insensitive.
  // We only lowercase ASCII, because Greek letters in units are
  // case-sensitive, e.g. "kΩ" is kilo-ohms but "kω" is not.
  return absl::AsciiStrToLower(gtl::ValueOrDie(NormalizeText(surface)));
}

// TODO: Factor this out of import.cc and use here.
absl::StatusOr<absl::flat_hash_map<int, std::string>> LoadMozcIdDef(
    absl::string_view filename) {
  absl::flat_hash_map<int, std::string> result;
  ABSL_ASSIGN_OR_RETURN(auto input,
                        filesystem::NewReadableFileAsStatusOr(filename));
  LOG(INFO) << "Loading id.def";
  std::string line;
  while (input->ReadLine(&line)) {
    const std::vector<std::string> w = absl::StrSplit(line, ' ');
    RET_CHECK_GE(w.size(), 2);
    int id;
    RET_CHECK(absl::SimpleAtoi(w[0], &id));
    result[id] = w[1];
  }
  return result;
}

absl::string_view RemoveAccent(absl::string_view pron) {
  return pron.substr(0, pron.rfind('_'));
}

}  // namespace

flatbuffers::Offset<SuffixWordMapData> SuffixWordMapBuilder::BuildFlatBuffer(
    flatbuffers::FlatBufferBuilder* fbb) const {
  return FlatBufferGenerator(fbb).From(entries_);
}

absl::Status SuffixWordMapBuilder::Print(filesystem::WritableFile* out) const {
  std::vector<absl::string_view> surfaces;
  surfaces.reserve(entries_.size());
  for (const auto& [surface, _] : entries_) surfaces.push_back(surface);
  absl::c_sort(surfaces);

  for (const absl::string_view surface : surfaces) {
    const auto& words = entries_.at(surface);
    std::vector<absl::string_view> prons;
    prons.reserve(words.size());
    for (const auto& [pron, _] : words) prons.push_back(pron);
    absl::c_sort(prons);

    for (const absl::string_view pron : prons) {
      const auto& info = words.at(pron);
      RET_CHECK(out->WriteString(surface));
      RET_CHECK(out->WriteString("\t"));
      RET_CHECK(out->WriteString(pron));
      RET_CHECK(out->WriteString("\t"));
      RET_CHECK(out->WriteString(info.type));
      RET_CHECK(out->WriteString("\t"));
      RET_CHECK(out->WriteString(info.canonical_pron));
      RET_CHECK(out->WriteString("\t"));
      RET_CHECK(out->WriteLine(info.comment));
    }
  }
  return absl::OkStatus();
}

// TODO: Make a common utility for Unidic/BCCWJ
absl::Status SuffixWordMapBuilder::LoadUniDic(absl::string_view filename,
                                              int max_size) {
  if (pron_type_ != PronType::kReadings && pron_aligner_data_ == nullptr) {
    return absl::InvalidArgumentError(
        "PronAlignerData is required to load UniDic when pron_type is not "
        "readings");
  }
  LOG(INFO) << "Loading " << filename << " ...";
  auto input = filesystem::NewReadableFile(filename);
  ABSL_RETURN_IF_ERROR(input->status());
  std::string line;
  while (input->ReadLine(&line)) {
    while (!line.empty() && line.back() == '\r') line.resize(line.size() - 1);
    const auto record = util::csv::ParseLine(line);
    RET_CHECK_LE(record.fields().size(), max_size);
    ABSL_RETURN_IF_ERROR(LoadUniDicEntry(record.fields()));
  }
  return absl::OkStatus();
}

// Adds or updates an entry from UniDic if it has "type".
absl::Status SuffixWordMapBuilder::LoadUniDicEntry(
    absl::Span<const std::string> w) {
  const std::string key1 = absl::StrCat(w[4], ",", w[5], ",", w[6]);
  const std::string key2 = absl::StrCat(w[4], ",", w[5]);
  if (!(key1 == "名詞,普通名詞,助数詞可能" || key2 == "接尾辞,名詞的"))
    return absl::OkStatus();

  if (pron_type_ != PronType::kReadings && pron_aligner_data_ == nullptr) {
    return absl::InvalidArgumentError(
        "PronAlignerData is required to load UniDic when pron_type is not "
        "readings");
  }

  const absl::string_view surface_field = w[0];
  const absl::string_view reading_field = w[24];
  const absl::string_view pron_field = w[13];
  mecari::Token token;
  if (!import::InitializeToken(surface_field, reading_field, pron_field,
                               pron_type_, &token, pron_aligner_data_)) {
    return absl::OkStatus();
  }
  std::string surface = std::move(*token.mutable_surface());
  std::string reading = std::move(*token.mutable_pron_parts(0)->mutable_pron());

  absl::string_view unidic_type = w[17];

  std::string type, canonical_pron;
  static LazyRE2 type_re = {
      "^(ハ半濁|ハ混合|ヒ半濁|ヒ混合|フ半濁|フ混合|ヘ半濁|ヘ混合|ホ半濁|"
      "ホ混合|ワ混合)"};

  if (surface == "歩" && unidic_type == "ホ混合") {
    // Bug in unidic 2.3.0.
    unidic_type = "ホ半濁";
  }

  if (RE2::PartialMatch(unidic_type, *type_re)) {
    type = std::string(unidic_type);
    if (w[18] != "*" && w[18] != "基本形") {
      ABSL_ASSIGN_OR_RETURN(canonical_pron,
                            NormalizeText(japanese_util::ToHiragana(w[10])));
      switch (pron_type_) {
        case PronType::kProns:
          canonical_pron = japanese_pron_converter::ToPron(
              *pron_aligner_data_, token.surface(), canonical_pron);
          break;
        case PronType::kReadings:
          break;
        case PronType::kTenji:
          canonical_pron = japanese_pron_converter::ToPron(
              *pron_aligner_data_, token.surface(), canonical_pron,
              japanese_pron_converter::ToPronConversionOptions{
                  .mode = japanese_pron_converter::ToPronConversionOptions::
                      kForTenji});
          PreserveArchaicWiWe(*pron_aligner_data_, token.surface(),
                              canonical_pron);
          break;
      }
    }
  }
  if (type.empty() || IsExcluded(surface, reading)) return absl::OkStatus();
  Add(surface, reading, type, canonical_pron);
  if (surface.size() >= 2 &&
      !absl::ascii_isdigit(surface[surface.size() - 2])) {
    // UniDic doesn't have entries for UniCode powers. Add them.
    if (surface.back() == '2') {
      surface.pop_back();
      surface.append("²");
      Add(surface, reading, type, canonical_pron);
    } else if (surface.back() == '3') {
      surface.pop_back();
      surface.append("³");
      Add(surface, reading, type, canonical_pron);
    }
  }
  return absl::OkStatus();
}

namespace {
bool IsMozcCounterSuffix(absl::string_view pos) {
  // TODO: What else should go here?
  return absl::StartsWith(pos, "名詞,接尾,助数詞,");  // e.g. パック, 部屋
}

absl::StatusOr<std::optional<std::pair<std::string, std::string>>>
ParseMozcEntry(absl::Span<const std::string> w,
               const absl::flat_hash_set<int>& counter_suffix_ids) {
  if (w.size() > 6 && (w[5] == "ZIP_CODE" || w[5] == "SPELLING_CORRECTION")) {
    return std::nullopt;
  }
  int lid;
  RET_CHECK(absl::SimpleAtoi(w[1], &lid));
  int rid;
  RET_CHECK(absl::SimpleAtoi(w[2], &rid));
  if (lid != rid) return std::nullopt;
  if (!counter_suffix_ids.contains(lid)) return std::nullopt;
  const absl::string_view surface = w[4];
  if (absl::StrContains(surface, '|')) return std::nullopt;
  const absl::string_view pron = RemoveAccent(w[0]);
  if (absl::StrContains(pron, '|')) return std::nullopt;

  if (IsExcluded(surface, pron)) return std::nullopt;

  return std::pair<std::string, std::string>(NormalizeSurface(surface), pron);
}

absl::StatusOr<absl::flat_hash_map<std::string, std::vector<std::string>>>
LoadMozcEntries(absl::string_view mozc_dictionary_dir) {
  absl::flat_hash_map<std::string, std::string> readings;
  ABSL_ASSIGN_OR_RETURN(
      const auto pos_id,
      LoadMozcIdDef(absl::StrCat(mozc_dictionary_dir, "/id.def")));
  absl::flat_hash_set<int> counter_suffix_ids;
  for (const auto& [k, v] : pos_id) {
    if (IsMozcCounterSuffix(v)) counter_suffix_ids.insert(k);
  }
  absl::flat_hash_map<std::string, std::vector<std::string>> result;
  const std::string dic_files =
      absl::StrCat(mozc_dictionary_dir, "/dictionary*.txt");
  ABSL_ASSIGN_OR_RETURN(auto files, filesystem::Match(dic_files));
  absl::c_sort(files);
  for (const auto& fn : files) {
    LOG(INFO) << "Loading " << fn;
    ABSL_ASSIGN_OR_RETURN(auto input,
                          filesystem::NewReadableFileAsStatusOr(fn));
    std::string line;
    while (input->ReadLine(&line)) {
      const std::vector<std::string> fields = absl::StrSplit(line, '\t');
      ABSL_ASSIGN_OR_RETURN(
          (const std::optional<std::pair<std::string, std::string>> entry),
          ParseMozcEntry(fields, counter_suffix_ids));
      if (!entry.has_value()) continue;
      result[std::move(entry->first)].push_back(std::move(entry->second));
    }
  }
  return result;
}

}  // namespace

absl::Status SuffixWordMapBuilder::LoadMozc(
    absl::string_view mozc_dictionary_dir) {
  ABSL_ASSIGN_OR_RETURN(
      const auto pos_id,
      LoadMozcIdDef(absl::StrCat(mozc_dictionary_dir, "/id.def")));
  absl::flat_hash_set<int> counter_suffix_ids;
  for (const auto& [k, v] : pos_id) {
    if (IsMozcCounterSuffix(v)) counter_suffix_ids.insert(k);
  }

  const std::string dic_files =
      absl::StrCat(mozc_dictionary_dir, "/dictionary*.txt");
  ABSL_ASSIGN_OR_RETURN(auto files, filesystem::Match(dic_files));
  absl::c_sort(files);
  for (const auto& fn : files) {
    LOG(INFO) << "Loading " << fn;
    ABSL_ASSIGN_OR_RETURN(auto input,
                          filesystem::NewReadableFileAsStatusOr(fn));
    std::string line;
    while (input->ReadLine(&line)) {
      const std::vector<std::string> fields = absl::StrSplit(line, '\t');
      ABSL_RETURN_IF_ERROR(LoadMozcEntry(fields, counter_suffix_ids));
    }
  }
  return absl::OkStatus();
}

absl::Status SuffixWordMapBuilder::LoadMozcForTenji(
    absl::string_view mozc_readings_dictionary_dir,
    absl::string_view mozc_prons_dictionary_dir) {
  ABSL_ASSIGN_OR_RETURN(
      (const absl::flat_hash_map<std::string, std::vector<std::string>>
           reading_entries),
      LoadMozcEntries(mozc_readings_dictionary_dir));
  ABSL_ASSIGN_OR_RETURN(
      (const absl::flat_hash_map<std::string, std::vector<std::string>>
           pron_entries),
      LoadMozcEntries(mozc_prons_dictionary_dir));
  std::vector<std::pair<std::string, std::string>> entries;
  for (const auto& [surface, prons] : pron_entries) {
    for (const absl::string_view pron : prons) {
      const auto it = reading_entries.find(surface);
      if (it == reading_entries.end()) continue;
      for (const auto& reading : it->second) {
        if (FuzzyPronEq(reading, pron)) {
          ABSL_ASSIGN_OR_RETURN(std::string tenji_reading,
                                ConvertToTenjiReading(reading, pron));
          entries.emplace_back(surface, std::move(tenji_reading));
          break;
        }
      }
    }
  }
  absl::c_sort(entries);
  for (const auto& [surface, pron] : entries) {
    Add(surface, pron, "", "", /*comment=*/"mozc");
  }
  return absl::OkStatus();
}

absl::Status SuffixWordMapBuilder::LoadMozcEntry(
    absl::Span<const std::string> w,
    const absl::flat_hash_set<int>& counter_suffix_ids) {
  ABSL_ASSIGN_OR_RETURN(
      (const std::optional<std::pair<std::string, std::string>> entry),
      ParseMozcEntry(w, counter_suffix_ids));
  if (!entry.has_value()) return absl::OkStatus();
  const auto& [surface, pron] = *entry;
  Add(surface, pron, "", "", /*comment=*/"mozc");
  return absl::OkStatus();
}

void SuffixWordMapBuilder::Add(absl::string_view surface,
                               absl::string_view reading,
                               absl::string_view type,
                               absl::string_view canonical_pron,
                               absl::string_view comment) {
  auto ins = entries_[surface].emplace(reading, EntryInfo{});
  auto& entry = ins.first->second;
  if (ins.second || !type.empty()) {
    entry.type = std::string(type);
    entry.canonical_pron = std::string(canonical_pron);
    entry.comment = comment;
  }
}

absl::Status SuffixWordMapBuilder::LoadManual(absl::string_view filename) {
  ABSL_ASSIGN_OR_RETURN(auto input,
                        filesystem::NewReadableFileAsStatusOr(filename));
  std::string line;
  io::LTSV ltsv;
  std::size_t line_num = 0;

  while (input->ReadLine(&line)) {
    ++line_num;
    if (line.empty() || line.front() == '#') continue;
    ABSL_RETURN_IF_ERROR(io::FromLTSVLine(line, ltsv))
        << " at " << filename << " on line " << line_num << ":\n"
        << line;
    absl::string_view surface;
    absl::string_view pron;
    absl::string_view reading;
    absl::string_view category;
    absl::string_view canonical_pron;
    absl::string_view canonical_reading;
    for (const auto& [key, value] : ltsv) {
      if (key == "surface") {
        surface = value;
      } else if (key == "pron") {
        pron = value;
      } else if (key == "reading") {
        reading = value;
      } else if (key == "category") {
        category = value;
      } else if (key == "canonical_pron") {
        canonical_pron = value;
      } else if (key == "canonical_reading") {
        canonical_reading = value;
      }
    }

    if (surface.empty()) {
      return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
             << "Malformed input at " << filename << " on line " << line_num
             << ": "
             << "Missing `surface:` key in:\n"
             << line;
    }

    if (pron.empty()) {
      return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
             << "Malformed input at " << filename << " on line " << line_num
             << ": "
             << "Missing `pron:` in\n"
             << line;
    }
    ABSL_RETURN_IF_ERROR(japanese_util::ValidatePron(pron))
        << " at " << filename << " on line " << line_num << ":\n"
        << line;
    if (!reading.empty()) {
      ABSL_RETURN_IF_ERROR(japanese_util::ValidatePron(reading))
          << " at " << filename << " on line " << line_num << ":\n"
          << line;
    }
    if (!canonical_pron.empty()) {
      ABSL_RETURN_IF_ERROR(japanese_util::ValidatePron(canonical_pron))
          << " at " << filename << " on line " << line_num << ":\n"
          << line;
    }
    if (!canonical_reading.empty()) {
      ABSL_RETURN_IF_ERROR(japanese_util::ValidatePron(canonical_reading))
          << " at " << filename << " on line " << line_num << ":\n"
          << line;
    }

    std::string pron_or_reading;
    std::string canonical_pron_or_reading;
    switch (pron_type_) {
      case PronType::kProns:
        pron_or_reading = pron;
        canonical_pron_or_reading = canonical_pron;
        break;
      case PronType::kReadings:
        pron_or_reading = !reading.empty() ? reading : pron;
        canonical_pron_or_reading =
            !canonical_reading.empty() ? canonical_reading : canonical_pron;
        break;
      case PronType::kTenji:
        ABSL_ASSIGN_OR_RETURN(pron_or_reading,
                              ConvertToTenjiReading(reading, pron));
        if (!canonical_pron.empty()) {
          ABSL_ASSIGN_OR_RETURN(
              canonical_pron_or_reading,
              ConvertToTenjiReading(canonical_reading, canonical_pron));
        }
        break;
    }

    Add(NormalizeSurface(surface), pron_or_reading, category,
        canonical_pron_or_reading, /*comment=*/"manual");
  }
  return absl::OkStatus();
}

}  // namespace mecari::counter_suffix
