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
    name = "resegment_sentence",
    srcs = ["resegment_sentence.cc"],
    hdrs = ["resegment_sentence.h"],
    deps = [
        ":fix_ja_sentence_accents",
        ":merge_consecutive_literal_tokens",
        ":sentence_has_accents",
        "//mecari:corpus_cc_proto",
        "//mecari:corpus_to_ltsv",
        "//mecari:detokenizer",
        "//mecari:japanese_nodes_to_sentence",
        "//mecari:special_prons",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/strings",
        "@gloop//gloop/util/status:ret_check",
        "@protobuf",
        "@protobuf//:protobuf_lite",
    ],
)

cc_library(
    name = "concatenate_corpora",
    srcs = ["concatenate_corpora.cc"],
    hdrs = ["concatenate_corpora.h"],
    deps = [
        "//mecari:corpus_cc_proto",
        "//mecari:proto_util",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
    ],
)

cc_library(
    name = "merge_consecutive_literal_tokens",
    srcs = ["merge_consecutive_literal_tokens.cc"],
    hdrs = ["merge_consecutive_literal_tokens.h"],
    deps = [
        "//mecari:corpus_cc_proto",
        "//mecari:proto_util",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/strings",
    ],
)

cc_library(
    name = "sentence_has_accents",
    srcs = ["sentence_has_accents.cc"],
    hdrs = ["sentence_has_accents.h"],
    deps = [
        "//mecari:corpus_cc_proto",
        "//mecari:special_prons",
    ],
)

cc_library(
    name = "fix_ja_sentence_accents",
    srcs = ["fix_ja_sentence_accents.cc"],
    hdrs = ["fix_ja_sentence_accents.h"],
    deps = [
        "//mecari:corpus_cc_proto",
        "//mecari:corpus_to_ltsv",
        "//mecari:detokenizer",
        "//mecari:japanese_moras",
        "//mecari:special_prons",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
    ],
)

cc_test(
    name = "fix_ja_sentence_accents_test",
    srcs = ["fix_ja_sentence_accents_test.cc"],
    deps = [
        ":fix_ja_sentence_accents",
        "//mecari:corpus_cc_proto",
        "//mecari/testing:mecari_test_main",
        "//mecari/testing:parse_text_proto",
        "@abseil-cpp//absl/base:log_severity",
        "@abseil-cpp//absl/log:scoped_mock_log",
    ],
)

cc_test(
    name = "merge_consecutive_literal_tokens_test",
    srcs = ["merge_consecutive_literal_tokens_test.cc"],
    deps = [
        ":merge_consecutive_literal_tokens",
        "//mecari:corpus_cc_proto",
        "//mecari/testing:mecari_test_main",
        "//mecari/testing:parse_text_proto",
    ],
)

cc_test(
    name = "resegment_sentence_test",
    srcs = ["resegment_sentence_test.cc"],
    data = ["//mecari/corpus/testdata:test.model"],
    deps = [
        ":resegment_sentence",
        "//mecari:corpus_cc_proto",
        "//mecari:japanese_analyzer_linear",
        "//mecari:japanese_analyzer_linear_file_loader",
        "//mecari:japanese_lattice_mecari",
        "//mecari/testing:get_runfiles_dir",
        "//mecari/testing:mecari_test_main",
        "//mecari/testing:parse_text_proto",
    ],
)
