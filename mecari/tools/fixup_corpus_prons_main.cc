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

// 1. Replaces visually similar non-Hiragana with Hiragana, e.g.:
//    ベ -> べ   (left is katakana)
//
// 2. Fixes yoon/elongation-starting prons tokenization in a corpus, e.g.:
//    ちゅ{ちゅ}うに{ーに} -> ちゅうに{ちゅーに}
//    ハツラツ{はつらつ}ぅ{ぅ} -> ハツラツぅ{はつらつぅ}

#include <string>

#include "absl/flags/flag.h"
#include "absl/log/check.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/string_view.h"
#include "gloop/base/init_google.h"
#include "mecari/corpus.pb.h"
#include "mecari/corpus_format_flag.h"
#include "mecari/detokenizer.h"
#include "mecari/io.h"
#include "mecari/tools/fixup_corpus_prons.h"

ABSL_FLAG(std::string, input, "/dev/stdin", "Input path.");
ABSL_FLAG(std::string, input_format, "detect",
          "Input format: ltsv or mcorpus.");
ABSL_FLAG(std::string, output, "/dev/stdout", "Output path.");
ABSL_FLAG(std::string, output_format, "detect",
          "Output format: ltsv or mcorpus.");
ABSL_FLAG(bool, insert_spaces, false,
          "If true, heuristically insert spaces between tokens. Use for "
          "corpora without whitespace information");
ABSL_FLAG(bool, add_line_summary, false,
          "If true, will add annotate each sentence with the "
          "source file and line number.");
ABSL_FLAG(bool, strip_summary, false,
          "If true, clears token summary fields (comments in mcorpus output).");

namespace mecari {
namespace {

void InsertSpaces(TrainingCorpus& corpus) {
  for (auto& sentence : *corpus.mutable_sentences()) {
    if (sentence.tokens().empty()) continue;
    Token* prev = sentence.mutable_tokens(0);
    for (int i = 1; i < sentence.tokens_size(); ++i) {
      auto& token = *sentence.mutable_tokens(i);
      if (HasPrecedingSpace(prev->surface(), token.surface())) {
        token.set_has_preceding_space(true);
      }
      prev = &token;
    }
  }
}

absl::Status Convert(absl::string_view input_glob, CorpusFormat input_format,
                     absl::string_view output_path,
                     CorpusFormat output_format) {
  TrainingCorpus corpus;
  ABSL_ASSIGN_OR_RETURN(const auto input_paths, io::GetFilenames(input_glob));
  for (const auto& input_path : input_paths) {
    switch (input_format) {
      case CorpusFormat::LTSV:
        ABSL_RETURN_IF_ERROR(
            io::LoadTrainingCorpusFromLTSV(input_path, &corpus));
        break;
      case CorpusFormat::MCORPUS:
        ABSL_RETURN_IF_ERROR(io::LoadMcorpus(
            input_path, &corpus,
            /*add_line_summary=*/absl::GetFlag(FLAGS_add_line_summary)));
        break;
    }
  }

  FixNonHiraganaInProns(corpus);
  ABSL_RETURN_IF_ERROR(MergePronsStartingWithYoon(corpus));

  if (absl::GetFlag(FLAGS_insert_spaces)) InsertSpaces(corpus);
  if (absl::GetFlag(FLAGS_strip_summary)) StripSummaries(corpus);

  switch (output_format) {
    case CorpusFormat::LTSV:
      return io::SaveTrainingCorpusAsLTSV(output_path, corpus);
    case CorpusFormat::MCORPUS:
      return io::SaveMcorpus(corpus, output_path);
  }
}

}  // namespace
}  // namespace mecari

int main(int argc, char* argv[]) {
  InitGoogle(argv[0], &argc, &argv, true);
  const std::string input_path = absl::GetFlag(FLAGS_input);
  QCHECK(!input_path.empty()) << "--input is required";
  const std::string output_path = absl::GetFlag(FLAGS_output);
  QCHECK(!output_path.empty()) << "--output is required";
  QCHECK_OK(mecari::Convert(
      input_path,
      mecari::GetCorpusFormatFromFlagsOrDie("input", input_path,
                                            absl::GetFlag(FLAGS_input_format)),
      output_path,
      mecari::GetCorpusFormatFromFlagsOrDie(
          "output", output_path, absl::GetFlag(FLAGS_output_format))));
  return 0;
}
