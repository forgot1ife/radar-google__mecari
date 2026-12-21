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

// Build SuffixWordVerbalizerData flatbuffer.

#include <optional>
#include <string>

#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/log/check.h"
#include "absl/log/initialize.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "mecari/counter_suffix/suffix_word_map_builder.h"
#include "mecari/counter_suffix/suffix_word_verbalizer.lite.fbs.h"
#include "mecari/counter_suffix/suffix_word_verbalizer_rules.pb.h"
#include "mecari/counter_suffix/suffix_word_verbalizer_rules_proto_to_fb.h"
#include "mecari/filesystem.h"
#include "mecari/pron_converter/pron_aligner_data_file_loader.h"
#include "mecari/pron_type.h"

ABSL_FLAG(std::string, dictionary, "", "Unidic dictionary *.lex file");
ABSL_FLAG(std::string, pron_aligner_data_path, "",
          "Path to pronunciation aligner data FlatBuffer file.");
ABSL_FLAG(
    std::string, mozc_readings_dictionary_dir, "",
    "mozc dictionary directory which contains id.def and dictionary*.txt");
ABSL_FLAG(
    std::string, mozc_prons_dictionary_dir, "",
    "mozc TTS dictionary directory which contains id.def and dictionary*.txt");
ABSL_FLAG(std::string, suffix_word_verbalizer_rules_path,
          "mecari/counter_suffix/suffix_word_verbalizer_rules.textproto",
          "Path to the rules for number and counter suffix sandhi "
          "(mecari.japanese.SuffixWordVerbalizerRules textproto).");
ABSL_FLAG(std::string, additional_counter_suffixes_path,
          "mecari/counter_suffix/ja_counter_suffixes.ltsv",
          "Path to an LTSV with additional counter suffixes");

ABSL_FLAG(std::string, output, "/tmp/suffix_word_data.bin",
          "Output flatbuffer");

ABSL_FLAG(std::string, output_map_text, "",
          "Print the suffix map to this path (for debugging)");
ABSL_FLAG(mecari::PronType, pron_type, mecari::PronType::kProns,
          "Pronunciation type: prons, readings, or tenji");

namespace mecari::counter_suffix {

absl::Status Run() {
  fbsproto::SuffixWordVerbalizerRules rules_proto;
  ABSL_RETURN_IF_ERROR(filesystem::GetTextProto(
      absl::GetFlag(FLAGS_suffix_word_verbalizer_rules_path), &rules_proto));

  const PronType pron_type = absl::GetFlag(FLAGS_pron_type);
  std::optional<japanese_pron_aligner::OwnedPronAlignerData> pron_aligner_data;
  if (!absl::GetFlag(FLAGS_dictionary).empty() &&
      pron_type != PronType::kReadings) {
    const std::string pron_aligner_data_path =
        absl::GetFlag(FLAGS_pron_aligner_data_path);
    if (pron_aligner_data_path.empty()) {
      return absl::InvalidArgumentError(
          "--pron_aligner_data_path is required when --dictionary is set and "
          "--pron_type is not readings");
    }
    ABSL_ASSIGN_OR_RETURN(pron_aligner_data,
                          japanese_pron_aligner::LoadPronAlignerDataFromFile(
                              pron_aligner_data_path));
  }
  SuffixWordMapBuilder suffix_word_map_builder{
      pron_type,
      pron_aligner_data.has_value() ? &pron_aligner_data->data() : nullptr};
  switch (pron_type) {
    case PronType::kProns:
      if (!absl::GetFlag(FLAGS_mozc_prons_dictionary_dir).empty()) {
        ABSL_RETURN_IF_ERROR(suffix_word_map_builder.LoadMozc(
            absl::GetFlag(FLAGS_mozc_prons_dictionary_dir)));
      }
      break;
    case PronType::kReadings:
      if (!absl::GetFlag(FLAGS_mozc_readings_dictionary_dir).empty()) {
        ABSL_RETURN_IF_ERROR(suffix_word_map_builder.LoadMozc(
            absl::GetFlag(FLAGS_mozc_readings_dictionary_dir)));
      }
      break;
    case PronType::kTenji:
      if (!absl::GetFlag(FLAGS_mozc_readings_dictionary_dir).empty() &&
          !absl::GetFlag(FLAGS_mozc_prons_dictionary_dir).empty()) {
        ABSL_RETURN_IF_ERROR(suffix_word_map_builder.LoadMozcForTenji(
            absl::GetFlag(FLAGS_mozc_readings_dictionary_dir),
            absl::GetFlag(FLAGS_mozc_prons_dictionary_dir)));
      }
      break;
  }
  if (!absl::GetFlag(FLAGS_dictionary).empty()) {
    ABSL_RETURN_IF_ERROR(
        suffix_word_map_builder.LoadUniDic(absl::GetFlag(FLAGS_dictionary)));
  }
  if (!absl::GetFlag(FLAGS_additional_counter_suffixes_path).empty()) {
    ABSL_RETURN_IF_ERROR(suffix_word_map_builder.LoadManual(
        absl::GetFlag(FLAGS_additional_counter_suffixes_path)));
  }

  // Write flatbuffer
  {
    auto output = filesystem::NewWritableFileAsStatusOr(
                      absl::GetFlag(FLAGS_output), /*is_binary=*/true)
                      .value();
    flatbuffers::FlatBufferBuilder fbb;
    const auto fb_map = suffix_word_map_builder.BuildFlatBuffer(&fbb);
    ABSL_ASSIGN_OR_RETURN(const auto fb_rules,
                          ToFlatBuffer(&fbb, rules_proto, pron_type));
    fbb.Finish(CreateSuffixWordVerbalizerData(fbb, fb_map, fb_rules));
    output->Write(reinterpret_cast<const char*>(fbb.GetBufferPointer()),
                  fbb.GetSize());
  }

  // Write the map as text (for debugging)
  const std::string output_text_path = absl::GetFlag(FLAGS_output_map_text);
  if (!output_text_path.empty()) {
    auto out_file = filesystem::NewWritableFileAsStatusOr(output_text_path,
                                                          /*is_binary=*/true)
                        .value();
    ABSL_RETURN_IF_ERROR(suffix_word_map_builder.Print(out_file.get()));
  }

  return absl::OkStatus();
}

}  // namespace mecari::counter_suffix

int main(int argc, char* argv[]) {
  absl::ParseCommandLine(argc, argv);
  absl::InitializeLog();
  CHECK_OK(mecari::counter_suffix::Run());
  return 0;
}
