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

#include <string>

#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/log/check.h"
#include "absl/log/initialize.h"
#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/string_view.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "mecari/filesystem.h"
#include "mecari/japanese_feature_extractor.lite.fbs.h"
#include "mecari/japanese_feature_extractor_data_manip.h"
#include "mecari/japanese_linear_model_manip.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor.lite.fbs.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor_data_manip.h"
#include "subako_nlp/flatbuffers/flatbuffers_build.h"
#include "subako_nlp/structured_perceptron/feature_indexer.h"
#include "subako_nlp/structured_perceptron/feature_indexer_quantize.h"
#include "subako_nlp/structured_perceptron/trainer/quantize_weights.h"

ABSL_FLAG(std::string, model, "", "model file.");
ABSL_FLAG(std::string, output, "", "quantized model file.");
ABSL_FLAG(subako_nlp::quantization::QuantizationType, type,
          subako_nlp::quantization::QuantizationType::FIXED8,
          "quantized type: fixed8 or fixed16.");

namespace mecari {
namespace {

using ::subako_nlp::CreateVectorFromFlatBufferBuilder;
using ::subako_nlp::CreateVectorFromVector;
using ::subako_nlp::QuantizeFeatureIndexerData;

absl::Status Run(absl::string_view model_path,
                 subako_nlp::quantization::QuantizationType type,
                 absl::string_view output_path) {
  ABSL_ASSIGN_OR_RETURN(
      const std::string model_buffer,
      filesystem::GetContents(model_path, /*is_binary=*/true));
  ABSL_ASSIGN_OR_RETURN(const auto model_data,
                        LoadMecariModelData(model_buffer));

  MecariModelOffsets offsets;
  flatbuffers::FlatBufferBuilder result_fbb;
  offsets.lattice_populator =
      CreateVectorFromVector(model_data.lattice_populator, &result_fbb);

  {
    const auto* initial_data = model_data.node_scorer_root;
    LOG(INFO)
        << "Quantizing ("
        << subako_nlp::FeatureIndexer::New(initial_data->indexer())->size()
        << " weights)";

    flatbuffers::FlatBufferBuilder fbb;
    const auto config_offset = Copy(&fbb, initial_data->config());
    ABSL_ASSIGN_OR_RETURN(
        const auto quantized_data_offset,
        QuantizeFeatureIndexerData(initial_data->indexer(), type, &fbb));
    fbb.Finish(CreateJapaneseFeatureExtractorData(fbb, config_offset,
                                                  quantized_data_offset));
    offsets.node_scorer = CreateVectorFromFlatBufferBuilder(fbb, &result_fbb);
  }

  if (model_data.accent_scorer != nullptr) {
    const auto* initial_data = model_data.accent_scorer_root;
    LOG(INFO)
        << "Quantizing Japanese pitch accent model ("
        << subako_nlp::FeatureIndexer::New(initial_data->indexer())->size()
        << " weights)";
    flatbuffers::FlatBufferBuilder fbb;
    const auto config_offset = Copy(&fbb, initial_data->config());
    ABSL_ASSIGN_OR_RETURN(
        auto quantized_data_offset,
        QuantizeFeatureIndexerData(initial_data->indexer(), type, &fbb));
    fbb.Finish(CreateJapaneseAccentFeatureExtractorData(fbb, config_offset,
                                                        quantized_data_offset));
    offsets.accent_scorer = CreateVectorFromFlatBufferBuilder(fbb, &result_fbb);
  }

  CreateAndFinishMecariModelData(result_fbb, offsets);
  return filesystem::SetContents(output_path, result_fbb.GetBufferPointer(),
                                 result_fbb.GetSize());
}

}  // namespace
}  // namespace mecari

int main(int argc, char* argv[]) {
  absl::ParseCommandLine(argc, argv);
  absl::InitializeLog();

  const std::string model_path = absl::GetFlag(FLAGS_model);
  QCHECK(!model_path.empty()) << "--model is required";
  const std::string output_path = absl::GetFlag(FLAGS_output);
  QCHECK(!output_path.empty()) << "--output is required";
  QCHECK_NE(model_path, output_path);
  const subako_nlp::quantization::QuantizationType type =
      absl::GetFlag(FLAGS_type);
  QCHECK(type != subako_nlp::quantization::QuantizationType::NONE)
      << "--type must be fixed8 or fixed16";

  CHECK_OK(mecari::Run(model_path, type, output_path));
  return 0;
}
