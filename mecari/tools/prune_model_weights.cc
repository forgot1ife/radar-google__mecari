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

#include "mecari/tools/prune_model_weights.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/escaping.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "absl/types/span.h"
#include "flatbuffers/base.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "flatbuffers/vector.h"
#include "flatbuffers/verifier.h"
#include "gloop/util/coding/elias_fano/coding.h"
#include "gloop/util/coding/elias_fano/options.h"
#include "mecari/japanese_feature_extractor.lite.fbs.h"
#include "mecari/japanese_feature_extractor_data_manip.h"
#include "mecari/japanese_linear_model_manip.h"
#include "mecari/japanese_model_linear.lite.fbs.h"
#include "mecari/japanese_model_linear_pron_only.lite.fbs.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor.lite.fbs.h"
#include "mecari/pitch_accent/japanese_accent_feature_extractor_data_manip.h"
#include "subako_nlp/flatbuffers/flatbuffers_build.h"
#include "subako_nlp/structured_perceptron/feature.h"
#include "subako_nlp/structured_perceptron/feature_indexer.h"
#include "subako_nlp/structured_perceptron/feature_indexer.lite.fbs.h"
#include "subako_nlp/structured_perceptron/feature_indexer_build.h"
#include "subako_nlp/structured_perceptron/trainer/prune_weights.h"

namespace mecari {
namespace {

using ::subako_nlp::CreateVectorFromFlatBufferBuilder;
using ::subako_nlp::CreateVectorFromVector;
using ::subako_nlp::PruneWeights;

absl::Status ValidateKeepRatio(absl::string_view label, float keep_ratio) {
  if (!(keep_ratio >= 0.0f && keep_ratio <= 1.0f)) {
    return absl::InvalidArgumentError(
        absl::StrCat(label, " keep_ratio must be in [0, 1], got ", keep_ratio));
  }
  return absl::OkStatus();
}

absl::Status VerifyMecariModelBuffer(absl::string_view model_buffer) {
  if (model_buffer.size() <
      flatbuffers::FlatBufferBuilder::kFileIdentifierLength + 4) {
    return absl::InvalidArgumentError("Model FlatBuffer is too small");
  }
  if (model_buffer.size() >= FLATBUFFERS_MAX_BUFFER_SIZE) {
    return absl::InvalidArgumentError(
        "Model FlatBuffer exceeds maximum allowed size");
  }
  const absl::string_view id(
      flatbuffers::GetBufferIdentifier(model_buffer.data()),
      flatbuffers::FlatBufferBuilder::kFileIdentifierLength);
  flatbuffers::Verifier::Options verifier_opts;
  verifier_opts.max_tables = 10'000'000;
  flatbuffers::Verifier verifier(
      reinterpret_cast<const std::uint8_t*>(model_buffer.data()),
      model_buffer.size(), verifier_opts);
  if (id == JapaneseAnalyzerWithLinearNodeScorerDataIdentifier()) {
    if (!VerifyJapaneseAnalyzerWithLinearNodeScorerDataBuffer(verifier)) {
      return absl::InvalidArgumentError(
          "Corrupted or invalid Mecari linear model FlatBuffer");
    }
    return absl::OkStatus();
  }
  if (id == JapaneseAnalyzerWithLinearNodeAndAccentScorerDataIdentifier()) {
    if (!VerifyJapaneseAnalyzerWithLinearNodeAndAccentScorerDataBuffer(
            verifier)) {
      return absl::InvalidArgumentError(
          "Corrupted or invalid Mecari linear+accent model FlatBuffer");
    }
    return absl::OkStatus();
  }
  return absl::InvalidArgumentError(
      absl::StrCat("Not a linear model identifier: ", absl::CHexEscape(id)));
}

absl::Status ValidateFeatureIndexerDataVectors(
    const subako_nlp::FeatureIndexerData& data) {
  switch (data.weights_type()) {
    case subako_nlp::FeatureWeightsData::FeatureWeightsFloats: {
      const auto* floats = data.weights_as_FeatureWeightsFloats();
      if (floats == nullptr || floats->weights() == nullptr) {
        return absl::InvalidArgumentError(
            "FeatureIndexerData is missing float weights vector");
      }
      return absl::OkStatus();
    }
    case subako_nlp::FeatureWeightsData::FeatureWeightsQuantizedFixed8: {
      const auto* q = data.weights_as_FeatureWeightsQuantizedFixed8();
      if (q == nullptr || q->weight_indices() == nullptr ||
          q->codebook() == nullptr) {
        return absl::InvalidArgumentError(
            "FeatureIndexerData is missing fixed8 quantized weights");
      }
      return absl::OkStatus();
    }
    case subako_nlp::FeatureWeightsData::FeatureWeightsQuantizedFixed16: {
      const auto* q = data.weights_as_FeatureWeightsQuantizedFixed16();
      if (q == nullptr || q->weight_indices() == nullptr ||
          q->codebook() == nullptr) {
        return absl::InvalidArgumentError(
            "FeatureIndexerData is missing fixed16 quantized weights");
      }
      return absl::OkStatus();
    }
    case subako_nlp::FeatureWeightsData::NONE:
      return absl::InvalidArgumentError("FeatureIndexerData weights are NONE");
  }
  return absl::InvalidArgumentError("Unknown FeatureIndexerData weights type");
}

absl::StatusOr<flatbuffers::Offset<subako_nlp::FeatureIndexerData>>
PruneFeatureIndexerData(float keep_ratio,
                        const subako_nlp::FeatureIndexerData& data,
                        flatbuffers::FlatBufferBuilder& fbb) {
  if (data.keys() == nullptr) {
    return absl::InvalidArgumentError("FeatureIndexerData is missing keys");
  }
  const absl::Span<const char> keys_span(
      reinterpret_cast<const char*>(data.keys()->data()), data.keys()->size());
  if (const absl::Status status = elias_fano::Validate(keys_span);
      !status.ok()) {
    return absl::InvalidArgumentError(
        absl::StrCat("Invalid Elias-Fano keys: ", status.message()));
  }
  ABSL_RETURN_IF_ERROR(ValidateFeatureIndexerDataVectors(data));
  const auto fi = subako_nlp::FeatureIndexer::New(&data);
  ABSL_RETURN_IF_ERROR(fi->status());
  if (fi->IsQuantized()) {
    return absl::FailedPreconditionError("Cannot prune a quantized model");
  }

  std::vector<std::uint32_t> out_keys;
  subako_nlp::FloatFeatureWeightVector out_weights;
  ABSL_ASSIGN_OR_RETURN(auto keys_decoder,
                        elias_fano::ForwardDecoder::Make(keys_span));
  if (keys_decoder.options().max_value() >
      std::numeric_limits<std::uint32_t>::max()) {
    return absl::InvalidArgumentError(
        "Elias-Fano keys exceed 32-bit fingerprint range");
  }
  ABSL_RETURN_IF_ERROR(PruneWeights(
      1.0f - keep_ratio, *data.weights_as_FeatureWeightsFloats()->weights(),
      /*key_fn=*/[&keys_decoder] { return keys_decoder.value(); },
      /*next_key_fn=*/[&keys_decoder] { keys_decoder.Next(); }, out_keys,
      out_weights));

  flatbuffers::Offset<subako_nlp::FeatureLookupCache> fb_cache;
  if (data.lookup_cache() != nullptr) {
    ABSL_ASSIGN_OR_RETURN(fb_cache, subako_nlp::RemapFeatureLookupCache(
                                        *data.lookup_cache(), out_keys, fbb));
  }
  return subako_nlp::BuildFeatureIndexerDataFromVectors(
      out_keys, out_weights, data.hash_fn(), &fbb, fb_cache);
}

template <typename ScorerDataT, typename CreateScorerFn>
absl::StatusOr<flatbuffers::Offset<flatbuffers::Vector<std::uint8_t>>>
ProcessScorer(absl::string_view label, float keep_ratio,
              const flatbuffers::Vector<std::uint8_t>* raw_scorer,
              const ScorerDataT* initial_data, CreateScorerFn&& create_scorer,
              flatbuffers::FlatBufferBuilder& result_fbb) {
  if (raw_scorer == nullptr || initial_data == nullptr) {
    return absl::InvalidArgumentError(
        absl::StrCat("Missing required ", label, " scorer tables"));
  }
  const subako_nlp::FeatureIndexerData* indexer = initial_data->indexer();

  if (keep_ratio != 1.0f) {
    if (initial_data->config() == nullptr || indexer == nullptr) {
      return absl::InvalidArgumentError(
          absl::StrCat("Missing required ", label, " config or indexer"));
    }
    LOG(INFO) << "Pruning " << label << " weights";
    flatbuffers::FlatBufferBuilder fbb;
    const auto config_offset = Copy(&fbb, initial_data->config());
    ABSL_ASSIGN_OR_RETURN(const auto fi_data_offset,
                          PruneFeatureIndexerData(keep_ratio, *indexer, fbb));
    fbb.Finish(create_scorer(fbb, config_offset, fi_data_offset));
    return CreateVectorFromFlatBufferBuilder(fbb, &result_fbb);
  }

  const std::size_t alignment =
      (indexer != nullptr && indexer->lookup_cache() != nullptr) ? 16 : 8;
  return CreateVectorFromVector(raw_scorer, &result_fbb, alignment);
}

}  // namespace

absl::StatusOr<flatbuffers::FlatBufferBuilder> PruneMecariModelWeights(
    absl::string_view model_buffer, const PruneModelWeightsOptions& options) {
  ABSL_RETURN_IF_ERROR(ValidateKeepRatio("path model", options.keep_ratio));
  ABSL_RETURN_IF_ERROR(ValidateKeepRatio("Japanese Pitch Accent model",
                                         options.ja_pitch_accents_keep_ratio));
  ABSL_RETURN_IF_ERROR(VerifyMecariModelBuffer(model_buffer));
  ABSL_ASSIGN_OR_RETURN(const auto model_data,
                        LoadMecariModelData(model_buffer));
  if (model_data.lattice_populator == nullptr) {
    return absl::InvalidArgumentError(
        "Missing lattice_populator in model FlatBuffer");
  }
  if (flatbuffers::BufferHasIdentifier(
          model_buffer.data(),
          JapaneseAnalyzerWithLinearNodeAndAccentScorerDataIdentifier()) &&
      model_data.accent_scorer == nullptr) {
    return absl::InvalidArgumentError(
        "Missing accent_scorer in linear+accent model FlatBuffer");
  }

  MecariModelOffsets offsets;
  flatbuffers::FlatBufferBuilder result_fbb;
  offsets.lattice_populator =
      CreateVectorFromVector(model_data.lattice_populator, &result_fbb);

  ABSL_ASSIGN_OR_RETURN(
      offsets.node_scorer,
      ProcessScorer("path model", options.keep_ratio, model_data.node_scorer,
                    model_data.node_scorer_root,
                    CreateJapaneseFeatureExtractorData, result_fbb));

  if (model_data.accent_scorer != nullptr) {
    ABSL_ASSIGN_OR_RETURN(
        offsets.accent_scorer,
        ProcessScorer("Japanese Pitch Accent model",
                      options.ja_pitch_accents_keep_ratio,
                      model_data.accent_scorer, model_data.accent_scorer_root,
                      CreateJapaneseAccentFeatureExtractorData, result_fbb));
  }

  CreateAndFinishMecariModelData(result_fbb, offsets);
  return result_fbb;
}

}  // namespace mecari
