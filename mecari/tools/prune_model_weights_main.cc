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

#include <string>

#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/log/check.h"
#include "absl/log/initialize.h"
#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "mecari/filesystem.h"
#include "mecari/tools/prune_model_weights.h"

ABSL_FLAG(std::string, model, "", "input model file.");
ABSL_FLAG(std::string, output, "", "output model file.");

ABSL_FLAG(float, keep, 1.0f, "Ratio of the weights to keep.");
ABSL_FLAG(float, ja_pitch_accents_keep, 1.0f,
          "Ratio of the weights to keep in the pitch accents model.");

namespace mecari {
namespace {

absl::Status Run() {
  const std::string model_path = absl::GetFlag(FLAGS_model);
  QCHECK(!model_path.empty()) << "--model is required";
  const std::string output_path = absl::GetFlag(FLAGS_output);
  QCHECK(!output_path.empty()) << "--output is required";

  ABSL_ASSIGN_OR_RETURN(
      const std::string model_buffer,
      filesystem::GetContents(model_path, /*is_binary=*/true));
  const PruneModelWeightsOptions options{
      .keep_ratio = absl::GetFlag(FLAGS_keep),
      .ja_pitch_accents_keep_ratio = absl::GetFlag(FLAGS_ja_pitch_accents_keep),
  };
  ABSL_ASSIGN_OR_RETURN(const flatbuffers::FlatBufferBuilder result_fbb,
                        PruneMecariModelWeights(model_buffer, options));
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
