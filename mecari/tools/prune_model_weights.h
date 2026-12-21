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

#ifndef MECARI_TOOLS_PRUNE_MODEL_WEIGHTS_H_
#define MECARI_TOOLS_PRUNE_MODEL_WEIGHTS_H_

#include "absl/status/statusor.h"
#include "absl/strings/string_view.h"
#include "flatbuffers/flatbuffer_builder.h"

namespace mecari {

struct PruneModelWeightsOptions {
  // Ratio of path model weights to keep in [0.0, 1.0]. `1.0f` skips pruning.
  float keep_ratio = 1.0f;
  // Ratio of pitch-accent model weights to keep in [0.0, 1.0]. `1.0f` skips
  // pruning.
  float ja_pitch_accents_keep_ratio = 1.0f;
};

// Prunes weights and remaps (or preserves) static feature lookup caches for a
// serialized Mecari linear model (pron-only or pron+accent).
//
// Precondition: `model_buffer.data()` must be aligned for FlatBuffer reads (at
// least 8 bytes, or 16 bytes when the model contains a 16-byte-aligned
// `FeatureLookupCache`, as guaranteed by heap-allocated `std::string`,
// `flatbuffers::FlatBufferBuilder`, or `AlignedByteBuffer`).
absl::StatusOr<flatbuffers::FlatBufferBuilder> PruneMecariModelWeights(
    absl::string_view model_buffer, const PruneModelWeightsOptions& options);

}  // namespace mecari

#endif  // MECARI_TOOLS_PRUNE_MODEL_WEIGHTS_H_
