# Copyright 2026 Google LLC.
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

load("@rules_cc//cc:cc_library.bzl", "cc_library")
load("@rules_cc//cc:cc_test.bzl", "cc_test")

package(
    default_applicable_licenses = ["//mecari:license"],
    default_visibility = ["//visibility:public"],
)

cc_library(
    name = "japanese_analyzer_with_linear_accent_scorer_for_train",
    hdrs = ["japanese_analyzer_with_linear_accent_scorer_for_train.h"],
    deps = [
        "//mecari:analyzer_diagnostics",
        "//mecari:base_japanese_analyzer",
        "//mecari:japanese_lattice_populator_resources",
        "//mecari:japanese_moras",
        "//mecari/pitch_accent:japanese_accent_feature_extractor",
        "//mecari/pitch_accent:japanese_allowed_accent_labels",
        "//mecari/pitch_accent:japanese_analyzer_with_linear_accent_scorer",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/strings:string_view",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
    ],
)

cc_library(
    name = "japanese_pitch_accent_trainer",
    srcs = ["japanese_pitch_accent_trainer.cc"],
    hdrs = ["japanese_pitch_accent_trainer.h"],
    deps = [
        ":japanese_analyzer_with_linear_accent_scorer_for_train",
        "//mecari:corpus_cc_proto",
        "//mecari:japanese_lattice_mecari",
        "//mecari:japanese_lattice_populator_resources",
        "//mecari:japanese_model_cc_proto",
        "//mecari:japanese_node_mecari",
        "//mecari:proto_util",
        "//mecari:subnodes_iterator",
        "//mecari:timer",
        "//mecari:trainer_common",
        "//mecari:trainer_lattice_builder",
        "//mecari/corpus:concatenate_corpora",
        "//mecari/corpus:resegment_sentence",
        "//mecari/corpus:sentence_has_accents",
        "//mecari/pitch_accent:accent_label",
        "//mecari/pitch_accent:japanese_accent_feature_extractor",
        "//mecari/pitch_accent:japanese_accent_feature_extractor_cc_fbs",
        "//mecari/pitch_accent:japanese_accent_feature_extractor_data_manip",
        "//mecari/pitch_accent:japanese_accent_label",
        "//mecari/pitch_accent:japanese_accent_state",
        "//mecari/pitch_accent:japanese_analyzer_with_linear_accent_scorer",
        "@abseil-cpp//absl/cleanup",
        "@abseil-cpp//absl/container:inlined_vector",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/types:span",
        "@flatbuffers",
        "@gloop//gloop/base:sysinfo",
        "@gloop//gloop/strings:numbers",
        "@gloop//gloop/thread/fiber/contrib/bounded_bundle",
        "@subako_nlp//subako_nlp/structured_perceptron:concurrent_feature_collector",
        "@subako_nlp//subako_nlp/structured_perceptron:evaluation_cc_proto",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_build",
        "@subako_nlp//subako_nlp/structured_perceptron:metric",
        "@subako_nlp//subako_nlp/structured_perceptron:mutable_feature_weights",
        "@subako_nlp//subako_nlp/structured_perceptron/trainer:instance",
        "@subako_nlp//subako_nlp/structured_perceptron/trainer:online_trainer",
        "@subako_nlp//subako_nlp/structured_perceptron/trainer:optimizer_from_params",
    ],
)

cc_test(
    name = "japanese_pitch_accent_trainer_test",
    srcs = ["japanese_pitch_accent_trainer_test.cc"],
    deps = [
        ":japanese_analyzer_with_linear_accent_scorer_for_train",
        ":japanese_pitch_accent_trainer",
        "//mecari:corpus_cc_proto",
        "//mecari:japanese_lattice_mecari",
        "//mecari:japanese_lattice_populator_resources",
        "//mecari:japanese_model_cc_proto",
        "//mecari:japanese_node_mecari",
        "//mecari:pron_type",
        "//mecari:subnodes_iterator",
        "//mecari/counter_suffix:suffix_word_map_cc_fbs",
        "//mecari/counter_suffix:suffix_word_verbalizer",
        "//mecari/counter_suffix:suffix_word_verbalizer_cc_fbs",
        "//mecari/counter_suffix:suffix_word_verbalizer_rules_cc_fbs",
        "//mecari/lexicon:japanese_lexicon",
        "//mecari/lexicon:japanese_lexicon_data_cc_fbs",
        "//mecari/lexicon/builder:japanese_dictionary_builder",
        "//mecari/pitch_accent:accent_label",
        "//mecari/pitch_accent:japanese_accent_feature_extractor",
        "//mecari/pitch_accent:japanese_accent_feature_extractor_cc_fbs",
        "//mecari/pitch_accent:japanese_accent_feature_extractor_config_cc_fbs",
        "//mecari/pitch_accent:japanese_accent_label",
        "//mecari/pitch_accent:japanese_accent_state",
        "//mecari/pitch_accent:japanese_analyzer_with_linear_accent_scorer",
        "//mecari/testing:mecari_test_main",
        "//mecari/testing:parse_text_proto",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:status_matchers",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/strings:string_view",
        "@abseil-cpp//absl/types:span",
        "@flatbuffers",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_cc_fbs",
        "@subako_nlp//subako_nlp/structured_perceptron:mutable_feature_indexer",
        "@subako_nlp//subako_nlp/structured_perceptron/trainer:optimizer_params_cc_proto",
    ],
)
