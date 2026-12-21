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
load("@subako_nlp//subako_nlp/bazel:flatbuffers.bzl", "cc_lite_flatbuffers_library", "flatbuffers_library")

package(
    default_applicable_licenses = ["//mecari:license"],
    default_visibility = ["//visibility:public"],
)

flatbuffers_library(
    name = "time_zone_data_fbs",
    srcs = ["time_zone_data.fbs"],
)

cc_lite_flatbuffers_library(
    name = "time_zone_data_cc_fbs",
    deps = [":time_zone_data_fbs"],
)

cc_binary(
    name = "build_time_zone_data_main",
    srcs = ["build_time_zone_data_main.cc"],
    deps = [
        ":time_zone_data_cc_fbs",
        "//mecari:filesystem",
        "//mecari:io",
        "//mecari:japanese_pron_and_lex_accent",
        "//mecari/pitch_accent:japanese_pitch_accent_annotation_parser",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@abseil-cpp//absl/container:inlined_vector",
        "@abseil-cpp//absl/flags:flag",
        "@abseil-cpp//absl/flags:parse",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/log:initialize",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_builder",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@flatbuffers",
        "@gloop//gloop/util/status:ret_check",
        "@marisa-trie//:marisa-trie",
    ],
)

cc_library(
    name = "time_zone_data",
    srcs = ["time_zone_data.cc"],
    hdrs = ["time_zone_data.h"],
    deps = [
        ":time_zone_data_cc_fbs",
        "//mecari:japanese_pron_and_lex_accent",
        "@abseil-cpp//absl/container:inlined_vector",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/strings",
        "@flatbuffers",
        "@marisa-trie//:marisa-trie",
    ],
)

genrule(
    name = "time_zone_data_ja_jp_bin",
    srcs = [
        "time_zone_prons_ja_jp.tsv",
        "time_zones.txt",
    ],
    outs = ["time_zone_data_ja_jp.bin"],
    cmd = "$(execpath :build_time_zone_data_main) " + " ".join([
        "--time_zones='$(execpath time_zones.txt)'",
        "--time_zone_prons='$(execpath time_zone_prons_ja_jp.tsv)'",
        "--output='$@'",
    ]),
    message = "Building Japanese time zone data...",
    tools = [":build_time_zone_data_main"],
)

cc_test(
    name = "time_zone_data_test",
    srcs = ["time_zone_data_test.cc"],
    data = [":time_zone_data_ja_jp.bin"],
    deps = [
        ":time_zone_data",
        ":time_zone_data_cc_fbs",
        "//mecari:filesystem",
        "//mecari:japanese_pron_and_lex_accent",
        "//mecari/testing:get_runfiles_dir",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/container:inlined_vector",
        "@abseil-cpp//absl/log:check",
        "@flatbuffers",
    ],
)
