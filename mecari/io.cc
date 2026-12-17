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

#include "mecari/io.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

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
#include "gloop/base/sysinfo.h"
#include "gloop/thread/fiber/contrib/bounded_bundle/bounded_bundle.h"
#include "gloop/util/status/ret_check.h"
#include "mecari/corpus.pb.h"
#include "mecari/corpus/concatenate_corpora.h"
#include "mecari/corpus_to_ltsv.h"
#include "mecari/filesystem.h"
#include "mecari/japanese_mcorpus_format.h"
#include "mecari/ltsv.h"
#include "mecari/pitch_accent/japanese_pitch_accent_annotation_parser.h"
#include "mecari/pron_converter/convert_to_tenji_reading.h"
#include "mecari/pron_converter/pron_aligner_data.h"
#include "mecari/pron_type.h"
#include "mecari/proto_util.h"
#include "mecari/xz_decompress.h"

namespace mecari::io {

absl::Status ReadTextOrXzFileLines(absl::string_view path,
                                   std::function<void(absl::string_view)> fn) {
  ABSL_ASSIGN_OR_RETURN(auto input,
                        filesystem::NewReadableFileAsStatusOr(path));
  if (absl::EndsWith(path, ".xz")) {
    std::string contents;
    {
      std::string compressed;
      RET_CHECK(input->ReadAll(&compressed));
      ABSL_RETURN_IF_ERROR(XzDecompress(compressed, &contents));
    }
    for (const absl::string_view input_line : absl::StrSplit(contents, '\n')) {
      fn(input_line);
    }
  } else {
    std::string line;
    while (input->ReadLine(&line)) fn(line);
  }
  return absl::OkStatus();
}

absl::Status ReadTextOrXzFileLinesWithStatus(
    absl::string_view path, std::function<absl::Status(absl::string_view)> fn) {
  ABSL_ASSIGN_OR_RETURN(auto input,
                        filesystem::NewReadableFileAsStatusOr(path));
  if (absl::EndsWith(path, ".xz")) {
    std::string contents;
    {
      std::string compressed;
      RET_CHECK(input->ReadAll(&compressed));
      ABSL_RETURN_IF_ERROR(XzDecompress(compressed, &contents));
    }
    for (const absl::string_view input_line : absl::StrSplit(contents, '\n')) {
      ABSL_RETURN_IF_ERROR(fn(input_line));
    }
  } else {
    std::string line;
    while (input->ReadLine(&line)) ABSL_RETURN_IF_ERROR(fn(line));
  }
  return absl::OkStatus();
}

absl::Status ParseTokenFromLTSV(absl::string_view line, Token* entry) {
  ABSL_ASSIGN_OR_RETURN(LTSV ltsv, FromLTSVLine(line));
  for (const auto& [key, value] : ltsv) {
    if (key == "surface") {
      entry->set_surface(value);
    } else if (key == "pron") {
      if (absl::StrContains(value, '_')) {
        ABSL_RETURN_IF_ERROR(
            ParsePronWithLexicalAccents(value, entry->mutable_pron_parts()))
            << " in:\n"
            << line;
      } else {
        ABSL_RETURN_IF_ERROR(
            ParsePronWithInlineAccents(value, entry->mutable_pron_parts()))
            << " in:\n"
            << line;
      }
    } else if (key == "reading") {
      if (absl::StrContains(value, '_')) {
        ABSL_RETURN_IF_ERROR(
            ParsePronWithLexicalAccents(value, entry->mutable_reading_parts()))
            << " in:\n"
            << line;
      } else {
        ABSL_RETURN_IF_ERROR(
            ParsePronWithInlineAccents(value, entry->mutable_reading_parts()))
            << " in:\n"
            << line;
      }
    } else if (key == "token_type") {
      std::string type = absl::AsciiStrToUpper(value);
      if (type == "TOKEN") {
        entry->set_token_type(Token::TOKEN);
      } else if (type == "COMPOUND") {
        entry->set_token_type(Token::COMPOUND);
      } else if (type == "COMPOUND_PREFER_TAGS") {
        entry->set_token_type(Token::COMPOUND_PREFER_TAGS);
      } else if (type == "LITERAL") {
        entry->set_token_type(Token::LITERAL);
      } else if (type == "PASSTHROUGH") {
        entry->set_token_type(Token::PASSTHROUGH);
      } else {
        return absl::StatusBuilder(absl::StatusCode::kInternal)
               << "Unknown enum name: " << type;
      }
    } else if (key == "has_preceding_space") {
      bool flag;
      RET_CHECK(absl::SimpleAtob(value, &flag));
      entry->set_has_preceding_space(flag);
    } else if (key == "eos") {
      bool flag;
      RET_CHECK(absl::SimpleAtob(value, &flag));
      entry->set_eos(flag);
    } else if (key == "pos") {
      entry->set_pos(value);
    } else if (key == "cost") {
      int cost;
      RET_CHECK(absl::SimpleAtoi(value, &cost));
      entry->set_cost(cost);
    } else if (key == "lid") {
      std::uint32_t lid;
      RET_CHECK(absl::SimpleAtoi(value, &lid));
      entry->set_lid(lid);
    } else if (key == "rid") {
      std::uint32_t rid;
      RET_CHECK(absl::SimpleAtoi(value, &rid));
      entry->set_rid(rid);
    } else if (key == "summary") {
      entry->set_summary(value);
    } else if (key == "semiotic_types") {
      for (const absl::string_view semiotic_type_str :
           absl::StrSplit(value, ',')) {
        Token::SemioticType semiotic_type;
        RET_CHECK(Token::SemioticType_Parse(semiotic_type_str, &semiotic_type))
            << "Invalid semiotic type: \"" << semiotic_type_str << "\"";
        entry->add_semiotic_types(semiotic_type);
      }
    } else if (key == "tags") {
      for (const absl::string_view tag_str : absl::StrSplit(value, ',')) {
        Token::DictionaryTag tag;
        RET_CHECK(
            Token::DictionaryTag_Parse(absl::StrCat("TAG_", tag_str), &tag))
            << "Invalid tag: \"" << tag_str << "\"";
        entry->add_tags(tag);
      }
    } else if (key == "keep") {
      if (value == "true") entry->set_keep(true);
    }
  }
  return absl::OkStatus();
}

absl::StatusOr<Token> ParseTokenFromLTSV(absl::string_view line) {
  Token token;
  ABSL_RETURN_IF_ERROR(ParseTokenFromLTSV(line, &token));
  return token;
}

std::string GetBuildInfo() { return ""; }

absl::StatusOr<std::vector<std::string>> GetFilenames(
    absl::string_view filename) {
  std::vector<std::string> files;
  for (const auto& fname : absl::StrSplit(filename, ',')) {
    ABSL_ASSIGN_OR_RETURN(const std::string expanded_fname,
                          filesystem::ExpandUserHome(fname));
    ABSL_ASSIGN_OR_RETURN(const auto fs, filesystem::Match(expanded_fname));
    RET_CHECK(!fs.empty()) << "[" << expanded_fname << "]";
    for (const auto& file : fs) {
      files.emplace_back(file);
    }
  }
  return files;
}

namespace {

absl::Status LoadSingleTrainingCorpusFromFile(absl::string_view filename,
                                              TrainingCorpus* training_corpus) {
  VLOG(1) << "Loading " << filename;
  if (absl::EndsWith(filename, ".mcorpus")) {
    return LoadMcorpus(filename, training_corpus, /*add_line_summary=*/true);
  } else {
    return LoadTrainingCorpusFromLTSV(filename, training_corpus);
  }
}

}  // namespace

absl::Status LoadTrainingCorpusFromFile(absl::string_view filename,
                                        TrainingCorpus* training_corpus) {
  RET_CHECK(training_corpus);
  training_corpus->Clear();

  ABSL_ASSIGN_OR_RETURN(const auto files, GetFilenames(filename));
  if (files.size() == 1)
    return LoadSingleTrainingCorpusFromFile(files[0], training_corpus);

  // Load the files in parallel.
  std::vector<absl::StatusOr<TrainingCorpus>> results(files.size());
  {
    thread::BoundedBundle bundle(NumCPUs());
    for (std::size_t i = 0; i < files.size(); ++i) {
      bundle.Add([&results, &files, i]() {
        TrainingCorpus out;
        auto status = LoadSingleTrainingCorpusFromFile(files[i], &out);
        if (status.ok()) {
          results[i] = std::move(out);
        } else {
          results[i] = std::move(status);
        }
      });
    }
    bundle.JoinAll();
  }
  return ConcatenateCorpora(std::move(results), training_corpus);
}

absl::Status LoadTrainingCorpusFromContents(absl::string_view contents,
                                            TrainingCorpus* training_corpus,
                                            absl::string_view filename) {
  if (absl::EndsWith(filename, ".mcorpus")) {
    return ParseMcorpus(contents, /*add_line_summary=*/true, filename,
                        training_corpus);
  } else {
    return LoadTrainingCorpusFromLTSVString(contents, training_corpus);
  }
}

absl::StatusOr<TrainingCorpus> LoadTrainingCorpusFromFile(
    absl::string_view filename) {
  TrainingCorpus training_corpus;
  ABSL_RETURN_IF_ERROR(LoadTrainingCorpusFromFile(filename, &training_corpus));
  return training_corpus;
}

absl::Status LoadMcorpus(absl::string_view filename,
                         TrainingCorpus* training_corpus,
                         bool add_line_summary) {
  std::string contents;
  ABSL_RETURN_IF_ERROR(filesystem::GetContents(filename, &contents));
  return ParseMcorpus(contents, add_line_summary,
                      /*summary_prefix=*/filename, training_corpus);
}

absl::Status SaveMcorpus(const TrainingCorpus& training_corpus,
                         absl::string_view filename) {
  std::stringstream out;
  ABSL_RETURN_IF_ERROR(SerializeMcorpus(training_corpus, &out));
  return filesystem::SetContents(filename, out.str());
}

namespace {

class LTSVCorpusParser {
 public:
  explicit LTSVCorpusParser(TrainingCorpus* out) : out_(out), line_num_(0) {}
  ~LTSVCorpusParser() { MaybeAddSentence(); }

  absl::Status ProcessLine(absl::string_view line) {
    ++line_num_;
    if (line.empty()) {
      MaybeAddSentence();
      return absl::OkStatus();
    }
    auto* token = sentence_.add_tokens();
    ABSL_RETURN_IF_ERROR(ParseTokenFromLTSV(line, token))
        << "on line " << line_num_;
    if (token->eos()) {
      MaybeAddSentence();
      sentence_.Clear();
    }
    return absl::OkStatus();
  }

 private:
  void MaybeAddSentence() {
    if (sentence_.tokens().empty()) return;
    *(out_->add_sentences()) = sentence_;
    sentence_.Clear();
  }

  TrainingCorpus* out_;
  AnnotatedSentence sentence_;
  std::size_t line_num_;
};

}  // namespace

absl::Status LoadTrainingCorpusFromLTSVString(absl::string_view contents,
                                              TrainingCorpus* training_corpus) {
  LTSVCorpusParser parser(training_corpus);
  for (const absl::string_view line : absl::StrSplit(contents, '\n'))
    ABSL_RETURN_IF_ERROR(parser.ProcessLine(line));
  return absl::OkStatus();
}

absl::Status LoadTrainingCorpusFromLTSV(absl::string_view filename,
                                        TrainingCorpus* training_corpus) {
  LTSVCorpusParser parser(training_corpus);
  ABSL_RETURN_IF_ERROR(ReadTextOrXzFileLinesWithStatus(
      filename, [&](absl::string_view line) -> absl::Status {
        return parser.ProcessLine(line);
      }));
  return absl::OkStatus();
}

absl::Status SaveTrainingCorpusAsLTSV(absl::string_view filename,
                                      const TrainingCorpus& training_corpus) {
  ABSL_ASSIGN_OR_RETURN(auto output,
                        filesystem::NewWritableFileAsStatusOr(filename));

  bool prev_eos = false;
  std::string token_ltsv;
  for (const auto& sentence : training_corpus.sentences()) {
    if (sentence.tokens().empty()) continue;
    const bool eos = sentence.tokens(sentence.tokens_size() - 1).eos();
    if (prev_eos && !sentence.tokens(0).eos()) output->WriteLine("");
    for (const auto& token : sentence.tokens()) {
      ABSL_RETURN_IF_ERROR(
          ToLTSV(token, &token_ltsv, kLTSVCorpusSentenceFlags));
      output->WriteLine(token_ltsv);
      token_ltsv.clear();
    }
    if (!eos) output->WriteLine("");
    prev_eos = eos;
  }

  return absl::OkStatus();
}

namespace {

void UseReadingAsPron(Token& token) {
  if (token.reading_parts().empty()) return;
  token.mutable_pron_parts()->Swap(token.mutable_reading_parts());
  token.mutable_reading_parts()->Clear();
}

bool IsSayIuSurface(absl::string_view surface) {
  return surface == "いう" || surface == "言う" || surface == "云う";
}

bool IsSayIuOrYuuPron(absl::string_view pron) {
  return pron == "いう" || pron == "ゆう" || pron == "ゆー";
}

absl::Status CombineReadingAndPronForTenji(
    Token& token,
    const japanese_pron_aligner::PronAlignerData* pron_aligner_data) {
  // In Japanese Braille, 言う/云う/いう is written いう rather than ゆう/ゆー.
  if (token.pron_parts().size() == 1 && IsSayIuSurface(token.surface()) &&
      IsSayIuOrYuuPron(token.pron_parts(0).pron()) &&
      (token.reading_parts().empty() ||
       (token.reading_parts().size() == 1 &&
        IsSayIuOrYuuPron(token.reading_parts(0).pron())))) {
    token.mutable_pron_parts(0)->set_pron("いう");
    token.mutable_reading_parts()->Clear();
    return absl::OkStatus();
  }
  if (token.reading_parts().empty()) return absl::OkStatus();
  if (token.pron_parts().size() != token.reading_parts().size()) {
    return absl::OkStatus();
  }
  for (int i = 0; i < token.pron_parts().size(); ++i) {
    absl::string_view reading = token.reading_parts(i).pron();
    absl::string_view pron = token.pron_parts(i).pron();
    if (reading == pron || reading.size() != pron.size()) continue;
    ABSL_ASSIGN_OR_RETURN(std::string result,
                          ConvertToTenjiReading(reading, pron));
    token.mutable_pron_parts(i)->set_pron(std::move(result));
  }
  token.mutable_reading_parts()->Clear();
  if (token.pron_parts().size() == 1 && HasArchaicWiWe(token.surface())) {
    if (pron_aligner_data == nullptr) {
      return absl::InvalidArgumentError(
          "PronAlignerData is required to preserve archaic wi/we in Tenji "
          "mode");
    }
    PreserveArchaicWiWe(*pron_aligner_data, token.surface(),
                        *token.mutable_pron_parts(0)->mutable_pron());
  }
  return absl::OkStatus();
}

absl::Status LoadSingleTextDictionaryFromFile(
    absl::string_view filename, PronType pron_type,
    TextDictionary* text_dictionary,
    const japanese_pron_aligner::PronAlignerData* pron_aligner_data) {
  LOG(INFO) << "Loading " << filename;
  auto& entries = *text_dictionary->mutable_entries();
  return ReadTextOrXzFileLinesWithStatus(
      filename,
      [pron_type, pron_aligner_data,
       &entries](absl::string_view line) -> absl::Status {
        if (line.empty()) return absl::OkStatus();
        ABSL_RETURN_IF_ERROR(ParseTokenFromLTSV(line, entries.Add()));
        switch (pron_type) {
          case PronType::kProns:
            break;
          case PronType::kReadings:
            UseReadingAsPron(*entries.Mutable(entries.size() - 1));
            break;
          case PronType::kTenji:
            ABSL_RETURN_IF_ERROR(CombineReadingAndPronForTenji(
                *entries.Mutable(entries.size() - 1), pron_aligner_data));
            break;
        }
        return absl::OkStatus();
      });
}

}  // namespace

absl::Status LoadTextDictionaryFromFile(
    absl::string_view filename, PronType pron_type,
    TextDictionary* text_dictionary,
    const japanese_pron_aligner::PronAlignerData* pron_aligner_data) {
  RET_CHECK(text_dictionary);
  text_dictionary->Clear();

  ABSL_ASSIGN_OR_RETURN(const auto files, GetFilenames(filename));
  if (files.size() == 1) {
    return LoadSingleTextDictionaryFromFile(files[0], pron_type,
                                            text_dictionary, pron_aligner_data);
  }

  // Load the files in parallel.
  std::vector<absl::StatusOr<TextDictionary>> results(files.size());
  {
    thread::BoundedBundle bundle(NumCPUs());
    for (std::size_t i = 0; i < files.size(); ++i) {
      bundle.Add([&results, &files, pron_type, pron_aligner_data, i]() {
        TextDictionary out;
        auto status = LoadSingleTextDictionaryFromFile(files[i], pron_type,
                                                       &out, pron_aligner_data);
        if (status.ok()) {
          results[i] = std::move(out);
        } else {
          results[i] = std::move(status);
        }
      });
    }
    bundle.JoinAll();
  }
  return ConcatenateTextDictionaries(std::move(results), text_dictionary);
}

absl::Status SaveOrDeleteIfEmptyTrainingCorpusAsLTSV(
    absl::string_view filename, const TrainingCorpus& training_corpus) {
  if (training_corpus.sentences().empty()) {
    if (!absl::StartsWith(filename, "/dev/")) {
      ABSL_ASSIGN_OR_RETURN(const bool exists, filesystem::Exists(filename));
      if (exists) return filesystem::Delete(filename);
    }
    return absl::OkStatus();
  }
  return SaveTrainingCorpusAsLTSV(filename, training_corpus);
}

absl::StatusOr<TextDictionary> LoadTextDictionaryFromFile(
    absl::string_view filename, PronType pron_type,
    const japanese_pron_aligner::PronAlignerData* pron_aligner_data) {
  TextDictionary text_dictionary;
  ABSL_RETURN_IF_ERROR(LoadTextDictionaryFromFile(
      filename, pron_type, &text_dictionary, pron_aligner_data));
  return text_dictionary;
}

absl::Status SaveTextDictionaryAsLTSV(absl::string_view filename,
                                      const TextDictionary& text_dictionary) {
  auto output = filesystem::NewWritableFile(filename);
  ABSL_RETURN_IF_ERROR(output->status());

  std::string entry_ltsv;
  for (const auto& entry : text_dictionary.entries()) {
    ABSL_RETURN_IF_ERROR(ToLTSV(entry, &entry_ltsv, kLTSVDictionaryFlags));
    output->WriteLine(entry_ltsv);
    entry_ltsv.clear();
  }

  return absl::OkStatus();
}

absl::Status ConcatenateTextDictionaries(
    std::vector<absl::StatusOr<TextDictionary>> dictionaries,
    TextDictionary* text_dictionary) {
  std::size_t total_size = 0;
  for (const auto& result : dictionaries) {
    ABSL_RETURN_IF_ERROR(result.status());
    total_size += result.value().entries_size();
  }
  auto& out_entries = *text_dictionary->mutable_entries();
  out_entries.Reserve(out_entries.size() + total_size);
  for (auto& result : dictionaries) {
    mecari::ExtractAndAppendElements(result.value().mutable_entries(),
                                     &out_entries);
  }
  return absl::OkStatus();
}

}  // namespace mecari::io
