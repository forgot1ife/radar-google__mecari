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

// Prunes model weights where abs(weight) <= threshold.

#include <cstdint>
#include <string>
#include <vector>

#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/log/check.h"
#include "absl/log/initialize.h"
#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/types/span.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "gloop/util/coding/elias_fano/coding.h"
#include "mecari/corpus.pb.h"
#include "mecari/filesystem.h"
#include "mecari/japanese_feature_extractor.lite.fbs.h"
#include "mecari/japanese_feature_extractor_data_manip.h"
#include "mecari/japanese_linear_model_manip.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor.lite.fbs.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor_data_manip.h"
#include "subako_nlp/flatbuffers/flatbuffers_build.h"
#include "subako_nlp/structured_perceptron/feature.h"
#include "subako_nlp/structured_perceptron/feature_indexer.h"
#include "subako_nlp/structured_perceptron/feature_indexer.lite.fbs.h"
#include "subako_nlp/structured_perceptron/feature_indexer_build.h"
#include "subako_nlp/structured_perceptron/trainer/prune_weights.h"

ABSL_FLAG(std::string, model, "", "input model file.");
ABSL_FLAG(std::string, output, "", "output model file.");

ABSL_FLAG(float, keep, 1.0f, "Ratio of the weights to keep.");
ABSL_FLAG(float, ja_pitch_accents_keep, 1.0f,
          "Ratio of the weights to keep in the pitch accents model.");

namespace mecari {
namespace {

using ::subako_nlp::CreateVectorFromFlatBufferBuilder;
using ::subako_nlp::CreateVectorFromVector;
using ::subako_nlp::PruneWeights;

absl::StatusOr<flatbuffers::Offset<subako_nlp::FeatureIndexerData>>
PruneModelWeights(float keep_ratio, const subako_nlp::FeatureIndexerData* data,
                  flatbuffers::FlatBufferBuilder* fbb) {
  const auto fi = subako_nlp::FeatureIndexer::New(data);
  ABSL_RETURN_IF_ERROR(fi->status());
  if (fi->IsQuantized())
    return absl::FailedPreconditionError("Cannot prune a quantized model");

  std::vector<std::uint32_t> out_keys;
  subako_nlp::FloatFeatureWeightVector out_weights;
  ABSL_ASSIGN_OR_RETURN(auto keys_decoder,
                        elias_fano::ForwardDecoder::Make(absl::MakeSpan(
                            reinterpret_cast<const char*>(data->keys()->data()),
                            data->keys()->size())));
  ABSL_RETURN_IF_ERROR(PruneWeights(
      1.0f - keep_ratio, *data->weights_as_FeatureWeightsFloats()->weights(),
      /*key_fn=*/[&keys_decoder] { return keys_decoder.value(); },
      /*next_key_fn=*/[&keys_decoder] { keys_decoder.Next(); }, out_keys,
      out_weights));

  // Build `FeatureIndexerData` flatbuffer.
  return subako_nlp::CreateFeatureIndexerData(
      *fbb, subako_nlp::BuildFeatureKeysData(out_keys, fbb),
      subako_nlp::FeatureWeightsData::FeatureWeightsFloats,
      subako_nlp::CreateFeatureWeightsFloats(*fbb,
                                             fbb->CreateVector(out_weights))
          .Union(),
      data->hash_fn());
}

absl::Status Run() {
  const std::string model_path = absl::GetFlag(FLAGS_model);
  QCHECK(!model_path.empty()) << "--model is required";
  const std::string output_path = absl::GetFlag(FLAGS_output);
  QCHECK(!output_path.empty()) << "--output is required";

  ABSL_ASSIGN_OR_RETURN(
      const std::string model_buffer,
      filesystem::GetContents(model_path, /*is_binary=*/true));
  ABSL_ASSIGN_OR_RETURN(const auto model_data,
                        LoadMecariModelData(model_buffer));

  MecariModelOffsets offsets;
  flatbuffers::FlatBufferBuilder result_fbb;
  offsets.lattice_populator =
      CreateVectorFromVector(model_data.lattice_populator, &result_fbb);

  const float keep_ratio = absl::GetFlag(FLAGS_keep);
  if (keep_ratio != 1.0f) {
    LOG(INFO) << "Pruning path model weights";
    const auto* initial_data = model_data.node_scorer_root;
    flatbuffers::FlatBufferBuilder fbb;
    const auto config_offset = Copy(&fbb, initial_data->config());
    ABSL_ASSIGN_OR_RETURN(
        flatbuffers::Offset<subako_nlp::FeatureIndexerData> fi_data_offset,
        PruneModelWeights(keep_ratio, initial_data->indexer(), &fbb));
    fbb.Finish(
        CreateJapaneseFeatureExtractorData(fbb, config_offset, fi_data_offset));
    offsets.node_scorer = CreateVectorFromFlatBufferBuilder(fbb, &result_fbb);
  } else {
    offsets.node_scorer =
        CreateVectorFromVector(model_data.node_scorer, &result_fbb);
  }

  if (model_data.accent_scorer != nullptr) {
    const float ja_pitch_accents_keep_ratio =
        absl::GetFlag(FLAGS_ja_pitch_accents_keep);
    if (ja_pitch_accents_keep_ratio != 1.0f) {
      LOG(INFO) << "Pruning Japanese Pitch Accent model weights";
      const auto* initial_data = model_data.accent_scorer_root;
      flatbuffers::FlatBufferBuilder fbb;
      const auto config_offset = Copy(&fbb, initial_data->config());
      ABSL_ASSIGN_OR_RETURN(
          flatbuffers::Offset<subako_nlp::FeatureIndexerData> fi_data_offset,
          PruneModelWeights(ja_pitch_accents_keep_ratio,
                            initial_data->indexer(), &fbb));
      fbb.Finish(CreateJapaneseAccentFeatureExtractorData(fbb, config_offset,
                                                          fi_data_offset));
      offsets.accent_scorer =
          CreateVectorFromFlatBufferBuilder(fbb, &result_fbb);
    } else {
      offsets.accent_scorer =
          CreateVectorFromVector(model_data.accent_scorer, &result_fbb);
    }
  }

  CreateAndFinishMecariModelData(result_fbb, offsets);
  return filesystem::SetContents(output_path, result_fbb.GetBufferPointer(),
                                 result_fbb.GetSize());
}

}  // namespace
}  // namespace mecari

int main(int argc, char** argv) {
  absl::ParseCommandLine(argc, argv);
  absl::InitializeLog();
  const auto status = mecari::Run();
  if (!status.ok()) {
    LOG(ERROR) << status;
    return 1;
  }
  return 0;
}
