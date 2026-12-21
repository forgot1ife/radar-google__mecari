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

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/base/optimization.h"
#include "absl/container/btree_map.h"
#include "absl/container/btree_set.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/log/check.h"
#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_replace.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "gloop/util/csv/parser.h"
#include "gloop/util/gtl/value_or_die.h"
#include "gloop/util/status/ret_check.h"
#include "google/protobuf/message.h"
#include "mecari/corpus.pb.h"
#include "mecari/filesystem.h"
#include "mecari/fuzzy_pron/japanese_fuzzy_pron_match.h"
#include "mecari/input_normalization.h"
#include "mecari/io.h"
#include "mecari/japanese_moras.h"
#include "mecari/japanese_util.h"
#include "mecari/model.pb.h"
#include "mecari/pron_converter/convert_to_tenji_reading.h"
#include "mecari/pron_converter/pron_aligner_data.h"
#include "mecari/pron_converter/pron_converter.h"
#include "mecari/pron_type.h"
#include "mecari/proto_util.h"
#include "re2/re2.h"
#include "subako_nlp/unicode/utf8_decode.h"

namespace mecari::import {
namespace {
using ::subako_nlp::FirstUtf8CodePointLen;
using Entry = std::vector<std::string>;

void NormalizeDictionarySurface(std::string* dic_surface) {
  // Decapitalize ASCII words to reduce duplication.
  // Note that words in all caps are not modified.
  //
  // Examples:
  // Energy => energy
  // NASA => NASA
  // X => X
  if (*dic_surface != "’") absl::StrReplaceAll({{"’", "'"}}, dic_surface);
  absl::string_view surface = *dic_surface;
  if (surface.size() > 1 && absl::c_all_of(surface, absl::ascii_isascii) &&
      absl::ascii_isupper(surface[0]) &&
      absl::c_all_of(surface.substr(1), absl::ascii_islower)) {
    absl::AsciiStrToLower(dic_surface);
  }
}

bool InitializeCost(absl::string_view slid, absl::string_view srid,
                    absl::string_view scost, Token* token) {
  int lid, rid, cost;
  if (!absl::SimpleAtoi(slid, &lid) || !absl::SimpleAtoi(srid, &rid) ||
      !absl::SimpleAtoi(scost, &cost))
    return false;
  token->set_lid(lid);
  token->set_rid(rid);
  token->set_cost(cost);
  return true;
}

std::string UnidicKey(const Entry& w) {
  return absl::StrCat(w[31], ",", w[32]);
}

std::string BCCWJKey(const Entry& w) { return absl::StrCat(w[10], ",", w[11]); }

bool IsValidPron(absl::string_view pron) {
  static const LazyRE2 valid_pron_re = {"^[\\p{Hiragana}ー]+$"};
  return RE2::PartialMatch(RemoveAccentAnnotation(pron), *valid_pron_re);
}

bool ContainsJapaneseCharacters(absl::string_view text) {
  static LazyRE2 kRe = {R"([\p{Hiragana}\p{Katakana}\p{Han}ー々])"};
  return RE2::PartialMatch(text, *kRe);
}

}  // namespace

bool InitializeToken(
    absl::string_view surface, absl::string_view reading,
    absl::string_view pron, PronType pron_type, Token* token,
    const japanese_pron_aligner::PronAlignerData* pron_aligner_data) {
  token->set_surface(gtl::ValueOrDie(NormalizeText(surface)));
  std::string normalized_reading = gtl::ValueOrDie(NormalizeText(reading));
  japanese_util::ToHiragana(&normalized_reading);
  if (token->pron_parts().empty()) token->add_pron_parts();
  CHECK_EQ(token->pron_parts_size(), 1)
      << "surface [" << surface << "] pron [" << reading << "] token:\n"
      << google::protobuf::Utf8Format(*token);
  auto& pron_part = *token->mutable_pron_parts(0);
  std::string converted_pron;
  switch (pron_type) {
    case PronType::kProns:
      QCHECK(pron_aligner_data != nullptr);
      converted_pron = japanese_pron_converter::ToPron(
          *pron_aligner_data, token->surface(), normalized_reading);
      if (!pron.empty()) {
        std::string tmp = std::string(pron);
        japanese_util::ToHiragana(&tmp);
        if (FuzzyPronMatch(tmp, converted_pron))
          converted_pron = std::move(tmp);
      }
      break;
    case PronType::kReadings:
      converted_pron = std::move(normalized_reading);
      break;
    case PronType::kTenji:
      QCHECK(pron_aligner_data != nullptr);
      converted_pron = japanese_pron_converter::ToPron(
          *pron_aligner_data, token->surface(), normalized_reading,
          japanese_pron_converter::ToPronConversionOptions{
              .mode =
                  japanese_pron_converter::ToPronConversionOptions::kForTenji});
      if (!pron.empty()) {
        std::string tmp = std::string(pron);
        japanese_util::ToHiragana(&tmp);
        // In Japanese Braille, 言う/云う/いう is written いう even when UniDic
        // lists reading=ユウ, pron=ユー. Keep the いう returned by ToPron().
        const bool is_say_iu_override =
            (token->surface() == "いう" || token->surface() == "言う" ||
             token->surface() == "云う") &&
            (normalized_reading == "ゆう" || normalized_reading == "ゆー");
        if (!is_say_iu_override && FuzzyPronMatch(tmp, converted_pron)) {
          absl::StatusOr<std::string> result =
              ConvertToTenjiReading(normalized_reading, tmp);
          CHECK_OK(result.status());
          converted_pron = *std::move(result);
        }
      }
      PreserveArchaicWiWe(*pron_aligner_data, token->surface(), converted_pron);
      break;
  }

  pron_part.set_pron(std::move(converted_pron));

  const auto normalized_pron = RemoveAccentAnnotation(pron_part.pron());

  if (normalized_pron.empty() || normalized_pron == "*" ||
      !IsValidPron(normalized_pron)) {
    if (japanese_util::IsKana(token->surface()) && token->surface() != "・") {
      pron_part.set_pron(japanese_util::ToHiragana(token->surface()));
    } else {
      pron_part.set_pron("*");
    }
  }

  return !token->surface().empty();
}

std::string ConcatProns(const Token& token) {
  std::string result;
  std::size_t len = 0;
  for (const auto& part : token.pron_parts()) len += part.pron().size();
  result.reserve(len);
  for (const auto& part : token.pron_parts()) result.append(part.pron());
  return result;
}

absl::Status NormalizeToken(Token* token) {
  {
    ABSL_ASSIGN_OR_RETURN(std::string normalized_surface,
                          NormalizeAndRewrite(token->surface()));
    token->set_surface(std::move(normalized_surface));
  }
  for (auto& pron_part : *token->mutable_pron_parts()) {
    ABSL_ASSIGN_OR_RETURN(std::string normalized_pron,
                          NormalizeText(pron_part.pron()));
    pron_part.set_pron(std::move(normalized_pron));
  }

  for (const auto& part : token->pron_parts()) {
    if (part.pron().empty() || part.pron() == "*" ||
        !IsValidPron(part.pron())) {
      token->clear_pron_parts();
      if (japanese_util::IsKana(token->surface()) && token->surface() != "・") {
        token->add_pron_parts()->set_pron(
            japanese_util::ToHiragana(token->surface()));
      } else {
        token->add_pron_parts()->set_pron("*");
      }
    }
  }

  return absl::OkStatus();
}

void RemoveMozcAccentAnnotation(std::string* pron) {
  static const LazyRE2 mozc_accent_re = {R"(_\d+(,\d+)*)"};
  RE2::GlobalReplace(pron, *mozc_accent_re, "");
}

std::string RemoveAccentAnnotation(absl::string_view pron) {
  static const LazyRE2 accent_markers_re = {"['/_]"};
  std::string output = std::string(pron);
  RemoveMozcAccentAnnotation(&output);
  RE2::GlobalReplace(&output, *accent_markers_re, "");
  CHECK(!absl::StrContains(output, "'"));
  return output;
}

std::string GetTokenKey(const Token& token) {
  return absl::StrCat(token.surface(), "\t",
                      RemoveAccentAnnotation(ConcatProns(token)));
}

absl::Status LoadRawCorpus(absl::string_view filename, TrainingCorpus* corpus) {
  LOG(INFO) << "Loading raw corpus from " << filename << " ...";
  ABSL_ASSIGN_OR_RETURN(const auto files, io::GetFilenames(filename));
  const std::size_t num_sentences_start = corpus->sentences_size();
  for (const auto& path : files) {
    LOG(INFO) << "  Loading " << path << " ...";
    ABSL_ASSIGN_OR_RETURN(auto input,
                          filesystem::NewReadableFileAsStatusOr(path));
    std::string line;
    const std::size_t num_sentences_before = corpus->sentences_size();
    ABSL_RETURN_IF_ERROR(io::ReadTextOrXzFileLinesWithStatus(
        path, [&](absl::string_view input_line) -> absl::Status {
          ABSL_ASSIGN_OR_RETURN(line, NormalizeText(input_line));
          if (line.empty()) return absl::OkStatus();
          auto* token = corpus->add_sentences()->add_tokens();
          token->set_surface(line);
          token->set_token_type(Token::COMPOUND);
          return absl::OkStatus();
        }));
    LOG(INFO) << "  Loaded "
              << (corpus->sentences_size() - num_sentences_before)
              << " sentences";
  }
  LOG(INFO) << "Loaded " << (corpus->sentences_size() - num_sentences_start)
            << " sentences";

  return absl::OkStatus();
}

void ReplaceSayIuWithYuu(TextDictionary& dictionary) {
  for (Token& entry : *dictionary.mutable_entries()) {
    if (!entry.pron_parts().empty() &&
        absl::StartsWith(entry.surface(), "言う") &&
        absl::StartsWith(entry.pron_parts(0).pron(), "いう")) {
      entry.mutable_pron_parts(0)->mutable_pron()->replace(0, 6, "ゆー");
    }
  }
}

absl::string_view GetDigitSpelling(absl::string_view pron, int digit) {
  DCHECK(digit >= 0 && digit <= 9);
  switch (digit) {
    case 0:
      return pron == "まる" ? "丸" : "零";
    case 1:
      return pron == "わん" ? "ワン" : "一";
    case 2:
      return pron == "つー" ? "ツー" : "二";
    case 3:
      return pron == "すりー" ? "スリー" : "三";
    case 4:
      return pron == "ふぉー" ? "フォー" : "四";
    case 5:
      return pron == "ふぁいぶ" ? "ファイブ" : "五";
    case 6:
      return pron == "しっくす" ? "シックス" : "六";
    case 7:
      return pron == "せぶん" ? "セブン" : "七";
    case 8:
      return pron == "えいと" ? "エイト" : "八";
    case 9:
      return pron == "ないん" ? "ナイン" : "九";
  }
  ABSL_UNREACHABLE();
}

absl::Status LoadUnidicDictionary(
    absl::string_view filename, PronType pron_type,
    TextDictionary* text_dictionary,
    const japanese_pron_aligner::PronAlignerData* pron_aligner_data) {
  if (pron_type != PronType::kReadings && pron_aligner_data == nullptr) {
    return absl::InvalidArgumentError(
        "PronAlignerData is required when pron_type is not kReadings");
  }
  ABSL_ASSIGN_OR_RETURN(auto input,
                        filesystem::NewReadableFileAsStatusOr(filename));

  auto is_space = [](const Entry& w) {
    return (w[4] == "記号" && w[5] == "空白");
  };

  auto is_symbol = [](const Entry& w) { return w[4] == "補助記号"; };

  // Removes noisy entries.
  auto is_invalid = [pron_type](const Token& token) {
    static const auto* const kInvalidSurfaces =
        new absl::flat_hash_set<absl::string_view>{{
            "00",

            // These interfere with semiotic classes:
            "1,2",
            "1、2",
            "1千",
            "2,3",
            "2、3",
            "2千",
            "2百",
            "3,4",
            "3、4",
            "3千",
            "3百",
            "4,5",
            "4、5",
            "4千",
            "4百",
            "5,6",
            "5、6",
            "5、6千",
            "5千",
            "5百",
            "6,7",
            "6、7",
            "6千",
            "6百",
            "7,8",
            "7、8",
            "7千",
            "7百",
            "8,9",
            "8、9",
            "8千",
            "8百",
            "9千",
            "9百",

            // "*" pron prevents correct segmentation
            "=3",

            // We prefer this as 2 tokens.
            "www.",
            // We have our own entry for www that has 3 parts.
            "www",
            "WWW",

            // surface:801 pron:やおい_0 pos:名詞,普通名詞,一般,*
            "801",

            // まだまだ should always be 2 tokens, so that the correct
            // pitch accents can be assigned: ^ま!だ ^ま!だ
            "まだまだ",

            // We handle these via counter suffix modification.
            // Exclude them from the dictionary so that we have the same
            // segmentation regardless of whether the boundary is forced, as
            // happens when there is a space in between or the number is
            // annotated with markup.
            "1人",
            "1人1人",
            "2人",
            "一塁",
            "2塁",
            "二塁",
            "一、二塁",

            // Excludes arachic word "思い出で"/"おもいいで",
            // note that this word can still be read with "思い"+"出で".
            // Excluding this word improves normalization for "思い出".
            "思い出で",
            "思い出でれ",
            "思い出でりゃ",
            "思い出でよ",
            "思い出でろ",
            "思い出でよ",
            "思い出でよう",
            "思い出でよっ",
            "思い出でよふ",
            "思い出で",
            "思い出でる",
            "思い出でん",
            "思い出でる",
            "思い出でん",
            "思い出で",
        }};
    static const auto* kInvalidSurfaceProns = new absl::flat_hash_set<
        std::pair<absl::string_view, absl::string_view>>{{
        // These number prons are handled by semiotics and sandhi.
        // Remove them for segmentation and pron subnode consistency.
        // clang-format off
        {"1", "いっ"},           {"一", "いっ"},
        {"8", "はっ"},           {"八", "はっ"},
        {"二十", "にじゅっ"},     {"二十", "にじゅー"},
        {"二十", "にじゅう"},     {"三十", "さんじゅっ"},
        {"三十", "さんじゅー"},   {"三十", "さんじゅう"},
        {"四十", "よんじゅっ"},   {"四十", "よんじゅー"},
        {"四十", "よんじゅう"},   {"五十", "ごじゅっ"},
        {"五十", "ごじゅー"},     {"五十", "ごじゅう"},
        {"六十", "ろくじゅっ"},   {"六十", "ろくじゅー"},
        {"六十", "ろくじゅう"},   {"七十", "ななじゅっ"},
        {"七十", "ななじゅー"},   {"七十", "ななじゅう"},
        {"八十", "はちじゅっ"},   {"八十", "はちじゅー"},
        {"八十", "はちじゅう"},   {"九十", "きゅーじゅっ"},
        {"九十", "きゅーじゅー"}, {"九十", "きゅーじゅう"},
        // clang-format on

        // We prefer the えぬえちけー pron for NHK
        {"NHK", "えぬえいちけー"},

        // Drop UniDic letter-sequence reading for NISA (read as にーさ).
        {"NISA", "えぬあいえすえー"},

        // Prefer separate "." and "com" for consistent segmentation.
        {".com", "どっとこむ"},

        // Discriminatory reading.
        {"聾話", "つんぼばなし"},

        // Corrupted UniDic entries with dropped stem kanji (意志推量形):
        // orth=よふ (見る/ミヨー), こふ (明く/アコー), ろふ (有る/アロー),
        // plus archaic よふ -> ヨー (様/良い/酔う) that hijacks よふかし.
        {"よふ", "みよー"},
        {"よふ", "みよふ"},
        {"よふ", "よー"},
        {"こふ", "あこー"},
        {"こふ", "あこふ"},
        {"ろふ", "あろー"},
        {"ろふ", "あろふ"},
    }};
    if (pron_type == PronType::kTenji) {
      // Tenji keeps Arabic digits as Braille digits rather than English words.
      static const auto* const kTenjiInvalidEnglishDigits =
          new absl::flat_hash_set<
              std::pair<absl::string_view, absl::string_view>>{{
              {"1", "わん"},
              {"2", "つー"},
              {"3", "すりー"},
              {"4", "ふぉー"},
              {"5", "ふぁいぶ"},
              {"6", "しっくす"},
              {"7", "せぶん"},
              {"8", "えーと"},
              {"8", "えいと"},
              {"9", "ないん"},
          }};
      if (kTenjiInvalidEnglishDigits->contains(
              {token.surface(), token.pron_parts(0).pron()})) {
        return true;
      }
    }
    return kInvalidSurfaces->contains(token.surface()) ||
           kInvalidSurfaceProns->contains(
               {token.surface(), token.pron_parts(0).pron()});
  };

  const absl::flat_hash_map<std::pair<absl::string_view, absl::string_view>,
                            absl::string_view>
      pron_replacements{{
          // {{surface, pron}, replacement pron}
          {{"あっー", "あっ"}, "あーっ"},
          {{"ずっーと", "ずっーと"}, "ずーっと"},
          {{"みゅ", "みゆ"}, "みゅ"},
          {{"チツエロ", "ちっえろ"}, "ちつえろ"},
          {{"ふわふわふわっー", "ふわふわふわっー"}, "ふわふわふわーっ"},
          {{"率いる", "ひきーる"}, "ひきいる"},
          {{"way", "うえー"}, "うぇー"},
          {{"いゝ", "いゝ"}, pron_type == PronType::kProns ? "いー" : "いい"},
          {{"ヷティカン", "ヷてぃかん"}, "ばてぃかん"},
          {{"チェコスロヷキア", "ちぇこすろヷきあ"}, "ちぇこすろばきあ"},
          {{"キシモト", "いーりー"}, "きしもと"},
          // Kana elongation
          {{"アクティビティ", "あくてぃびてぃ"}, "あくてぃびてぃー"},
          {{"アクティヴィティ", "あくてぃびてぃ"}, "あくてぃびてぃー"},
          {{"アメニティ", "あめにてぃ"}, "あめにてぃー"},
          // Not elongated in the dictionary:
          {{"むさぼり食う", "むさぼりくう"},
           pron_type == PronType::kProns ? "むさぼりくー" : "むさぼりくう"},
          // Prefer un-elongated とれいん matching トレイン.
          {{"TRAIN", "とれーん"}, "とれいん"},
          {{"train", "とれーん"}, "とれいん"},
      }};

  absl::flat_hash_set<std::string> imported;
  std::string line;
  while (input->ReadLine(&line)) {
    while (!line.empty() && line.back() == '\r') line.resize(line.size() - 1);
    const auto w = util::csv::ParseLine(line).fields();
    RET_CHECK_GE(w.size(), 33);

    if (is_space(w)) continue;

    const absl::string_view surface = w[0];                        // 東京
    const std::string reading = japanese_util::ToHiragana(w[24]);  // とうきょう
    std::string pron = japanese_util::ToHiragana(w[13]);           // とーきょー
    const absl::string_view pos = w[4];                            // 名詞

    // In Japanese Braille, the う verb ending is not elongated.
    // For such verbs, replace the final ー from `precise_pron` with う.
    if (pron_type == PronType::kTenji && pos == "動詞" &&
        absl::EndsWith(w[9], "-ウ音便") && absl::EndsWith(reading, "う") &&
        absl::EndsWith(pron, "ー")) {
      pron.replace(pron.size() - 3, 3, "う");
    }

    Token token;
    if (!InitializeToken(surface, reading, pron, pron_type, &token,
                         pron_aligner_data))
      continue;
    NormalizeDictionarySurface(token.mutable_surface());
    auto& pron_part = *token.mutable_pron_parts(0);

    // We keep entries with "*" (unknown) prons as they may help segmentation
    // of other words. Segmentation is important as it affects pitch accent
    // assignment.

    // We skip Japanese surfaces with unknown prons, because most of the time
    // we can pronounce them (perhaps with a different segmentation), so
    // we don't want Mecari to ever choose "*" here.
    //
    // We also remove Japanese "symbol" POS entries, as they are redundant
    // or have invalid prons (e.g. ぁ, ヿ).
    //
    // Single code point "*" entries have no effect on segmentation, so we
    // remove them as well.
    if (is_symbol(w)) continue;
    if (pron_part.pron() == "*" &&
        (ContainsJapaneseCharacters(token.surface()) ||
         token.surface().size() == FirstUtf8CodePointLen(token.surface())))
      continue;

    // Surfaces with both * and non-* prons will have their * prons removed
    // later (in `Dictionary::Build`).

    {
      absl::btree_set<int> atype;
      const int moras = LengthInMora(pron_part.pron());
      for (const auto& v : absl::StrSplit(w[28], ',')) {
        int type;
        if (absl::SimpleAtoi(v, &type)) atype.insert(type);
      }

      for (const int n : atype) {
        if (n > moras) {
          // if lex_accent_type already has 'moras', assign both
          // moras and moras - 1.
          if (moras >= 2 && atype.contains(moras))
            pron_part.add_lex_accent_type(moras - 1);
          pron_part.add_lex_accent_type(moras);
        } else {
          pron_part.add_lex_accent_type(n);
        }
      }

      mecari::SortAndUnique(pron_part.mutable_lex_accent_type());
    }

    RET_CHECK(InitializeCost(w[1], w[2], w[3], &token));

    if (is_invalid(token)) continue;

    if (token.pron_parts_size() == 1) {
      const auto replacement =
          pron_replacements.find({token.surface(), token.pron_parts(0).pron()});
      if (replacement != pron_replacements.end())
        token.mutable_pron_parts(0)->set_pron(replacement->second);

      if (token.surface() == "数多く" &&
          token.pron_parts(0).pron() ==
              (pron_type == PronType::kProns ? "かずおーく" : "かずおおく")) {
        // Unidic has 3 here but 1 is correct.
        token.mutable_pron_parts(0)->clear_lex_accent_type();
        token.mutable_pron_parts(0)->add_lex_accent_type(1);
      }

      // Set the spelling for single digit entries.
      if (token.surface().size() == 1 &&
          absl::ascii_isdigit(token.surface()[0])) {
        token.mutable_pron_parts(0)->set_spelling(GetDigitSpelling(
            token.pron_parts(0).pron(), token.surface()[0] - '0'));
      }
    }

    // Save Unidic ID in summary.
    token.set_summary(UnidicKey(w));
    token.set_pos(absl::StrCat(w[4], ",", w[5], ",", w[6], ",", w[7], ",", w[8],
                               ",", w[9]));

    const std::string serialized_token = token.SerializeAsString();
    if (!imported.insert(serialized_token).second) continue;
    *(text_dictionary->add_entries()) = token;
  }

  if (pron_type == PronType::kProns) {
    ReplaceSayIuWithYuu(*text_dictionary);
  }

  return absl::OkStatus();
}

absl::Status LoadNeologdDictionary(
    absl::string_view filename, PronType pron_type,
    TextDictionary* text_dictionary,
    const japanese_pron_aligner::PronAlignerData* pron_aligner_data) {
  if (pron_type != PronType::kReadings && pron_aligner_data == nullptr) {
    return absl::InvalidArgumentError(
        "PronAlignerData is required when pron_type is not kReadings");
  }
  ABSL_ASSIGN_OR_RETURN(const auto files, io::GetFilenames(filename));

  for (const auto& fn : files) {
    LOG(INFO) << "Loading " << fn;
    ABSL_ASSIGN_OR_RETURN(auto input,
                          filesystem::NewReadableFileAsStatusOr(fn));

    std::string line;
    while (input->ReadLine(&line)) {
      const auto w = ::util::csv::ParseLine(line).fields();

      absl::string_view surface = w[0];
      absl::string_view pron = w[11];

      Token token;
      RET_CHECK(InitializeToken(surface, pron, "", pron_type, &token,
                                pron_aligner_data));
      NormalizeDictionarySurface(token.mutable_surface());
      auto& pron_part = *token.mutable_pron_parts(0);
      if (!IsValidPron(pron_part.pron())) {
        LOG(WARNING) << "Invalid pron. skipped:\n"
                     << google::protobuf::Utf8Format(token);
        continue;
      }

      RET_CHECK(InitializeCost(w[1], w[2], w[3], &token));

      // Is it required?
      token.set_surface(absl::StrReplaceAll(token.surface(), {{"・", ""}}));
      pron_part.set_pron(absl::StrReplaceAll(pron_part.pron(), {{"・", ""}}));

      token.set_pos(absl::StrCat(w[4], ",", w[5], ",", w[6], ",", w[7]));
      token.set_summary(absl::StrCat("neologd:", surface, ":", pron));

      RET_CHECK(!token.surface().empty());

      *(text_dictionary->add_entries()) = token;
    }
  }

  return absl::OkStatus();
}

absl::Status LoadBCCWJCorpus(
    absl::string_view filename, const TextDictionary& unidic_dictionary,
    TrainingCorpus* training_corpus, bool singleton_noun_only,
    PronType pron_type,
    const japanese_pron_aligner::PronAlignerData* pron_aligner_data) {
  if (pron_type != PronType::kReadings && pron_aligner_data == nullptr) {
    return absl::InvalidArgumentError(
        "PronAlignerData is required when pron_type is not kReadings");
  }
  absl::btree_map<std::string, std::vector<std::pair<int, const Token*>>>
      corpus_dic;
  absl::flat_hash_map<std::string, const Token*> id2entry;

  for (const auto& token : unidic_dictionary.entries()) {
    RET_CHECK(!token.summary().empty());
    RET_CHECK(!token.pos().empty());
    id2entry[token.summary()] = &token;
    if (absl::StartsWith(token.pos(), "名詞,"))
      corpus_dic[token.surface()].emplace_back(token.cost(), &token);
  }

  std::vector<Entry> corpus;
  ABSL_RETURN_IF_ERROR(
      io::ReadTextOrXzFileLines(filename, [&corpus](absl::string_view line) {
        if (!line.empty()) corpus.emplace_back(absl::StrSplit(line, '\t'));
      }));

  auto is_space = [](const Entry& w) {
    return (w[15] == "記号" && w[16] == "空白");
  };

  auto is_symbol = [](const Entry& w) { return w[15] == "補助記号"; };

  auto rewrite = [](Token* token) {
    auto& pron_part = *token->mutable_pron_parts(0);
    if (token->surface() == "私" && pron_part.pron() == "わたくし")
      pron_part.set_pron("わたし");
    if (token->surface() == "日本" && pron_part.pron() == "にっぽん")
      pron_part.set_pron("にほん");
    if (token->surface() == "kWh" && pron_part.pron() == "きろわっとあわー")
      pron_part.set_pron("きろわっとじ");
  };

  int begin = 0;
  AnnotatedSentence* sentence = nullptr;
  absl::flat_hash_set<std::string> found_in_corpus;
  while (begin < corpus.size()) {
    const bool is_bos = (corpus[begin][9] == "B");

    if (is_bos) {
      if (sentence == nullptr ||
          (sentence != nullptr && sentence->tokens_size() > 0)) {
        sentence = training_corpus->add_sentences();
      }
      while (begin < corpus.size()) {
        if (!is_space(corpus[begin])) break;
        ++begin;
      }
    }

    if (is_space(corpus[begin])) {
      ++begin;
      continue;
    }

    const Entry& w = corpus[begin];

    int cbegin = 0;
    RET_CHECK(absl::SimpleAtoi(w[2], &cbegin));

    int end = begin;
    while (end + 1 < corpus.size()) {
      int cbegin2 = 0;
      RET_CHECK(absl::SimpleAtoi(corpus[end + 1][2], &cbegin2));
      if (cbegin2 != cbegin) break;
      ++end;
    }

    Token token;
    if (begin != end) {
      RET_CHECK(InitializeToken(corpus[begin][23], "*", "", pron_type, &token,
                                pron_aligner_data));
    } else {
      const auto it = id2entry.find(BCCWJKey(w));
      if (it != id2entry.end()) {
        token = *it->second;
      } else {
        RET_CHECK(InitializeToken(w[23], w[24], "", pron_type, &token,
                                  pron_aligner_data));
      }
    }
    auto& pron_part = *token.mutable_pron_parts(0);

    if (is_symbol(w)) pron_part.set_pron("*");

    if (!is_bos && begin > 0 && is_space(corpus[begin - 1])) {
      token.set_has_preceding_space(true);
    }

    rewrite(&token);
    if (!token.surface().empty()) *(sentence->add_tokens()) = token;

    found_in_corpus.insert(token.surface());
    begin = end + 1;
  }

  if (singleton_noun_only) training_corpus->Clear();

  for (auto& it : corpus_dic) {
    if (found_in_corpus.find(it.first) != found_in_corpus.end()) continue;
    std::sort(it.second.begin(), it.second.end());
    auto* out_token = training_corpus->add_sentences()->add_tokens();
    *out_token = *it.second.front().second;
    rewrite(out_token);
    out_token->set_summary("UNIDIC_NOUN_SINGLETON");
    out_token->set_eos(true);

    // Clear Mecab attributes:
    out_token->clear_pos();
    out_token->clear_cost();
    out_token->clear_lid();
    out_token->clear_rid();
  }

  return absl::OkStatus();
}

}  // namespace mecari::import
