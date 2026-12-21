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

// Debugs the lattice for a given input string using a trained model.
//
// Prints all nodes in the lattice, their scores, and the features that fired.
// Marks the nodes that belong to the best (viterbi) path.
//
// Usage:
//   debug_lattice_main \
//     --model=/path/to/foreign_to_kana.bin \
//     --input="surface_word"

#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

#include "absl/container/flat_hash_set.h"
#include "absl/flags/flag.h"
#include "absl/flags/parse.h"
#include "absl/log/check.h"
#include "absl/log/initialize.h"
#include "absl/log/log.h"
#include "absl/strings/string_view.h"
#include "mecari/filesystem.h"
#include "mecari/foreign_script/foreign_to_kana/foreign_to_kana.h"
#include "mecari/foreign_script/foreign_to_kana/g2p_lattice.h"
#include "mecari/foreign_script/foreign_to_kana/vocabulary/g2p_vocabulary.h"
#include "subako_nlp/structured_perceptron/feature.h"
#include "subako_nlp/unicode/grapheme_clusters.h"

ABSL_FLAG(std::string, model, "",
          "Path to the trained model binary (size-prefixed FlatBuffer).");
ABSL_FLAG(std::string, input, "", "Input string (surface word) to debug.");

namespace mecari::foreign_to_kana {
namespace {

void Run() {
  const std::string model_path = absl::GetFlag(FLAGS_model);
  const std::string input = absl::GetFlag(FLAGS_input);
  QCHECK(!model_path.empty()) << "--model is required";
  QCHECK(!input.empty()) << "--input is required";

  // Load model.
  std::string model_data;
  QCHECK_OK(mecari::filesystem::GetContents(model_path, &model_data,
                                            /*is_binary=*/true));

  // Create converter.
  auto converter_or = ForeignToKanaConverter::Create(model_data.data());
  QCHECK_OK(converter_or);
  const ForeignToKanaConverter& converter = *converter_or;

  // Normalize input.
  auto normalized_or = NormalizeSurface(input);
  QCHECK_OK(normalized_or);
  const std::string& normalized = *normalized_or;
  std::cout << "Normalized input: " << normalized << "\n";

  auto clusters_or = subako_nlp::SplitGraphemeClusters(normalized);
  QCHECK_OK(clusters_or);
  const std::vector<absl::string_view>& clusters = *clusters_or;

  std::cout << "Grapheme clusters: ";
  for (const auto& c : clusters) {
    std::cout << "[" << c << "] ";
  }
  std::cout << "\n\n";

  G2PLattice lattice;
  QCHECK_OK(converter.PopulateAndScoreLattice(lattice, normalized, clusters,
                                              /*debug=*/true,
                                              /*include_all_in_debug=*/true));

  // Decode.
  std::vector<G2PNode*> path = converter.Decode(lattice);

  absl::flat_hash_set<const G2PNode*> path_set(path.begin(), path.end());

  std::cout << "Decoding result: ";
  if (path.empty()) {
    std::cout << "FAILED\n";
  } else {
    std::cout << GetRomajiFromPath(path) << "\n";
  }
  std::cout << "\nLattice Nodes:\n";

  for (int i = 0; i < lattice.size(); ++i) {
    for (const G2PNode* node : lattice.begin_nodes(i)) {
      const bool is_on_path = path_set.contains(node);
      std::cout << "--------------------------------------------------\n";
      std::cout << (is_on_path ? "[SELECTED] " : "           ");
      std::cout << "Node: [" << node->begin() << ", " << node->end()
                << ") Text: \""
                << normalized.substr(node->begin(), node->end() - node->begin())
                << "\" Romaji: \"" << node->romaji()
                << "\" Score: " << node->score << "\n";

      std::cout << "  Features:\n";
      if (node->debug_feature_vector != nullptr) {
        for (const auto& feat : *node->debug_feature_vector) {
          std::printf("    %-40s val=%5.2f w=%7.4f score=%7.4f\n",
                      feat.key.c_str(), feat.value, feat.score,
                      feat.value * feat.score);
        }
      }

      // Print outgoing edges.
      std::cout << "  Node end: " << node->end()
                << " Lattice size: " << lattice.size() << "\n";
      if (true) {
        std::cout << "  Outgoing Edges:\n";
        const auto& grapheme_weights = converter.grapheme_edge_weights();
        const auto& vocab = converter.vocabulary();
        uint32_t num_graphemes = vocab.num_spellings();

        for (const G2PNode* next_node : lattice.begin_nodes(node->end())) {
          float g_weight =
              grapheme_weights[node->grapheme_trie_id * num_graphemes +
                               next_node->grapheme_trie_id];

          std::cout << "    -> Node: [" << next_node->begin() << ", "
                    << next_node->end() << ") Romaji: \"" << next_node->romaji()
                    << "\" EdgeScore: " << g_weight << " (G=" << g_weight
                    << ")\n";
        }
      }
    }
  }
  std::cout << "--------------------------------------------------\n";
}

}  // namespace
}  // namespace mecari::foreign_to_kana

int main(int argc, char** argv) {
  absl::ParseCommandLine(argc, argv);
  absl::InitializeLog();
  mecari::foreign_to_kana::Run();
  return 0;
}
