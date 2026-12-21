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
#include <initializer_list>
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
#include "absl/strings/ascii.h"
#include "absl/strings/escaping.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "absl/types/span.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "flatbuffers/string.h"
#include "flatbuffers/vector.h"
#include "marisa/iostream.h"
#include "marisa/keyset.h"
#include "marisa/trie.h"
#include "mecari/filesystem.h"
#include "mecari/io.h"
#include "mecari/japanese_pron_and_lex_accent.h"
#include "mecari/pitch_accent/japanese_pitch_accent_annotation_parser.h"
#include "mecari/semiotic/japanese_monetary_data/japanese_monetary_data.lite.fbs.h"
#include "subako_nlp/unicode/utf8_decode.h"
#include "unicode/locid.h"
#include "unicode/uchar.h"
#include "unicode/unistr.h"

// Paths to files with ISO4217 codes of each subunit type.
ABSL_FLAG(std::string, iso4217_subunits_100, "", "");
ABSL_FLAG(std::string, iso4217_subunits_100_eurozone_legacy, "", "");
ABSL_FLAG(std::string, iso4217_subunits_1000, "", "");
ABSL_FLAG(std::string, iso4217_subunits_5, "", "");
ABSL_FLAG(std::string, iso4217_subunits_0, "", "");

// Paths to TSV mappings from a symbol to ISO4217 code.
ABSL_FLAG(std::string, symbols_to_iso4217, "", "");
ABSL_FLAG(std::string, symbols_to_iso4217_with_country, "", "");
ABSL_FLAG(std::string, symbols_to_iso4217_without_country, "", "");

ABSL_FLAG(std::string, symbols_to_symbols, "",
          "Paths to mappings from symbols to symbols (symbol alisases).");

// Paths to TSV mappings from ISO4217 code to pronunciations.
ABSL_FLAG(std::string, pron_subunit_with_country, "", "");
ABSL_FLAG(std::string, pron_subunit_without_country, "", "");
ABSL_FLAG(std::string, pron_unit_with_country, "", "");
ABSL_FLAG(std::string, pron_unit_without_country, "", "");

ABSL_FLAG(std::string, output, "", "");

namespace mecari {
namespace {
using ::subako_nlp::DecodeUtf8;

// Parses a 2-column TSV file.
// The TSV file may contain #-comments.
// Initial # can be escaped as \#.
absl::Status AddMappingsFromTsvFile(
    absl::string_view path, std::unique_ptr<filesystem::ReadableFile> file,
    absl::flat_hash_map<std::string, std::string>* out) {
  std::string line_buffer;
  std::size_t line_num = 0;
  while (file->ReadLine(&line_buffer)) {
    ++line_num;
    absl::string_view line = line_buffer;
    if (line.empty() || line.front() == '#') continue;
    if (absl::StartsWith(line, "\\#")) line.remove_prefix(1);
    std::vector<std::string> fields =
        absl::StrSplit(line, '\t', absl::SkipEmpty());
    if (fields.size() != 2) {
      return absl::InvalidArgumentError(
          absl::StrCat("Expected 2 fields in ", path, ":", line_num, "\n",
                       absl::Utf8SafeCHexEscape(line_buffer)));
    }
    (*out)[fields[0]] = fields[1];
  }
  return absl::OkStatus();
}

absl::StatusOr<absl::flat_hash_map<std::string, std::string>>
LoadMappingsFromTsvFiles(absl::string_view paths_patterns) {
  absl::flat_hash_map<std::string, std::string> result;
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

template <typename K, typename V>
std::vector<std::pair<K, const V*>> SortedMapEntries(
    const absl::flat_hash_map<K, V>& map) {
  std::vector<std::pair<K, const V*>> sorted_entries;
  sorted_entries.reserve(map.size());
  for (const auto& [k, v] : map) sorted_entries.emplace_back(k, &v);
  absl::c_sort(sorted_entries);
  return sorted_entries;
}

void AsciiKeysToUpper(absl::flat_hash_map<std::string, std::string>* map) {
  absl::flat_hash_map<std::string, std::string> new_map;
  new_map.reserve(map->size());
  for (auto& [key, value] : *map)
    new_map[absl::AsciiStrToUpper(key)] = std::move(value);
  *map = std::move(new_map);
}

flatbuffers::Offset<flatbuffers::String> CreateSharedStringUnlessEmpty(
    flatbuffers::FlatBufferBuilder& fbb, absl::string_view str) {
  if (str.empty()) return {};
  return fbb.CreateSharedString(str.data(), str.size());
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

struct IsoCodeAndCountryType {
  explicit IsoCodeAndCountryType(
      absl::string_view iso_code,
      CurrencyUnitCountryVerbalizationType country_type)
      : iso_code(iso_code), country_type(country_type) {
    std::size_t found = iso_code.find('_');
    if (found == std::string::npos) {
      CHECK_EQ(iso_code.size(), 3) << iso_code;
    } else {  // some code in the input has a special suffix.
      absl::string_view iso_country_code = iso_code.substr(0, found);
      CHECK_EQ(iso_country_code.size(), 3) << iso_country_code;
    }
  }
  IsoCodeAndCountryType() = delete;

  std::string iso_code;
  CurrencyUnitCountryVerbalizationType country_type;
};

std::pair<flatbuffers::Offset<flatbuffers::Vector<const CurrencySymbol*>>,
          flatbuffers::Offset<flatbuffers::Vector<std::uint8_t>>>
BuildSymbolsTrie(
    flatbuffers::FlatBufferBuilder& fbb,
    absl::Span<const std::pair<std::string, const IsoCodeAndCountryType*>>
        key_to_iso4217,
    const absl::flat_hash_map<std::string, std::uint16_t>& iso4217_to_index) {
  marisa::Keyset keyset;
  for (const auto& [key, _] : key_to_iso4217)
    keyset.push_back(key.data(), key.size());
  marisa::Trie trie;
  trie.build(keyset);

  std::vector<CurrencySymbol> currency_symbols(key_to_iso4217.size());
  for (std::size_t i = 0; i < keyset.num_keys(); ++i) {
    const auto& [symbol, iso_info] = key_to_iso4217[i];
    const auto it = iso4217_to_index.find(iso_info->iso_code);
    CHECK(it != iso4217_to_index.end())
        << "ISO code \"" << absl::Utf8SafeCEscape(iso_info->iso_code)
        << "\" not found. Symbol: \"" << absl::Utf8SafeCEscape(symbol) << "\"";
    currency_symbols[keyset[i].id()] =
        CurrencySymbol(it->second, iso_info->country_type);
  }
  const auto currency_symbols_offset =
      fbb.CreateVectorOfStructs(currency_symbols);

  std::ostringstream out;
  marisa::write(out, trie);
  const std::string trie_index_data = std::move(out).str();

  // Marisa requires alignof(uint64_t) alignment, as it stores 64-bit
  // integers for vector lengths.
  fbb.ForceVectorAlignment(trie_index_data.size(), sizeof(std::uint8_t), 8);
  return {currency_symbols_offset,
          fbb.CreateVector(
              reinterpret_cast<const std::uint8_t*>(trie_index_data.data()),
              trie_index_data.size())};
}

// Adds ALL CAPS and Capitalized symbol variants.
// Assumes that the symbols are lowercase to begin with.
void AddSymbolCaseVariants(
    absl::flat_hash_map<std::string, IsoCodeAndCountryType>* map) {
  std::vector<std::pair<std::string, IsoCodeAndCountryType>> variants;
  const auto add = [&](absl::string_view symbol, IsoCodeAndCountryType data) {
    if (!map->contains(symbol)) variants.emplace_back(symbol, data);
  };
  for (const auto& [symbol, data] : *map) {
    // Add Capitalized.
    {
      absl::string_view prefix = symbol;
      while (!prefix.empty()) {
        std::size_t len;
        const char32_t cp = DecodeUtf8(prefix, &len);
        if (u_hasBinaryProperty(cp, UCHAR_CASE_SENSITIVE)) {
          std::string uppercase_cp;
          icu::UnicodeString::fromUTF8(prefix.substr(0, len))
              .toUpper(icu::Locale::getJapanese())
              .toUTF8String(uppercase_cp);
          add(absl::StrCat(symbol.substr(0, symbol.size() - prefix.size()),
                           uppercase_cp, prefix.substr(len)),
              data);
          break;
        }
        prefix.remove_prefix(len);
      }
    }

    // Add ALL-CAPS
    {
      auto icu_str = icu::UnicodeString::fromUTF8(symbol).toUpper(
          icu::Locale::getJapanese());
      std::string tmp;
      add(icu_str.toUTF8String(tmp), data);
    }
  }
  for (auto& variant : variants) map->emplace(std::move(variant));
}

absl::Status Run() {
  const std::string output_path = absl::GetFlag(FLAGS_output);
  if (output_path.empty())
    return absl::InvalidArgumentError("--output_path is required");

  // ISO 4217 codes and their subunit types.
  absl::flat_hash_map<std::string, CurrencySubunitsType> iso4217_to_subunit;
  absl::flat_hash_set<std::string> iso4217_eurozone_legacy_set;
  {
    ABSL_ASSIGN_OR_RETURN(
        auto iso4217_subunits_100,
        LoadStringsFromTxtFiles(absl::GetFlag(FLAGS_iso4217_subunits_100)));
    ABSL_ASSIGN_OR_RETURN(auto iso4217_subunits_100_eurozone_legacy,
                          LoadStringsFromTxtFiles(absl::GetFlag(
                              FLAGS_iso4217_subunits_100_eurozone_legacy)));
    iso4217_eurozone_legacy_set = {iso4217_subunits_100_eurozone_legacy.begin(),
                                   iso4217_subunits_100_eurozone_legacy.end()};
    ABSL_ASSIGN_OR_RETURN(
        auto iso4217_subunits_1000,
        LoadStringsFromTxtFiles(absl::GetFlag(FLAGS_iso4217_subunits_1000)));
    ABSL_ASSIGN_OR_RETURN(
        auto iso4217_subunits_5,
        LoadStringsFromTxtFiles(absl::GetFlag(FLAGS_iso4217_subunits_5)));
    ABSL_ASSIGN_OR_RETURN(
        auto iso4217_subunits_0,
        LoadStringsFromTxtFiles(absl::GetFlag(FLAGS_iso4217_subunits_0)));
    iso4217_to_subunit.reserve(iso4217_subunits_100.size() +
                               iso4217_subunits_100_eurozone_legacy.size() +
                               iso4217_subunits_1000.size() +
                               iso4217_subunits_5.size() +
                               iso4217_subunits_0.size());
    const auto add = [&](auto& map, CurrencySubunitsType type) {
      for (auto& code : map) {
        absl::AsciiStrToUpper(&code);
        auto insert_result = iso4217_to_subunit.emplace(std::move(code), type);
        if (!insert_result.second)
          return absl::InvalidArgumentError(
              absl::StrCat("Duplicate ISO code ", insert_result.first->first));
      }
      return absl::OkStatus();
    };
    ABSL_RETURN_IF_ERROR(
        add(iso4217_subunits_100, CurrencySubunitsType::HUNDRED));
    ABSL_RETURN_IF_ERROR(add(iso4217_subunits_100_eurozone_legacy,
                             CurrencySubunitsType::HUNDRED));
    ABSL_RETURN_IF_ERROR(
        add(iso4217_subunits_1000, CurrencySubunitsType::THOUSAND));
    ABSL_RETURN_IF_ERROR(add(iso4217_subunits_5, CurrencySubunitsType::FIVE));
    ABSL_RETURN_IF_ERROR(add(iso4217_subunits_0, CurrencySubunitsType::NONE));
  }

  // Mappings of symbols to the ISO 4217 codes.
  absl::flat_hash_map<std::string, IsoCodeAndCountryType> symbol_to_iso4217;
  {
    ABSL_ASSIGN_OR_RETURN(
        const auto symbols_to_iso4217,
        LoadMappingsFromTsvFiles(absl::GetFlag(FLAGS_symbols_to_iso4217)));
    ABSL_ASSIGN_OR_RETURN(const auto symbols_to_iso4217_with_country,
                          LoadMappingsFromTsvFiles(absl::GetFlag(
                              FLAGS_symbols_to_iso4217_with_country)));
    ABSL_ASSIGN_OR_RETURN(const auto symbols_to_iso4217_without_country,
                          LoadMappingsFromTsvFiles(absl::GetFlag(
                              FLAGS_symbols_to_iso4217_without_country)));
    const auto add = [&](const auto& map,
                         CurrencyUnitCountryVerbalizationType type) {
      for (const auto& [symbol, code] : map) {
        CHECK(!code.empty())
            << "Empty ISO code for symbol->code mapping: " << symbol;
        auto insert_result = symbol_to_iso4217.insert(
            {symbol, IsoCodeAndCountryType(absl::AsciiStrToUpper(code), type)});
        if (!insert_result.second)
          return absl::InvalidArgumentError(
              absl::StrCat("Duplicate symbol ", insert_result.first->first));
      }
      return absl::OkStatus();
    };
    ABSL_RETURN_IF_ERROR(
        add(symbols_to_iso4217, CurrencyUnitCountryVerbalizationType::ANY));
    ABSL_RETURN_IF_ERROR(
        add(symbols_to_iso4217_with_country,
            CurrencyUnitCountryVerbalizationType::WITH_COUNTRY));
    ABSL_RETURN_IF_ERROR(
        add(symbols_to_iso4217_without_country,
            CurrencyUnitCountryVerbalizationType::WITHOUT_COUNTRY));

    // Add ISO codes themselves as symbols.
    absl::flat_hash_map<std::string, std::string> iso_code_map;
    iso_code_map.reserve(iso4217_to_subunit.size());
    for (const auto& [code, _] : iso4217_to_subunit) {
      iso_code_map[code] = code;
      iso_code_map[absl::AsciiStrToLower(code)] = code;
    }
    ABSL_RETURN_IF_ERROR(
        add(iso_code_map, CurrencyUnitCountryVerbalizationType::ANY));
  }

  // Symbol-to-symbol mappings:
  {
    ABSL_ASSIGN_OR_RETURN(
        const auto sym_to_sym,
        LoadMappingsFromTsvFiles(absl::GetFlag(FLAGS_symbols_to_symbols)));
    for (const auto& [key, value] : sym_to_sym) {
      CHECK(!key.empty()) << "Invalid symbol-to-symbol mapping \"\"->\""
                          << absl::Utf8SafeCHexEscape(value) << "\"";
      const auto it = symbol_to_iso4217.find(value);
      if (it == symbol_to_iso4217.end())
        return absl::InvalidArgumentError(absl::StrCat(
            "Invalid symbol-to-symbol mapping ", absl::Utf8SafeCHexEscape(key),
            " -> ", absl::Utf8SafeCHexEscape(value),
            " (target symbol not found)"));
      auto insert_result = symbol_to_iso4217.insert({key, it->second});
      if (!insert_result.second)
        return absl::InvalidArgumentError(
            absl::StrCat("Duplicate symbol-to-symbol mapping key ",
                         insert_result.first->first));
    }
  }

  AddSymbolCaseVariants(&symbol_to_iso4217);

  // Pron maps. Keys are ISO 4217 codes.
  ABSL_ASSIGN_OR_RETURN(
      auto pron_subunit_with_country,
      LoadMappingsFromTsvFiles(absl::GetFlag(FLAGS_pron_subunit_with_country)));
  ABSL_ASSIGN_OR_RETURN(auto pron_subunit_without_country,
                        LoadMappingsFromTsvFiles(
                            absl::GetFlag(FLAGS_pron_subunit_without_country)));
  ABSL_ASSIGN_OR_RETURN(
      auto pron_unit_with_country,
      LoadMappingsFromTsvFiles(absl::GetFlag(FLAGS_pron_unit_with_country)));
  ABSL_ASSIGN_OR_RETURN(
      auto pron_unit_without_country,
      LoadMappingsFromTsvFiles(absl::GetFlag(FLAGS_pron_unit_without_country)));
  for (auto* map : {&pron_subunit_with_country, &pron_subunit_without_country,
                    &pron_unit_with_country, &pron_unit_without_country}) {
    AsciiKeysToUpper(map);
    for (const auto& [key, value] : *map) {
      ABSL_RETURN_IF_ERROR(ValidatePron(value)) << " for " << key;
    }
  }

  flatbuffers::FlatBufferBuilder fbb;

  const auto sorted_iso4217_to_subunit = SortedMapEntries(iso4217_to_subunit);
  absl::flat_hash_map<std::string, std::uint16_t> iso4217_to_index;
  iso4217_to_index.reserve(iso4217_to_subunit.size());
  for (auto& [iso, _] : sorted_iso4217_to_subunit) {
    iso4217_to_index.emplace(iso, iso4217_to_index.size());
  }

  struct CurrencyInfoProns {
    flatbuffers::Offset<flatbuffers::String> unit_with_country,
        unit_without_country, subunit_with_country, subunit_without_country;
  };
  std::vector<CurrencyInfoProns> prons;
  prons.reserve(sorted_iso4217_to_subunit.size());
  for (const auto& [code, _] : sorted_iso4217_to_subunit) {
    prons.push_back(CurrencyInfoProns{
        CreateSharedStringUnlessEmpty(fbb, pron_unit_with_country[code]),
        CreateSharedStringUnlessEmpty(fbb, pron_unit_without_country[code]),
        CreateSharedStringUnlessEmpty(fbb, pron_subunit_with_country[code]),
        CreateSharedStringUnlessEmpty(fbb, pron_subunit_without_country[code]),
    });
  }

  std::vector<flatbuffers::Offset<flatbuffers::String>> fb_iso_codes;
  fb_iso_codes.reserve(sorted_iso4217_to_subunit.size());
  for (const auto& [code, _] : sorted_iso4217_to_subunit)
    fb_iso_codes.push_back(fbb.CreateSharedString(code));
  const auto currencies_offset =
      fbb.CreateVector<flatbuffers::Offset<CurrencyInfo>>(
          sorted_iso4217_to_subunit.size(), [&](std::size_t i) {
            const auto& [iso_code, subunits_type] =
                sorted_iso4217_to_subunit[i];
            const auto& pron = prons[i];
            return CreateCurrencyInfo(
                fbb, fb_iso_codes[i], *subunits_type, pron.unit_with_country,
                pron.unit_without_country, pron.subunit_with_country,
                pron.subunit_without_country,
                /*eurozone_legacy=*/
                iso4217_eurozone_legacy_set.contains(
                    absl::AsciiStrToUpper(iso_code)));
          });

  // Build currency info
  std::vector<flatbuffers::Offset<CurrencyInfo>> currency_infos;

  auto entries = SortedMapEntries(symbol_to_iso4217);
  const auto [currency_symbols_offset, trie_offset] =
      BuildSymbolsTrie(fbb, entries, iso4217_to_index);

  std::uint32_t max_symbol_len = 0;
  for (auto& [k, _] : entries) {
    if (k.size() > max_symbol_len) max_symbol_len = k.size();
    absl::c_reverse(k);
  }
  const auto [reverse_currency_symbols_offset, reverse_trie_offset] =
      BuildSymbolsTrie(fbb, entries, iso4217_to_index);

  fbb.Finish(CreateJapaneseMonetaryDataBuffer(
      fbb, currencies_offset, currency_symbols_offset, trie_offset,
      reverse_currency_symbols_offset, reverse_trie_offset, max_symbol_len));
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
