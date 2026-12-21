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
#include <string>

#include "absl/flags/flag.h"
#include "absl/log/check.h"
#include "absl/log/log.h"
#include "absl/strings/string_view.h"
#include "gloop/base/init_google.h"
#include "gloop/thread/fiber/fiber-options.h"
#include "gloop/thread/fiber/fiber.h"
#include "gloop/thread/fiber/init-domain.h"
#include "google/protobuf/any.pb.h"
#include "mecari/filesystem.h"
#include "mecari/japanese_feature_extractor_config.pb.h"
#include "mecari/japanese_model.pb.h"
#include "mecari/japanese_populator_resources_flags.h"
#include "mecari/model.pb.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor_config.pb.h"
#include "mecari/pron_type.h"
#include "mecari/trainer.h"
#include "mecari/trainer_common.h"
#include "subako_nlp/structured_perceptron/trainer/optimizer_params.pb.h"

ABSL_FLAG(std::string, dictionary, "",
          "A comma-separated list of dictionary .ltsv(.xz) file globs. "
          "These dictionaries will be pruned to exclude prons that do not "
          "appear in the training data for surfaces that do appear in the "
          "training data with a different non-* pron.");
ABSL_FLAG(std::string, training_data, "", "training data ltsv file(s)");
ABSL_FLAG(std::string, test_data, "", "test data ltsv file(s)");
ABSL_FLAG(std::string, accent_only_training_data, "",
          "training data ltsv file(s) - only for the pitch accent model");
ABSL_FLAG(std::string, accent_only_test_data, "",
          "test data ltsv file(s) - only for the pitch accent model");
ABSL_FLAG(std::string, model_prefix, "", "model_prefix model file");

ABSL_FLAG(mecari::PronType, pron_type, mecari::PronType::kProns,
          "Pronunciation type: prons, readings, or tenji");

ABSL_FLAG(
    std::string, output_model_type, "linear",
    "Output model type: linear or linear_pron_only.\n"
    " * linear: produces a JapaneseAnalyzerWithLinearNodeAndAccentScorerData"
    " flatbuffer.\n"
    " * linear_pron_only: produces a JapaneseAnalyzerWithLinearNodeScorerData"
    " flatbuffer. Implies --ja_train_accent=false.");

#define DEFINE_TRAINING_FLAGS(PREFIX, DESC_PREFIX)                            \
  ABSL_FLAG(std::string, PREFIX##optimizer, "arow_fobos",                     \
            DESC_PREFIX "optimizer type (currently only arow_fobos)");        \
  ABSL_FLAG(double, PREFIX##optimizer_arow_fobos_r, 0.5,                      \
            DESC_PREFIX "parameter R for FOBOS+AROW");                        \
  ABSL_FLAG(double, PREFIX##optimizer_arow_fobos_c, 0.1,                      \
            DESC_PREFIX "parameter C for FOBOS+AROW");                        \
  ABSL_FLAG(double, PREFIX##margin_bonus, 0.25,                               \
            DESC_PREFIX "margin bonus for structured SVM.");                  \
  ABSL_FLAG(int, PREFIX##max_epochs, 0,                                       \
            DESC_PREFIX "maximum number of training epochs (0 for default)"); \
  ABSL_FLAG(int, PREFIX##best_tolerant_epochs, 0,                             \
            DESC_PREFIX                                                       \
            "maximum consecutive epochs without test accuracy improvement "   \
            "before early stopping (0 for default)");                         \
  ABSL_FLAG(int, PREFIX##lookup_cache_size, 65536,                            \
            DESC_PREFIX                                                       \
            "maximum number of entries in the static 2-way feature lookup "   \
            "cache (0 to disable, or [2, 33554432]; rounded down to a "       \
            "power-of-two number of 2-slot buckets)")

DEFINE_TRAINING_FLAGS(, "");
DEFINE_TRAINING_FLAGS(ja_accent_, "Pitch accents: ");

ABSL_FLAG(bool, train_best_path, true,
          "Whether to train the path prediction model.");
ABSL_FLAG(bool, ja_train_accent, true,
          "Whether to train the pitch accent model.");
ABSL_FLAG(bool, populate_lexical_accents, true,
          "Whether to populate the dictionary lexical accents.");
ABSL_FLAG(
    bool, enable_foreign_to_kana_transliterator, true,
    "Whether to include a foreign_to_kana transliteration model (FlatBuffer).");
ABSL_FLAG(std::string, ja_feature_extractor_config_path,
          "mecari/japanese_feature_extractor_config.textproto",
          "Path to the JapaneseFeatureExtractorConfig textproto");
ABSL_FLAG(std::string, pron_aligner_data_path, "",
          "Path to the PronAlignerData FlatBuffer file (required when "
          "--pron_type=tenji and dictionaries contain archaic kana ゐ/ゑ).");

ABSL_FLAG(std::size_t, lattice_builder_threads, 8,
          "Number of threads to use when building lattices");

namespace mecari {

// Can't use AbslParseFlag because OutputModelType is defined in a proto.
// `AbslParseFlag` for a type must be declared in the same file as the type.

bool ParseFlag(absl::string_view text,
               JapaneseTrainerSpec::OutputModelType* out, std::string* error) {
  if (text == "linear") {
    *out = JapaneseTrainerSpec::OUTPUT_LINEAR;
    return true;
  }
  if (text == "linear_pron_only") {
    *out = JapaneseTrainerSpec::OUTPUT_LINEAR_PRON_ONLY;
    return true;
  }
  *error = "unknown model type";
  return false;
}

std::string UnparseFlag(
    JapaneseTrainerSpec::OutputModelType output_model_type) {
  switch (output_model_type) {
    case JapaneseTrainerSpec::OUTPUT_LINEAR:
      return "linear";
    case JapaneseTrainerSpec::OUTPUT_LINEAR_PRON_ONLY:
      return "linear_pron_only";
    default:
      LOG(FATAL) << "Invalid output_model_type";
  }
}

JapaneseTrainerSpec::PronType PronTypeToTrainerSpecProto(PronType pron_type) {
  switch (pron_type) {
    case PronType::kProns:
      return JapaneseTrainerSpec::PRON_TYPE_PRONS;
    case PronType::kReadings:
      return JapaneseTrainerSpec::PRON_TYPE_READINGS;
    case PronType::kTenji:
      return JapaneseTrainerSpec::PRON_TYPE_TENJI;
  }
}

namespace {

// Parses flags into a mecari::OptimizerParamsProto.
// out: mecari::OptimizerParamsProto*
// PREFIX: flag prefix
#define PARSE_OPTIMIZER_FLAGS(out, PREFIX)                      \
  {                                                             \
    const std::string optimizer_type =                          \
        absl::GetFlag(FLAGS_##PREFIX##optimizer);               \
    QCHECK_EQ(optimizer_type, "arow_fobos")                     \
        << "--" #PREFIX "optimizer must be arow_fobos";         \
    out->mutable_arow_fobos()->set_r(                           \
        absl::GetFlag(FLAGS_##PREFIX##optimizer_arow_fobos_r)); \
    out->mutable_arow_fobos()->set_c(                           \
        absl::GetFlag(FLAGS_##PREFIX##optimizer_arow_fobos_c)); \
  }

void Run() {
  TrainerSpec trainer_spec;
  trainer_spec.add_dictionary_data(absl::GetFlag(FLAGS_dictionary));
  trainer_spec.add_training_data(absl::GetFlag(FLAGS_training_data));
  trainer_spec.add_test_data(absl::GetFlag(FLAGS_test_data));
  trainer_spec.set_model_prefix(absl::GetFlag(FLAGS_model_prefix));

  JapaneseTrainerSpec japanese_trainer_spec;
  japanese_trainer_spec.set_suffix_word_verbalizer_data_path(
      absl::GetFlag(FLAGS_japanese_suffix_word_verbalizer_data_path));

  const bool enable_foreign_to_kana_transliterator =
      absl::GetFlag(FLAGS_enable_foreign_to_kana_transliterator);
  if (enable_foreign_to_kana_transliterator) {
    japanese_trainer_spec.set_foreign_to_kana_model_path(
        absl::GetFlag(FLAGS_foreign_to_kana_model_path));
  }
  japanese_trainer_spec.set_monetary_data_path(
      absl::GetFlag(FLAGS_japanese_monetary_data_path));
  japanese_trainer_spec.set_time_zone_data_path(
      absl::GetFlag(FLAGS_japanese_time_zone_data_path));
  japanese_trainer_spec.set_pron_type(
      PronTypeToTrainerSpecProto(absl::GetFlag(FLAGS_pron_type)));
  japanese_trainer_spec.set_pron_aligner_data_path(
      absl::GetFlag(FLAGS_pron_aligner_data_path));
  japanese_trainer_spec.set_populate_lexical_accents(
      absl::GetFlag(FLAGS_populate_lexical_accents));

  JapaneseTrainerSpec::OutputModelType output_model_type;
  {
    std::string error;
    QCHECK(ParseFlag(absl::GetFlag(FLAGS_output_model_type), &output_model_type,
                     &error))
        << error;
  }
  japanese_trainer_spec.set_output_model_type(output_model_type);

  const int path_lookup_cache_size = absl::GetFlag(FLAGS_lookup_cache_size);
  QCHECK_OK(
      ValidateLookupCacheSize(path_lookup_cache_size, "--lookup_cache_size"));

  auto& path_trainer_spec = *japanese_trainer_spec.mutable_path_trainer_spec();
  path_trainer_spec.set_skip_train(!absl::GetFlag(FLAGS_train_best_path));
  PARSE_OPTIMIZER_FLAGS(path_trainer_spec.mutable_optimizer_params(), );
  path_trainer_spec.set_margin_bonus(absl::GetFlag(FLAGS_margin_bonus));
  path_trainer_spec.set_max_epochs(absl::GetFlag(FLAGS_max_epochs));
  path_trainer_spec.set_best_tolerant_epochs(
      absl::GetFlag(FLAGS_best_tolerant_epochs));
  path_trainer_spec.set_lookup_cache_size(path_lookup_cache_size);
  CHECK_OK(filesystem::GetTextProto(
      absl::GetFlag(FLAGS_ja_feature_extractor_config_path),
      path_trainer_spec.mutable_japanese_feature_extractor_config()));

  const int accent_lookup_cache_size =
      absl::GetFlag(FLAGS_ja_accent_lookup_cache_size);
  QCHECK_OK(ValidateLookupCacheSize(accent_lookup_cache_size,
                                    "--ja_accent_lookup_cache_size"));

  auto& accent_trainer_spec =
      *japanese_trainer_spec.mutable_pitch_accent_trainer_spec();
  accent_trainer_spec.mutable_japanese_accent_feature_extractor_config()
      ->set_version(JapaneseAccentFeatureExtractor::kLatestVersion);
  accent_trainer_spec.set_skip_train(!absl::GetFlag(FLAGS_ja_train_accent));
  if (const auto paths = absl::GetFlag(FLAGS_accent_only_training_data);
      !paths.empty()) {
    accent_trainer_spec.add_accent_only_training_data(paths);
  }
  if (const auto paths = absl::GetFlag(FLAGS_accent_only_test_data);
      !paths.empty()) {
    accent_trainer_spec.add_accent_only_test_data(paths);
  }
  PARSE_OPTIMIZER_FLAGS(accent_trainer_spec.mutable_optimizer_params(),
                        ja_accent_);
  accent_trainer_spec.set_margin_bonus(
      absl::GetFlag(FLAGS_ja_accent_margin_bonus));
  accent_trainer_spec.set_max_epochs(absl::GetFlag(FLAGS_ja_accent_max_epochs));
  accent_trainer_spec.set_best_tolerant_epochs(
      absl::GetFlag(FLAGS_ja_accent_best_tolerant_epochs));
  accent_trainer_spec.set_lookup_cache_size(accent_lookup_cache_size);

  if (output_model_type == JapaneseTrainerSpec::OUTPUT_LINEAR_PRON_ONLY) {
    accent_trainer_spec.set_skip_train(true);
  }

  CHECK(trainer_spec.mutable_language_spec()->PackFrom(japanese_trainer_spec));

  CHECK_OK(Trainer::RunTrainPipeline(
      trainer_spec, absl::GetFlag(FLAGS_lattice_builder_threads)));
}

}  // namespace
}  // namespace mecari

int main(int argc, char* argv[]) {
  InitGoogle(argv[0], &argc, &argv, true);
  thread::TreeOptions tree_options;
  tree_options.set_max_cpu_slots(thread::DefaultDomain()->max_concurrency());
  thread::NewTree(tree_options, [] { mecari::Run(); })->Join();
  return 0;
}
