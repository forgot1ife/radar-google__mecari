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

load("@rules_cc//cc:cc_binary.bzl", "cc_binary")
load("@rules_cc//cc:cc_library.bzl", "cc_library")
load("@rules_cc//cc:cc_test.bzl", "cc_test")

package(
    default_applicable_licenses = ["//mecari:license"],
    default_visibility = ["//visibility:public"],
)

cc_binary(
    name = "quantize_model_main",
    srcs = ["quantize_model_main.cc"],
    deps = [
        "//mecari:filesystem",
        "//mecari:japanese_feature_extractor_cc_fbs",
        "//mecari:japanese_feature_extractor_data_manip",
        "//mecari:japanese_linear_model_manip",
        "//mecari/pitch_accent:japanese_accent_feature_extractor_cc_fbs",
        "//mecari/pitch_accent:japanese_accent_feature_extractor_data_manip",
        "@abseil-cpp//absl/flags:flag",
        "@abseil-cpp//absl/flags:parse",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/log:initialize",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/strings:string_view",
        "@flatbuffers",
        "@subako_nlp//subako_nlp/flatbuffers:flatbuffers_build",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_quantize",
        "@subako_nlp//subako_nlp/structured_perceptron/trainer:quantize_weights",
    ],
)

cc_binary(
    name = "split_ltsv_corpus_train_test_main",
    srcs = ["split_ltsv_corpus_train_test_main.cc"],
    deps = [
        "//mecari:corpus_cc_proto",
        "//mecari:io",
        "//mecari:proto_util",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/flags:flag",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/random:distributions",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/strings:string_view",
        "@abseil-cpp//absl/types:span",
        "@gloop//gloop/base:init_google",
    ],
)

cc_binary(
    name = "find_annotation_inserted_main",
    srcs = ["find_annotation_inserted_main.cc"],
    deps = [
        "//mecari:corpus_cc_proto",
        "//mecari:corpus_to_ltsv",
        "//mecari:io",
        "//mecari:japanese_analyzer_file_loader",
        "//mecari/importers:resegment_corpus",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/flags:flag",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_builder",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@gloop//gloop/base:init_google",
        "@gloop//gloop/thread/fiber",
        "@gloop//gloop/thread/fiber:fiber-options",
        "@gloop//gloop/util/gtl:comparator",
        "@protobuf",
    ],
)

cc_binary(
    name = "make_diff_corpus_main",
    srcs = ["make_diff_corpus_main.cc"],
    deps = [
        "//mecari:corpus_cc_proto",
        "//mecari:detokenizer",
        "//mecari:io",
        "@abseil-cpp//absl/flags:flag",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_builder",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/types:span",
        "@gloop//gloop/base:init_google",
    ],
)

cc_library(
    name = "prune_model_weights",
    srcs = ["prune_model_weights.cc"],
    hdrs = ["prune_model_weights.h"],
    deps = [
        "//mecari:japanese_feature_extractor_cc_fbs",
        "//mecari:japanese_feature_extractor_data_manip",
        "//mecari:japanese_linear_model_manip",
        "//mecari:japanese_model_linear_cc_fbs",
        "//mecari:japanese_model_linear_pron_only_cc_fbs",
        "//mecari/pitch_accent:japanese_accent_feature_extractor_cc_fbs",
        "//mecari/pitch_accent:japanese_accent_feature_extractor_data_manip",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/strings:string_view",
        "@abseil-cpp//absl/types:span",
        "@flatbuffers",
        "@gloop//gloop/util/coding/elias_fano:coding",
        "@gloop//gloop/util/coding/elias_fano:options",
        "@subako_nlp//subako_nlp/flatbuffers:flatbuffers_build",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_build",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_cc_fbs",
        "@subako_nlp//subako_nlp/structured_perceptron/trainer:prune_weights",
    ],
)

cc_test(
    name = "prune_model_weights_test",
    srcs = ["prune_model_weights_test.cc"],
    deps = [
        ":prune_model_weights",
        "//mecari:japanese_feature_extractor_cc_fbs",
        "//mecari:japanese_feature_extractor_config_cc_fbs",
        "//mecari:japanese_lattice_populator_cc_fbs",
        "//mecari:japanese_linear_model_manip",
        "//mecari:japanese_model_linear_cc_fbs",
        "//mecari:japanese_model_linear_pron_only_cc_fbs",
        "//mecari/pitch_accent:japanese_accent_feature_extractor",
        "//mecari/pitch_accent:japanese_accent_feature_extractor_cc_fbs",
        "//mecari/pitch_accent:japanese_accent_feature_extractor_config_cc_fbs",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings:string_view",
        "@flatbuffers",
        "@gloop//gloop/util/coding/elias_fano:coding",
        "@gloop//gloop/util/coding/elias_fano:options",
        "@subako_nlp//subako_nlp/flatbuffers:flatbuffers_build",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_build",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_cc_fbs",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_quantize",
        "@subako_nlp//subako_nlp/structured_perceptron/trainer:quantize_weights",
    ],
)

cc_binary(
    name = "prune_model_weights_main",
    srcs = ["prune_model_weights_main.cc"],
    deps = [
        ":prune_model_weights",
        "//mecari:filesystem",
        "@abseil-cpp//absl/flags:flag",
        "@abseil-cpp//absl/flags:parse",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/log:initialize",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@flatbuffers",
    ],
)

cc_library(
    name = "fixup_corpus_prons",
    srcs = ["fixup_corpus_prons.cc"],
    hdrs = ["fixup_corpus_prons.h"],
    deps = [
        "//mecari:corpus_cc_proto",
        "//mecari:corpus_to_ltsv",
        "//mecari:japanese_mcorpus_format",
        "//mecari:japanese_moras",
        "//mecari:japanese_util",
        "//mecari:proto_util",
        "//mecari:special_prons",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/strings",
        "@protobuf",
    ],
)

cc_test(
    name = "fixup_corpus_prons_test",
    srcs = ["fixup_corpus_prons_test.cc"],
    deps = [
        ":fixup_corpus_prons",
        "//mecari:corpus_cc_proto",
        "//mecari/testing:mecari_test_main",
        "//mecari/testing:parse_text_proto",
        "@abseil-cpp//absl/status",
    ],
)

cc_binary(
    name = "fixup_corpus_prons_main",
    srcs = ["fixup_corpus_prons_main.cc"],
    deps = [
        ":fixup_corpus_prons",
        "//mecari:corpus_cc_proto",
        "//mecari:corpus_format_flag",
        "//mecari:detokenizer",
        "//mecari:io",
        "@abseil-cpp//absl/flags:flag",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/strings:string_view",
        "@gloop//gloop/base:init_google",
    ],
)

alias(
    name = "make_char_category_table",
    actual = "//mecari/char_category/tools:make_char_category_table",
)
