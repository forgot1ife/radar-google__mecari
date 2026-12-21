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
    default_testonly = 1,
    default_visibility = ["//visibility:public"],
)

cc_library(
    name = "mecari_test_main",
    srcs = ["mecari_test_main.cc"],
    deps = [
        "@abseil-cpp//absl/flags:parse",
        "@abseil-cpp//absl/log:initialize",
        "@abseil-cpp//absl/status:status_matchers",
        "@gloop//gloop/util/task:status_matchers",
        "@google_benchmark//:benchmark",
        "@googletest//:gtest",
        "@protobuf-matchers//protobuf-matchers",
    ],
    alwayslink = 1,
)

cc_library(
    name = "get_runfiles_dir",
    srcs = ["get_runfiles_dir.cc"],
    hdrs = ["get_runfiles_dir.h"],
    deps = [
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/strings:string_view",
        "@rules_cc//cc/runfiles",
    ],
)

cc_test(
    name = "get_runfiles_dir_test",
    srcs = ["get_runfiles_dir_test.cc"],
    data = ["test_counter_suffixes.ltsv"],
    deps = [
        ":get_runfiles_dir",
        "//mecari:filesystem",
        "//mecari/testing:mecari_test_main",
    ],
)

cc_library(
    name = "parse_text_proto",
    hdrs = ["parse_text_proto.h"],
    deps = [
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/strings:string_view",
        "@subako_nlp//subako_nlp/textproto:textproto_parse",
    ],
)

cc_test(
    name = "parse_text_proto_test",
    srcs = ["parse_text_proto_test.cc"],
    deps = [
        ":parse_text_proto",
        "//mecari:corpus_cc_proto",
        "//mecari/testing:mecari_test_main",
    ],
)

genrule(
    name = "test_suffix_word_verbalizer_data_bin",
    srcs = [
        "test_counter_suffixes.ltsv",
        "//mecari/counter_suffix:suffix_word_verbalizer_rules.textproto",
    ],
    outs = ["test_suffix_word_verbalizer_data.bin"],
    cmd = (
        "$(execpath //mecari/counter_suffix:build_suffix_word_verbalizer_data_main)" +
        " --dictionary=''" +
        " --mozc_prons_dictionary_dir=''" +
        " --mozc_readings_dictionary_dir=''" +
        " --suffix_word_verbalizer_rules_path='$(execpath //mecari/counter_suffix:suffix_word_verbalizer_rules.textproto)'" +
        " --additional_counter_suffixes_path='$(execpath test_counter_suffixes.ltsv)'" +
        " --output='$@'"
    ),
    message = "Building test Japanese counter suffix verbalizer data...",
    tools = ["//mecari/counter_suffix:build_suffix_word_verbalizer_data_main"],
)

cc_library(
    name = "corpus",
    srcs = ["corpus.cc"],
    hdrs = ["corpus.h"],
    deps = [
        "//mecari:corpus_cc_proto",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status:status_matchers",
        "@abseil-cpp//absl/strings",
        "@gloop//gloop/util/task:status_matchers",
        "@google_benchmark//:benchmark",
        "@googletest//:gtest",
        "@protobuf",
        "@protobuf-matchers//protobuf-matchers",
        "@protobuf//src/google/protobuf/io",
        "@subako_nlp//subako_nlp/textproto:textproto_print",
    ],
)

cc_library(
    name = "mock_feature_extractor",
    hdrs = ["mock_feature_extractor.h"],
    deps = [
        "//mecari:japanese_feature_extractor",
        "//mecari:japanese_lattice_mecari",
        "//mecari:japanese_node_mecari",
        "//mecari/pitch_accent:japanese_accent_feature_extractor",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:status_matchers",
        "@abseil-cpp//absl/types:span",
        "@gloop//gloop/util/task:status_matchers",
        "@google_benchmark//:benchmark",
        "@googletest//:gtest",
        "@protobuf-matchers//protobuf-matchers",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer",
        "@subako_nlp//subako_nlp/structured_perceptron/testing:null_feature_indexer",
    ],
)

cc_library(
    name = "mock_japanese_transliterator",
    hdrs = ["mock_japanese_transliterator.h"],
    deps = [
        "//mecari:analyzer_diagnostics",
        "//mecari:japanese_util",
        "//mecari/foreign_script:japanese_transliterator",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
    ],
)

cc_library(
    name = "tokens",
    hdrs = ["tokens.h"],
    deps = [
        "//mecari:corpus_cc_proto",
        "@abseil-cpp//absl/strings",
    ],
)

cc_library(
    name = "path_constraint_testing",
    hdrs = ["path_constraint_testing.h"],
    deps = [
        "//mecari:path_constraint",
        "@abseil-cpp//absl/container:inlined_vector",
        "@abseil-cpp//absl/types:span",
        "@subako_nlp//subako_nlp/text_lattice:viterbi_decoder",
    ],
)

cc_library(
    name = "lattice",
    hdrs = ["lattice.h"],
)
