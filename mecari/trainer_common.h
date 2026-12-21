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

#ifndef MECARI_TRAINER_COMMON_H_
#define MECARI_TRAINER_COMMON_H_

#include <cstddef>

#include "absl/container/flat_hash_set.h"
#include "absl/status/status.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "mecari/japanese_node_mecari.h"
#include "subako_nlp/structured_perceptron/feature_indexer.lite.fbs.h"
#include "subako_nlp/structured_perceptron/feature_indexer_build.h"

namespace mecari {

constexpr subako_nlp::FeatureIndexerHashFunction kTrainerHashFunction =
    subako_nlp::FeatureIndexerHashFunction::FARMHASH32;

inline absl::Status ValidateLookupCacheSize(int cache_size,
                                            absl::string_view name) {
  if (cache_size < 0) {
    return absl::InvalidArgumentError(
        absl::StrCat(name, " must be 0 or >= 2, got ", cache_size));
  }
  const absl::Status status = subako_nlp::ValidateLookupCacheOptions(
      {.max_entries = static_cast<std::size_t>(cache_size)});
  if (!status.ok()) {
    return absl::InvalidArgumentError(
        absl::StrCat(name, ": ", status.message()));
  }
  return absl::OkStatus();
}

// Transient data shared by all structured learning instances.
class TrainerSharedTransientBuffer {
 public:
  absl::flat_hash_set<const JapaneseNodeMecari*>* nodeset_buffer() {
    thread_local absl::flat_hash_set<const JapaneseNodeMecari*> buffer;
    buffer.clear();
    return &buffer;
  }
};

}  // namespace mecari

#endif  // MECARI_TRAINER_COMMON_H_
