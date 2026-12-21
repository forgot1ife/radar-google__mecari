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

load("@protobuf//bazel:cc_proto_library.bzl", "cc_proto_library")
load("@protobuf//bazel:proto_library.bzl", "proto_library")
load("@rules_cc//cc:cc_binary.bzl", "cc_binary")
load("@rules_cc//cc:cc_library.bzl", "cc_library")
load("@rules_cc//cc:cc_test.bzl", "cc_test")
load("@subako_nlp//subako_nlp/bazel:flatbuffers.bzl", "cc_lite_flatbuffers_library", "flatbuffers_library")

package(
    default_applicable_licenses = ["//mecari:license"],
    default_visibility = ["//visibility:public"],
)

exports_files(["suffix_word_verbalizer_rules.textproto"])

proto_library(
    name = "suffix_word_verbalizer_rules_proto",
    srcs = ["suffix_word_verbalizer_rules.proto"],
    deps = [":suffix_word_verbalizer_rules_matchers_proto"],
)

cc_proto_library(
    name = "suffix_word_verbalizer_rules_cc_proto",
    deps = [":suffix_word_verbalizer_rules_proto"],
)

flatbuffers_library(
    name = "suffix_word_verbalizer_rules_fbs",
    srcs = ["suffix_word_verbalizer_rules.fbs"],
    deps = [":suffix_word_verbalizer_rules_matchers_fbs"],
)

cc_lite_flatbuffers_library(
    name = "suffix_word_verbalizer_rules_cc_fbs",
    deps = [":suffix_word_verbalizer_rules_fbs"],
)

proto_library(
    name = "suffix_word_verbalizer_rules_matchers_proto",
    srcs = ["suffix_word_verbalizer_rules_matchers.proto"],
    option_deps = ["@protobuf//:cpp_features_proto"],
)

cc_proto_library(
    name = "suffix_word_verbalizer_rules_matchers_cc_proto",
    deps = [":suffix_word_verbalizer_rules_matchers_proto"],
)

flatbuffers_library(
    name = "suffix_word_verbalizer_rules_matchers_fbs",
    srcs = ["suffix_word_verbalizer_rules_matchers.fbs"],
)

cc_lite_flatbuffers_library(
    name = "suffix_word_verbalizer_rules_matchers_cc_fbs",
    deps = [":suffix_word_verbalizer_rules_matchers_fbs"],
)

flatbuffers_library(
    name = "suffix_word_verbalizer_fbs",
    srcs = ["suffix_word_verbalizer.fbs"],
    deps = [
        ":suffix_word_map_fbs",
        ":suffix_word_verbalizer_rules_fbs",
    ],
)

cc_lite_flatbuffers_library(
    name = "suffix_word_verbalizer_cc_fbs",
    deps = [":suffix_word_verbalizer_fbs"],
)

flatbuffers_library(
    name = "suffix_word_map_fbs",
    srcs = ["suffix_word_map.fbs"],
)

cc_lite_flatbuffers_library(
    name = "suffix_word_map_cc_fbs",
    deps = [":suffix_word_map_fbs"],
)

cc_library(
    name = "suffix_word_verbalizer",
    srcs = ["suffix_word_verbalizer.cc"],
    hdrs = ["suffix_word_verbalizer.h"],
    deps = [
        ":suffix_word_map_cc_fbs",
        ":suffix_word_verbalizer_cc_fbs",
        ":suffix_word_verbalizer_rules",
        ":suffix_word_verbalizer_rules_cc_fbs",
        ":suffix_word_verbalizer_rules_matchers_cc_fbs",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@flatbuffers",
        "@gloop//gloop/util/status",
        "@gloop//gloop/util/status:ret_check",
        "@subako_nlp//subako_nlp/unicode:utf8_decode",
        "@subako_nlp//subako_nlp/unicode:utf8_encode",
    ],
)

cc_library(
    name = "suffix_word_verbalizer_rules",
    srcs = ["suffix_word_verbalizer_rules.cc"],
    hdrs = ["suffix_word_verbalizer_rules.h"],
    deps = [
        ":suffix_word_verbalizer_rules_cc_fbs",
        ":suffix_word_verbalizer_rules_matchers_cc_fbs",
        "//mecari:text",
        "//mecari/semiotic:japanese_number_factorization",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@flatbuffers",
        "@icu//icu4c/source/common:platform",
        "@protobuf//:protobuf_lite",
        "@subako_nlp//subako_nlp/text_matchers",
        "@subako_nlp//subako_nlp/text_matchers:text_matchers_unicode",
        "@subako_nlp//subako_nlp/unicode:utf8_decode",
    ],
)

cc_library(
    name = "suffix_word_verbalizer_rules_proto_to_fb",
    srcs = ["suffix_word_verbalizer_rules_proto_to_fb.cc"],
    hdrs = ["suffix_word_verbalizer_rules_proto_to_fb.h"],
    deps = [
        ":suffix_word_verbalizer_rules_cc_fbs",
        ":suffix_word_verbalizer_rules_cc_proto",
        ":suffix_word_verbalizer_rules_matchers_cc_fbs",
        ":suffix_word_verbalizer_rules_matchers_cc_proto",
        "//mecari:pron_type",
        "//mecari/pron_converter:convert_to_tenji_reading",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@flatbuffers",
        "@protobuf",
        "@protobuf//:protobuf_lite",
    ],
)

cc_library(
    name = "suffix_word_map_builder",
    srcs = ["suffix_word_map_builder.cc"],
    hdrs = ["suffix_word_map_builder.h"],
    deps = [
        ":suffix_word_map_cc_fbs",
        "//mecari:corpus_cc_proto",
        "//mecari:filesystem",
        "//mecari:input_normalization",
        "//mecari:japanese_util",
        "//mecari:ltsv",
        "//mecari:pron_type",
        "//mecari/fuzzy_pron:japanese_fuzzy_pron_match",
        "//mecari/importers:import",
        "//mecari/pron_converter",
        "//mecari/pron_converter:convert_to_tenji_reading",
        "//mecari/pron_converter:pron_aligner_data",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_builder",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@flatbuffers",
        "@gloop//gloop/util/csv",
        "@gloop//gloop/util/gtl:value_or_die",
        "@gloop//gloop/util/status:ret_check",
        "@re2",
    ],
)

cc_test(
    name = "suffix_word_verbalizer_rules_test",
    srcs = ["suffix_word_verbalizer_rules_test.cc"],
    deps = [
        ":suffix_word_verbalizer_rules",
        ":suffix_word_verbalizer_rules_matchers_cc_fbs",
        "//mecari/testing:mecari_test_main",
    ],
)

cc_binary(
    name = "build_suffix_word_verbalizer_data_main",
    srcs = ["build_suffix_word_verbalizer_data_main.cc"],
    deps = [
        ":suffix_word_map_builder",
        ":suffix_word_verbalizer_cc_fbs",
        ":suffix_word_verbalizer_rules_cc_proto",
        ":suffix_word_verbalizer_rules_proto_to_fb",
        "//mecari:filesystem",
        "//mecari:pron_type",
        "//mecari/pron_converter:pron_aligner_data_file_loader",
        "@abseil-cpp//absl/flags:flag",
        "@abseil-cpp//absl/flags:parse",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/log:initialize",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@flatbuffers",
    ],
)

cc_library(
    name = "japanese_apply_number_suffix",
    hdrs = ["japanese_apply_number_suffix.h"],
    deps = [
        ":suffix_word_verbalizer",
        "//mecari:pron_type",
        "//mecari:text",
        "//mecari/semiotic:japanese_number_factorization",
        "//mecari/semiotic:japanese_number_verbalization",
        "//mecari/semiotic:japanese_numeric_spans",
        "//mecari/semiotic:japanese_semiotic_type",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_builder",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@subako_nlp//subako_nlp/mallocator",
        "@subako_nlp//subako_nlp/unicode:utf8_decode",
    ],
)

cc_test(
    name = "japanese_apply_number_suffix_test",
    srcs = ["japanese_apply_number_suffix_test.cc"],
    deps = [
        ":japanese_apply_number_suffix",
        ":suffix_word_map_builder",
        ":suffix_word_verbalizer",
        ":suffix_word_verbalizer_cc_fbs",
        ":suffix_word_verbalizer_rules_cc_proto",
        ":suffix_word_verbalizer_rules_proto_to_fb",
        "//mecari:base_japanese_lattice",
        "//mecari:base_japanese_node",
        "//mecari:pron_type",
        "//mecari/semiotic:japanese_semiotic_type",
        "//mecari/testing:mecari_test_main",
        "//mecari/testing:parse_text_proto",
        "@abseil-cpp//absl/strings:string_view",
        "@flatbuffers",
    ],
)
