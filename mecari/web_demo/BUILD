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

load("@emsdk//emscripten_toolchain:wasm_rules.bzl", "wasm_cc_binary")
load("@rules_cc//cc:cc_binary.bzl", "cc_binary")
load("@rules_cc//cc:cc_library.bzl", "cc_library")
load("@rules_cc//cc:cc_test.bzl", "cc_test")
load("@subako_nlp//subako_nlp/bazel:js.bzl", "js_binary", "js_test_suite")
load(
    "@subako_nlp//subako_nlp/bazel:ts.bzl",
    "ts_library",
)
load("//mecari/bazel:icu_wasm_data.bzl", "build_icu_wasm_data")

package(
    default_applicable_licenses = ["//mecari:license"],
    default_visibility = ["//visibility:public"],
)

exports_files([
    "apple-touch-icon.png",
    "icon-192.png",
    "icon-512.png",
    "icon-maskable-512.png",
    "icon.svg",
    "index.css",
    "index.html",
    "manifest.webmanifest",
])

cc_library(
    name = "mecari_web_demo_core",
    srcs = ["mecari_web_demo_core.cc"],
    hdrs = ["mecari_web_demo_core.h"],
    deps = [
        "//mecari:analyzer_diagnostics",
        "//mecari:input_normalization",
        "//mecari:japanese_analyzer_linear",
        "//mecari:japanese_analyzer_linear_pron_only",
        "//mecari:japanese_analyzer_linear_pron_only_resources",
        "//mecari:japanese_analyzer_linear_resources",
        "//mecari:japanese_feature_extractor_cc_fbs",
        "//mecari:japanese_lattice_mecari",
        "//mecari:japanese_lattice_mecari_pron_only",
        "//mecari:japanese_lattice_populator_cc_fbs",
        "//mecari:japanese_model_linear_cc_fbs",
        "//mecari:japanese_model_linear_pron_only_cc_fbs",
        "//mecari:japanese_moras",
        "//mecari:japanese_node_mecari",
        "//mecari:japanese_node_mecari_pron_only",
        "//mecari:japanese_util",
        "//mecari:lattice_viz",
        "//mecari:pron_type",
        "//mecari:special_prons",
        "//mecari:util",
        "//mecari/output_annotation:non_trivial_spans",
        "//mecari/pitch_accent:accent_trellis_viz",
        "//mecari/pitch_accent:japanese_accent_feature_extractor_cc_fbs",
        "//mecari/pitch_accent:japanese_accent_label",
        "//mecari/pron_converter:pron_aligner_data",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/functional:overload",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/strings:string_view",
        "@abseil-cpp//absl/types:span",
        "@flatbuffers//:runtime_cc",
        "@icu//icu4c/source/common:platform",
        "@subako_nlp//subako_nlp/unicode:utf8_decode",
        "@xz//:lzma",
    ],
)

cc_test(
    name = "mecari_web_demo_core_test",
    srcs = ["mecari_web_demo_core_test.cc"],
    data = [
    ],
    deps = [
        ":mecari_web_demo_core",
        "//mecari:input_normalization",
        "//mecari:japanese_feature_extractor_cc_fbs",
        "//mecari:japanese_feature_extractor_config_cc_fbs",
        "//mecari:japanese_lattice_mecari",
        "//mecari:japanese_lattice_populator_cc_fbs",
        "//mecari:japanese_model_linear_cc_fbs",
        "//mecari:japanese_model_linear_pron_only_cc_fbs",
        "//mecari:japanese_node_mecari",
        "//mecari:util",
        "//mecari/counter_suffix:suffix_word_map_cc_fbs",
        "//mecari/counter_suffix:suffix_word_verbalizer_cc_fbs",
        "//mecari/counter_suffix:suffix_word_verbalizer_rules_cc_fbs",
        "//mecari/lexicon/builder:japanese_dictionary_builder",
        "//mecari/pron_converter:pron_aligner_data",
        "//mecari/pron_converter:pron_aligner_data_cc_fbs",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_matchers",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/strings:string_view",
        "@abseil-cpp//absl/types:span",
        "@flatbuffers",
        "@gloop//gloop/util/coding/elias_fano:coding",
        "@gloop//gloop/util/coding/elias_fano:options",
        "@icu//icu4c/source/common:platform",
        "@subako_nlp//subako_nlp/flatbuffers:flatbuffers_build",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_build",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_cc_fbs",
        "@xz//:lzma",
    ],
)

build_icu_wasm_data(
    name = "mecari_icu_wasm_data",
    out = "mecari_icu_wasm_data.h",
    icu_deps = ["@icu//icu4c/source/common:platform"],
)

cc_library(
    name = "wasm_icu_init",
    srcs = [
        "wasm_icu_init.cc",
        ":mecari_icu_wasm_data.h",
    ],
    hdrs = ["wasm_icu_init.h"],
    copts = [
        "-DMECARI_EMBED_WASM_ICU_DATA=1",
    ],
    deps = [
        ":mecari_web_demo_core",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings:string_view",
        "@icu//icu4c/source/common:platform",
    ],
)

cc_test(
    name = "icu_wasm_data_slice_test",
    srcs = ["icu_wasm_data_slice_test.cc"],
    copts = [
        "-DMECARI_EMBED_WASM_ICU_DATA=1",
    ],
    deps = [
        ":mecari_web_demo_core",
        ":wasm_icu_init",
        "//mecari:input_normalization",
        "//mecari/foreign_script:japanese_transliterator",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/status:status_matchers",
        "@abseil-cpp//absl/strings:string_view",
        "@icu//icu4c/source/common:platform",
    ],
)

cc_binary(
    name = "mecari_wasm_wrapper",
    srcs = [
        "mecari_wasm_wrapper.cc",
    ],
    linkopts = [
        "--bind",
        "-fexceptions",
        "-sMODULARIZE=1",
        "-sEXPORT_NAME=loadMecariWasm",
        "-sEMBIND_STD_STRING_IS_UTF8=1",
        "-sINITIAL_MEMORY=67108864",
        "-sALLOW_MEMORY_GROWTH=1",
        "-sEXPORTED_RUNTIME_METHODS=HEAPU8",
    ],
    tags = [
        "manual",
        "nobuilder",
        "notap",
    ],
    deps = [
        ":mecari_web_demo_core",
        ":wasm_icu_init",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings:string_view",
        "@icu//icu4c/source/common:platform",
    ],
)

wasm_cc_binary(
    name = "mecari_wasm",
    cc_target = ":mecari_wasm_wrapper",
    tags = [
        "manual",
        "nobuilder",
        "notap",
    ],
)

ts_library(
    name = "ruby_renderer",
    srcs = ["ruby_renderer.ts"],
)

ts_library(
    name = "mecari_ruby",
    srcs = ["mecari-ruby.ts"],
    deps = [":ruby_renderer"],
)

ts_library(
    name = "ruby_renderer_test_lib",
    testonly = True,
    srcs = ["ruby_renderer_test.ts"],
    deps = [
        ":mecari_ruby",
        ":ruby_renderer",
    ],
)

js_test_suite(
    name = "ruby_renderer_test",
    entry_point = "ruby_renderer_test.ts",
    test_lib = ":ruby_renderer_test_lib",
)

ts_library(
    name = "index_ts",
    srcs = ["index.ts"],
    deps = [
        ":mecari_ruby",
        ":ruby_renderer",
        "@subako_nlp//subako_nlp/text_lattice/webcomponents/subako_nlp_text_lattice",
    ],
)

js_binary(
    name = "index_js",
    entry_point = "index.ts",
    deps = [
        ":index_ts",
    ],
)

ts_library(
    name = "sw_ts",
    srcs = ["sw.ts"],
)

js_binary(
    name = "sw_js",
    entry_point = "sw.ts",
    deps = [
        ":sw_ts",
    ],
)
