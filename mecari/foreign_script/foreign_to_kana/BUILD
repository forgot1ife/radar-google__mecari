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

load("@gloop//gloop/tools/build_defs/cc:cc_embed_data.bzl", "cc_embed_data")
load("@rules_cc//cc:cc_binary.bzl", "cc_binary")
load("@rules_cc//cc:cc_library.bzl", "cc_library")
load("@rules_cc//cc:cc_test.bzl", "cc_test")
load("@subako_nlp//subako_nlp/bazel:flatbuffers.bzl", "cc_lite_flatbuffers_library", "flatbuffers_library")

package(
    default_applicable_licenses = ["//mecari:license"],
    default_visibility = ["//visibility:public"],
)

exports_files(["hiragana_to_romaji.tsv"])

genrule(
    name = "generate_invalid_bigrams_h",
    srcs = ["hiragana_to_romaji.tsv"],
    outs = ["invalid_romaji_bigrams.h"],
    cmd = "$(execpath //mecari/foreign_script/foreign_to_kana/tools:extract_invalid_pairs) $(execpath hiragana_to_romaji.tsv) > $@",
    tools = ["//mecari/foreign_script/foreign_to_kana/tools:extract_invalid_pairs"],
)

cc_library(
    name = "invalid_romaji_bigrams",
    hdrs = [":invalid_romaji_bigrams.h"],
)

cc_library(
    name = "short_string_prefix_map",
    srcs = ["short_string_prefix_map.cc"],
    hdrs = ["short_string_prefix_map.h"],
    deps = [
        ":short_string_prefix_map_cc_fbs_lite",
        "@abseil-cpp//absl/base:core_headers",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/numeric:bits",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings:string_view",
        "@flatbuffers//:runtime_cc",
        "@gloop//gloop/util/status:ret_check",
    ],
)

cc_library(
    name = "romaji_matchers",
    hdrs = ["romaji_matchers.h"],
)

cc_library(
    name = "g2p_lattice",
    srcs = ["g2p_lattice.cc"],
    hdrs = ["g2p_lattice.h"],
    deps = [
        ":invalid_romaji_bigrams",
        ":romaji_matchers",
        ":romaji_to_hiragana_data",
        ":romaji_to_kana",
        ":short_string_prefix_map",
        "@abseil-cpp//absl/base:core_headers",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@gloop//gloop/util/status:ret_check",
        "@subako_nlp//subako_nlp/mallocator",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer",
        "@subako_nlp//subako_nlp/text_lattice",
        "@subako_nlp//subako_nlp/text_lattice:text_lattice_node",
        "@subako_nlp//subako_nlp/text_lattice:viterbi_decoder",
        "@subako_nlp//subako_nlp/text_lattice:viterbi_decoder_node_data",
        "@subako_nlp//subako_nlp/unicode:unicode_string",
    ],
)

cc_library(
    name = "g2p_train_lattice",
    hdrs = ["g2p_train_lattice.h"],
    deps = [":g2p_lattice"],
)

cc_library(
    name = "lattice_populator",
    hdrs = ["lattice_populator.h"],
    deps = [
        "//mecari/foreign_script/foreign_to_kana/vocabulary:g2p_vocabulary",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/strings:string_view",
        "@abseil-cpp//absl/types:span",
        "@gloop//gloop/util/gtl:unique_array",
        "@gloop//gloop/util/status:ret_check",
        "@subako_nlp//subako_nlp/unicode:grapheme_clusters",
    ],
)

cc_library(
    name = "romaji_to_kana",
    srcs = ["romaji_to_kana.cc"],
    hdrs = ["romaji_to_kana.h"],
    deps = [
        ":romaji_matchers",
        ":romaji_to_hiragana_data",
        ":short_string_prefix_map",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/strings:string_view",
    ],
)

flatbuffers_library(
    name = "short_string_prefix_map_fbs",
    srcs = ["short_string_prefix_map.fbs"],
)

cc_lite_flatbuffers_library(
    name = "short_string_prefix_map_cc_fbs_lite",
    deps = [":short_string_prefix_map_fbs"],
)

cc_binary(
    name = "build_short_string_prefix_map_data",
    srcs = ["build_short_string_prefix_map_data.cc"],
    deps = [
        ":short_string_prefix_map_cc_fbs_lite",
        "//mecari:filesystem",
        "@abseil-cpp//absl/flags:flag",
        "@abseil-cpp//absl/flags:parse",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/log:initialize",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/strings:string_view",
        "@flatbuffers//:runtime_cc",
        "@gloop//gloop/util/status:ret_check",
    ],
)

genrule(
    name = "romaji_to_hiragana_data_bin",
    srcs = ["hiragana_to_romaji.tsv"],
    outs = ["romaji_to_hiragana_data.bin"],
    cmd = "$(execpath :build_short_string_prefix_map_data) --input='$<' --output='$@' --inverse",
    message = "Building Romaji-to-Hiragana data...",
    tools = [":build_short_string_prefix_map_data"],
)

cc_embed_data(
    name = "romaji_to_hiragana_data_embed",
    srcs = [":romaji_to_hiragana_data_bin"],
    outs = [
        "romaji_to_hiragana_data_embed.cc",
        "romaji_to_hiragana_data_embed.h",
        "romaji_to_hiragana_data_embed_data.o",
    ],
    embedopts = ["--namespace=mecari::foreign_to_kana"],
)

cc_library(
    name = "romaji_to_hiragana_data",
    srcs = ["romaji_to_hiragana_data.cc"],
    hdrs = ["romaji_to_hiragana_data.h"],
    deps = [
        ":romaji_to_hiragana_data_embed",
        ":short_string_prefix_map",
        ":short_string_prefix_map_cc_fbs_lite",
        "@abseil-cpp//absl/base:no_destructor",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status:statusor",
        "@flatbuffers//:runtime_cc",
    ],
)

genrule(
    name = "hiragana_to_romaji_data_bin",
    srcs = ["hiragana_to_romaji.tsv"],
    outs = ["hiragana_to_romaji_data.bin"],
    cmd = "$(execpath :build_short_string_prefix_map_data) --input='$<' --output='$@'",
    message = "Building Hiragana-to-Romaji data...",
    tools = [":build_short_string_prefix_map_data"],
)

cc_embed_data(
    name = "hiragana_to_romaji_data_embed",
    srcs = [":hiragana_to_romaji_data_bin"],
    outs = [
        "hiragana_to_romaji_data_embed.cc",
        "hiragana_to_romaji_data_embed.h",
        "hiragana_to_romaji_data_embed_data.o",
    ],
    embedopts = ["--namespace=mecari::foreign_to_kana"],
)

cc_library(
    name = "hiragana_to_romaji_data",
    srcs = ["hiragana_to_romaji_data.cc"],
    hdrs = ["hiragana_to_romaji_data.h"],
    deps = [
        ":hiragana_to_romaji_data_embed",
        ":short_string_prefix_map",
        ":short_string_prefix_map_cc_fbs_lite",
        "@abseil-cpp//absl/base:no_destructor",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status:statusor",
        "@flatbuffers//:runtime_cc",
    ],
)

cc_library(
    name = "hiragana_to_romaji",
    srcs = ["hiragana_to_romaji.cc"],
    hdrs = ["hiragana_to_romaji.h"],
    deps = [
        ":hiragana_to_romaji_data",
        ":short_string_prefix_map",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/strings:string_view",
    ],
)

cc_test(
    name = "hiragana_to_romaji_test",
    srcs = ["hiragana_to_romaji_test.cc"],
    deps = [
        ":hiragana_to_romaji",
        ":romaji_to_kana",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/status:status_matchers",
    ],
)

cc_test(
    name = "g2p_lattice_test",
    srcs = ["g2p_lattice_test.cc"],
    deps = [
        ":g2p_lattice",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/strings:string_view",
        "@subako_nlp//subako_nlp/text_lattice:viterbi_decoder",
    ],
)

genrule(
    name = "prefix_map_test_data_bin",
    srcs = ["testdata/prefix_map_test.tsv"],
    outs = ["prefix_map_test_data.bin"],
    cmd = "$(execpath :build_short_string_prefix_map_data) --input='$<' --output='$@'",
    message = "Building prefix map test data...",
    tools = [":build_short_string_prefix_map_data"],
)

cc_embed_data(
    name = "prefix_map_test_data_embed",
    srcs = [":prefix_map_test_data_bin"],
    outs = [
        "prefix_map_test_data_embed.cc",
        "prefix_map_test_data_embed.h",
        "prefix_map_test_data_embed_data.o",
    ],
    embedopts = ["--namespace=mecari::foreign_to_kana"],
)

cc_test(
    name = "short_string_prefix_map_test",
    srcs = ["short_string_prefix_map_test.cc"],
    deps = [
        ":prefix_map_test_data_embed",
        ":short_string_prefix_map",
        ":short_string_prefix_map_cc_fbs_lite",
        "//mecari/testing:mecari_test_main",
        "@flatbuffers//:runtime_cc",
    ],
)

cc_test(
    name = "lattice_populator_test",
    srcs = ["lattice_populator_test.cc"],
    deps = [
        ":g2p_lattice",
        ":lattice_populator",
        "//mecari/foreign_script/foreign_to_kana/tools:g2p_vocabulary_builder",
        "//mecari/foreign_script/foreign_to_kana/vocabulary:g2p_vocabulary",
        "//mecari/foreign_script/foreign_to_kana/vocabulary:g2p_vocabulary_cc_fbs_lite",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/strings:string_view",
        "@flatbuffers//:runtime_cc",
        "@subako_nlp//subako_nlp/unicode:grapheme_clusters",
    ],
)

cc_library(
    name = "foreign_to_kana",
    srcs = ["foreign_to_kana.cc"],
    hdrs = ["foreign_to_kana.h"],
    deps = [
        ":foreign_to_kana_model_data_cc_fbs_lite",
        ":g2p_feature_extractor",
        ":g2p_lattice",
        ":lattice_populator",
        ":romaji_to_kana",
        "//mecari/foreign_script/foreign_to_kana/vocabulary:g2p_vocabulary",
        "//mecari/foreign_script/foreign_to_kana/vocabulary:g2p_vocabulary_cc_fbs_lite",
        "@abseil-cpp//absl/base:nullability",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/strings:string_view",
        "@abseil-cpp//absl/types:span",
        "@flatbuffers//:runtime_cc",
        "@gloop//gloop/util/gtl/extend",
        "@gloop//gloop/util/gtl/extend:debug_printing",
        "@gloop//gloop/util/gtl/extend:equality",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer",
        "@subako_nlp//subako_nlp/text_lattice:viterbi_decoder",
        "@subako_nlp//subako_nlp/unicode:grapheme_clusters",
        "@subako_nlp//subako_nlp/unicode:utf8_fold_case",
        "@subako_nlp//subako_nlp/unicode:utf8_normalize",
    ],
)

cc_library(
    name = "g2p_feature_extractor",
    srcs = ["g2p_feature_extractor.cc"],
    hdrs = ["g2p_feature_extractor.h"],
    deps = [
        ":g2p_lattice",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/strings:string_view",
        "@abseil-cpp//absl/types:span",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer",
        "@subako_nlp//subako_nlp/text_lattice",
        "@subako_nlp//subako_nlp/unicode:unicode_string",
    ],
)

cc_test(
    name = "foreign_to_kana_test",
    srcs = ["foreign_to_kana_test.cc"],
    deps = [
        ":foreign_to_kana",
        ":foreign_to_kana_model_data_cc_fbs_lite",
        "//mecari/foreign_script/foreign_to_kana/tools:g2p_vocabulary_builder",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings:string_view",
        "@flatbuffers//:runtime_cc",
        "@subako_nlp//subako_nlp/flatbuffers:flatbuffers_build",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_cc_fbs",
        "@subako_nlp//subako_nlp/structured_perceptron:mutable_feature_indexer",
    ],
)

cc_test(
    name = "g2p_feature_extractor_test",
    srcs = ["g2p_feature_extractor_test.cc"],
    deps = [
        ":g2p_feature_extractor",
        ":g2p_lattice",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_cc_fbs",
        "@subako_nlp//subako_nlp/structured_perceptron:mutable_feature_indexer",
    ],
)

cc_test(
    name = "romaji_to_kana_test",
    srcs = ["romaji_to_kana_test.cc"],
    deps = [
        ":hiragana_to_romaji",
        ":romaji_to_kana",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/status:status_matchers",
        "@abseil-cpp//absl/strings:string_view",
    ],
)

flatbuffers_library(
    name = "foreign_to_kana_model_data_fbs",
    srcs = ["foreign_to_kana_model_data.fbs"],
    deps = [
        "//mecari/foreign_script/foreign_to_kana/vocabulary:g2p_vocabulary_fbs",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_fbs",
    ],
)

cc_lite_flatbuffers_library(
    name = "foreign_to_kana_model_data_cc_fbs_lite",
    deps = [":foreign_to_kana_model_data_fbs"],
)

cc_library(
    name = "foreign_to_kana_viz",
    srcs = ["foreign_to_kana_viz.cc"],
    hdrs = ["foreign_to_kana_viz.h"],
    deps = [
        ":foreign_to_kana",
        ":g2p_lattice",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/strings:str_format",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/text_lattice:lattice_viz",
        "@subako_nlp//subako_nlp/unicode:grapheme_clusters",
    ],
)

cc_test(
    name = "romaji_to_kana_benchmark",
    srcs = ["romaji_to_kana_benchmark.cc"],
    deps = [
        ":romaji_to_kana",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings:string_view",
    ],
)

cc_test(
    name = "foreign_to_kana_viz_test",
    srcs = ["foreign_to_kana_viz_test.cc"],
    deps = [
        ":foreign_to_kana",
        ":foreign_to_kana_model_data_cc_fbs_lite",
        ":foreign_to_kana_viz",
        "//mecari/foreign_script/foreign_to_kana/tools:g2p_vocabulary_builder",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status:statusor",
        "@flatbuffers//:runtime_cc",
        "@subako_nlp//subako_nlp/flatbuffers:flatbuffers_build",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_cc_fbs",
        "@subako_nlp//subako_nlp/structured_perceptron:mutable_feature_indexer",
    ],
)
