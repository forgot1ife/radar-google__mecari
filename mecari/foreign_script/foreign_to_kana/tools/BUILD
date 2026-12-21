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

cc_library(
    name = "g2p_vocabulary_builder",
    srcs = ["g2p_vocabulary_builder.cc"],
    hdrs = ["g2p_vocabulary_builder.h"],
    deps = [
        "//mecari/foreign_script/foreign_to_kana/vocabulary:g2p_vocabulary_cc_fbs_lite",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@flatbuffers//:runtime_cc",
        "@subako_nlp//subako_nlp/hamlex:trie",
        "@subako_nlp//subako_nlp/hamlex/builder:list_offsets_builder",
        "@subako_nlp//subako_nlp/hamlex/builder:trie_builder",
        "@subako_nlp//subako_nlp/int_encoding:int_encode",
    ],
)

cc_library(
    name = "train_and_eval",
    srcs = ["train_and_eval.cc"],
    hdrs = ["train_and_eval.h"],
    deps = [
        ":g2p_vocabulary_builder",
        "//mecari/foreign_script/foreign_to_kana:foreign_to_kana_model_data_cc_fbs_lite",
        "//mecari/foreign_script/foreign_to_kana:g2p_feature_extractor",
        "//mecari/foreign_script/foreign_to_kana:g2p_lattice",
        "//mecari/foreign_script/foreign_to_kana:g2p_train_lattice",
        "//mecari/foreign_script/foreign_to_kana:lattice_populator",
        "//mecari/foreign_script/foreign_to_kana:romaji_to_kana",
        "//mecari/foreign_script/foreign_to_kana/vocabulary:g2p_vocabulary",
        "//mecari/foreign_script/foreign_to_kana/vocabulary:g2p_vocabulary_cc_fbs_lite",
        "//mecari/fuzzy_pron:japanese_fuzzy_pron_match",
        "@abseil-cpp//absl/base",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_builder",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@flatbuffers",
        "@gloop//gloop/base:sysinfo",
        "@gloop//gloop/thread/fiber",
        "@gloop//gloop/thread/fiber:channel",
        "@gloop//gloop/thread/fiber/contrib/bounded_bundle",
        "@gloop//gloop/util/coding/elias_fano:coding",
        "@subako_nlp//subako_nlp/flatbuffers:flatbuffers_build",
        "@subako_nlp//subako_nlp/structured_perceptron:concurrent_feature_collector",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_build",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_cc_fbs",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_quantize",
        "@subako_nlp//subako_nlp/structured_perceptron:mutable_feature_indexer",
        "@subako_nlp//subako_nlp/structured_perceptron/trainer:arow_fobos_optimizer",
        "@subako_nlp//subako_nlp/structured_perceptron/trainer:instance",
        "@subako_nlp//subako_nlp/structured_perceptron/trainer:online_trainer",
        "@subako_nlp//subako_nlp/structured_perceptron/trainer:prune_weights",
        "@subako_nlp//subako_nlp/structured_perceptron/trainer:quantize_weights",
        "@subako_nlp//subako_nlp/text_lattice",
        "@subako_nlp//subako_nlp/text_lattice:viterbi_decoder",
        "@subako_nlp//subako_nlp/unicode:grapheme_clusters",
    ],
)

cc_test(
    name = "train_and_eval_test",
    srcs = ["train_and_eval_test.cc"],
    deps = [
        ":train_and_eval",
        "//mecari/testing:mecari_test_main",
        "@flatbuffers//:runtime_cc",
    ],
)

cc_binary(
    name = "train_and_eval_main",
    srcs = ["train_and_eval_main.cc"],
    deps = [
        ":train_and_eval",
        "//mecari:filesystem",
        "//mecari/foreign_script/foreign_to_kana:hiragana_to_romaji",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@abseil-cpp//absl/flags:flag",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@flatbuffers//:runtime_cc",
        "@gloop//gloop/base:init_google",
        "@gloop//gloop/thread/fiber",
        "@gloop//gloop/thread/fiber:channel",
        "@gloop//gloop/thread/fiber:fiber-options",
        "@subako_nlp//subako_nlp/structured_perceptron/trainer:quantize_weights",
    ],
)

cc_library(
    name = "em_aligner",
    srcs = ["em_aligner.cc"],
    hdrs = ["em_aligner.h"],
    deps = [
        "//mecari:filesystem",
        "//mecari/foreign_script/foreign_to_kana:hiragana_to_romaji",
        "//mecari/foreign_script/foreign_to_kana:romaji_to_kana",
        "@abseil-cpp//absl/container:btree",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@gloop//gloop/thread",
        "@subako_nlp//subako_nlp/unicode:grapheme_clusters",
    ],
)

cc_binary(
    name = "align_training_data_main",
    srcs = ["align_training_data_main.cc"],
    deps = [
        ":em_aligner",
        "//mecari:filesystem",
        "//mecari/foreign_script/foreign_to_kana:hiragana_to_romaji",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@abseil-cpp//absl/flags:flag",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/strings",
        "@gloop//gloop/base:init_google",
        "@gloop//gloop/base:sysinfo",
        "@gloop//gloop/strings:numbers",
        "@gloop//gloop/thread/fiber",
        "@gloop//gloop/thread/fiber:fiber-options",
        "@gloop//gloop/thread/fiber/contrib/bounded_bundle",
    ],
)

cc_test(
    name = "em_aligner_test",
    srcs = ["em_aligner_test.cc"],
    deps = [
        ":em_aligner",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/status:status_matchers",
    ],
)

cc_test(
    name = "align_training_data_test",
    srcs = ["align_training_data_test.cc"],
    data = ["testdata/align_training_data.test"],
    deps = [
        ":em_aligner",
        "//mecari:filesystem",
        "//mecari/testing:get_runfiles_dir",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/strings",
    ],
)

cc_binary(
    name = "analyze_features_main",
    srcs = ["analyze_features_main.cc"],
    deps = [
        "//mecari:filesystem",
        "//mecari/foreign_script/foreign_to_kana",
        "//mecari/foreign_script/foreign_to_kana:foreign_to_kana_model_data_cc_fbs_lite",
        "//mecari/foreign_script/foreign_to_kana:g2p_feature_extractor",
        "//mecari/foreign_script/foreign_to_kana:g2p_lattice",
        "//mecari/foreign_script/foreign_to_kana:lattice_populator",
        "//mecari/foreign_script/foreign_to_kana/vocabulary:g2p_vocabulary",
        "//mecari/foreign_script/foreign_to_kana/vocabulary:g2p_vocabulary_cc_fbs_lite",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/container:btree",
        "@abseil-cpp//absl/flags:flag",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/strings",
        "@flatbuffers//:runtime_cc",
        "@gloop//gloop/base:init_google",
        "@gloop//gloop/base:sysinfo",
        "@gloop//gloop/thread/fiber",
        "@gloop//gloop/thread/fiber:channel",
        "@gloop//gloop/thread/fiber:fiber-options",
        "@icu//icu4c/source/common:platform",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer",
        "@subako_nlp//subako_nlp/unicode:grapheme_clusters",
    ],
)

cc_binary(
    name = "debug_lattice_main",
    srcs = ["debug_lattice_main.cc"],
    deps = [
        "//mecari:filesystem",
        "//mecari/foreign_script/foreign_to_kana",
        "//mecari/foreign_script/foreign_to_kana:g2p_lattice",
        "//mecari/foreign_script/foreign_to_kana/vocabulary:g2p_vocabulary",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@abseil-cpp//absl/flags:flag",
        "@abseil-cpp//absl/flags:parse",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/log:initialize",
        "@abseil-cpp//absl/strings",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/unicode:grapheme_clusters",
    ],
)

cc_binary(
    name = "extract_invalid_pairs",
    srcs = ["extract_invalid_pairs_main.cc"],
    deps = [
        "@abseil-cpp//absl/container:btree",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/strings",
    ],
)
