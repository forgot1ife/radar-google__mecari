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
load("@rules_license//rules:license.bzl", "license")
load("@subako_nlp//subako_nlp/bazel:flatbuffers.bzl", "cc_lite_flatbuffers_library", "flatbuffers_library")

package(
    default_applicable_licenses = ["//mecari:license"],
    default_visibility = ["//visibility:public"],
)

license(
    name = "license",
    package_name = "mecari",
)

licenses(["notice"])

exports_files(["LICENSE"])

proto_library(
    name = "model_proto",
    srcs = ["model.proto"],
    deps = [
        "@protobuf//:any_proto",
        "@subako_nlp//subako_nlp/structured_perceptron:evaluation_proto",
    ],
)

proto_library(
    name = "japanese_model_proto",
    srcs = ["japanese_model.proto"],
    option_deps = ["@protobuf//:cpp_features_proto"],
    deps = [
        ":japanese_feature_extractor_config_proto",
        "//mecari/pitch_accent:japanese_accent_feature_extractor_config_proto",
        "@subako_nlp//subako_nlp/structured_perceptron:evaluation_proto",
        "@subako_nlp//subako_nlp/structured_perceptron/trainer:optimizer_params",
    ],
)

cc_lite_flatbuffers_library(
    name = "japanese_lattice_populator_cc_fbs",
    deps = [":japanese_lattice_populator_fbs"],
)

flatbuffers_library(
    name = "japanese_feature_extractor_fbs",
    srcs = ["japanese_feature_extractor.fbs"],
    deps = [
        ":japanese_feature_extractor_config_fbs",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_fbs",
    ],
)

cc_lite_flatbuffers_library(
    name = "japanese_feature_extractor_cc_fbs",
    deps = [":japanese_feature_extractor_fbs"],
)

flatbuffers_library(
    name = "japanese_model_base_fbs",
    srcs = ["japanese_model_base.fbs"],
    deps = [":japanese_lattice_populator_fbs"],
)

cc_lite_flatbuffers_library(
    name = "japanese_model_base_cc_fbs",
    deps = [":japanese_model_base_fbs"],
)

flatbuffers_library(
    name = "japanese_model_linear_fbs",
    srcs = ["japanese_model_linear.fbs"],
    deps = [
        ":japanese_feature_extractor_fbs",
        ":japanese_lattice_populator_fbs",
        "//mecari/pitch_accent:japanese_accent_feature_extractor_fbs",
    ],
)

cc_lite_flatbuffers_library(
    name = "japanese_model_linear_cc_fbs",
    deps = [":japanese_model_linear_fbs"],
)

flatbuffers_library(
    name = "japanese_model_linear_pron_only_fbs",
    srcs = ["japanese_model_linear_pron_only.fbs"],
    deps = [
        ":japanese_feature_extractor_fbs",
        ":japanese_lattice_populator_fbs",
    ],
)

cc_lite_flatbuffers_library(
    name = "japanese_model_linear_pron_only_cc_fbs",
    deps = [":japanese_model_linear_pron_only_fbs"],
)

proto_library(
    name = "corpus_proto",
    srcs = ["corpus.proto"],
    option_deps = ["@protobuf//:cpp_features_proto"],
)

cc_proto_library(
    name = "model_cc_proto",
    deps = [":model_proto"],
)

cc_proto_library(
    name = "japanese_model_cc_proto",
    deps = [":japanese_model_proto"],
)

cc_proto_library(
    name = "corpus_cc_proto",
    deps = [":corpus_proto"],
)

cc_library(
    name = "corpus_format_flag",
    srcs = ["corpus_format_flag.cc"],
    hdrs = ["corpus_format_flag.h"],
    deps = [
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_builder",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@gloop//gloop/util/gtl:value_or_die",
    ],
)

cc_library(
    name = "corpus_to_ltsv",
    srcs = ["corpus_to_ltsv.cc"],
    hdrs = ["corpus_to_ltsv.h"],
    deps = [
        ":corpus_cc_proto",
        ":japanese_moras",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@protobuf",
        "@protobuf//:protobuf_lite",
    ],
)

cc_test(
    name = "corpus_to_ltsv_test",
    srcs = ["corpus_to_ltsv_test.cc"],
    deps = [
        ":corpus_cc_proto",
        ":corpus_to_ltsv",
        "//mecari/testing:mecari_test_main",
    ],
)

cc_library(
    name = "ltsv",
    srcs = ["ltsv.cc"],
    hdrs = ["ltsv.h"],
    deps = [
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_builder",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
    ],
)

cc_test(
    name = "ltsv_test",
    srcs = ["ltsv_test.cc"],
    deps = [
        ":ltsv",
        "//mecari/testing:mecari_test_main",
    ],
)

cc_library(
    name = "util",
    srcs = ["util.cc"],
    hdrs = ["util.h"],
    deps = [
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/strings",
        "@icu//icu4c/source/common:platform",
        "@subako_nlp//subako_nlp/unicode:utf8_decode",
    ],
)

cc_test(
    name = "util_test",
    srcs = ["util_test.cc"],
    deps = [
        ":util",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/strings:string_view",
    ],
)

cc_library(
    name = "timer",
    hdrs = ["timer.h"],
    deps = [
        "@abseil-cpp//absl/strings",
        "@gloop//gloop/base:timer",
        "@protobuf//:protobuf_lite",
        "@subako_nlp//subako_nlp/structured_perceptron:evaluation_cc_proto",
    ],
)

cc_library(
    name = "proto_util",
    hdrs = ["proto_util.h"],
    deps = [
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/types:span",
        "@protobuf//:protobuf_lite",
    ],
)

cc_test(
    name = "proto_util_test",
    srcs = ["proto_util_test.cc"],
    deps = [
        ":corpus_cc_proto",
        ":proto_util",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@protobuf//:protobuf_lite",
    ],
)

cc_library(
    name = "japanese_util",
    srcs = ["japanese_util.cc"],
    hdrs = ["japanese_util.h"],
    deps = [
        ":japanese_moras",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/strings",
        "@icu//icu4c/source/common:platform",
        "@re2",
        "@subako_nlp//subako_nlp/unicode:utf8_decode",
    ],
)

cc_test(
    name = "japanese_util_test",
    srcs = ["japanese_util_test.cc"],
    deps = [
        ":japanese_util",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/strings",
    ],
)

cc_library(
    name = "pron_type",
    hdrs = ["pron_type.h"],
    deps = [
        ":japanese_lattice_populator_cc_fbs",
        "@abseil-cpp//absl/strings:string_view",
    ],
)

flatbuffers_library(
    name = "japanese_lattice_populator_fbs",
    srcs = ["japanese_lattice_populator.fbs"],
    deps = [
        "//mecari/counter_suffix:suffix_word_verbalizer_fbs",
        "//mecari/foreign_script/foreign_to_kana:foreign_to_kana_model_data_fbs",
        "//mecari/lexicon:japanese_lexicon_data_fbs",
        "//mecari/semiotic/japanese_monetary_data:japanese_monetary_data_fbs",
        "//mecari/semiotic/time_zone_data:time_zone_data_fbs",
    ],
)

cc_library(
    name = "input_normalization",
    srcs = ["input_normalization.cc"],
    hdrs = ["input_normalization.h"],
    deps = [
        ":util",
        "@abseil-cpp//absl/base:no_destructor",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/strings:string_view",
        "@abseil-cpp//absl/types:span",
        "@gloop//gloop/util/gtl:value_or_die",
        "@icu//icu4c/source/common:platform",
        "@re2",
        "@subako_nlp//subako_nlp/unicode:icu_edits",
        "@subako_nlp//subako_nlp/unicode:normalize_prose_whitespace",
        "@subako_nlp//subako_nlp/unicode:re2_tracked_rewrite",
        "@subako_nlp//subako_nlp/unicode:utf8_code_point_iterator",
        "@subako_nlp//subako_nlp/unicode:utf8_normalize",
        "@subako_nlp//subako_nlp/unicode:utf8_segment_by_predicate_iterator",
    ],
)

cc_test(
    name = "input_normalization_test",
    srcs = ["input_normalization_test.cc"],
    deps = [
        ":input_normalization",
        "//mecari/testing:mecari_test_main",
        "@icu//icu4c/source/common:platform",
        "@subako_nlp//subako_nlp/unicode:icu_edits",
    ],
)

cc_library(
    name = "base_japanese_node",
    hdrs = ["base_japanese_node.h"],
    deps = [
        ":special_prons",
        "//mecari/lexicon:japanese_dictionary_tag",
        "//mecari/pitch_accent:japanese_accent_label",
        "//mecari/semiotic:japanese_semiotic_type",
        "@abseil-cpp//absl/base:core_headers",
        "@abseil-cpp//absl/container:inlined_vector",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/numeric:bits",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@subako_nlp//subako_nlp/text_lattice:text_lattice_node",
    ],
)

cc_test(
    name = "base_japanese_node_test",
    srcs = ["base_japanese_node_test.cc"],
    deps = [
        ":base_japanese_node",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/strings:string_view",
        "@abseil-cpp//absl/types:span",
    ],
)

cc_library(
    name = "japanese_node_mecari",
    hdrs = ["japanese_node_mecari.h"],
    deps = [
        ":base_japanese_node",
        "//mecari/pitch_accent:accent_label",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/text_lattice:text_lattice_node",
        "@subako_nlp//subako_nlp/text_lattice:viterbi_decoder_node_data",
    ],
)

cc_library(
    name = "japanese_node_populator_only",
    hdrs = ["japanese_node_populator_only.h"],
    deps = [
        ":base_japanese_node",
        "@subako_nlp//subako_nlp/text_lattice:text_lattice_node",
        "@subako_nlp//subako_nlp/text_lattice:viterbi_decoder_node_data",
    ],
)

cc_library(
    name = "japanese_node_debug",
    srcs = ["japanese_node_debug.cc"],
    hdrs = ["japanese_node_debug.h"],
    deps = [
        ":base_japanese_node",
        ":japanese_moras",
        "//mecari/pitch_accent:japanese_accent_label",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
    ],
)

cc_library(
    name = "subnodes_iterator",
    hdrs = ["subnodes_iterator.h"],
    deps = [
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/types:span",
    ],
)

cc_test(
    name = "subnodes_iterator_test",
    srcs = ["subnodes_iterator_test.cc"],
    deps = [
        ":base_japanese_node",
        ":subnodes_iterator",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/strings:string_view",
        "@abseil-cpp//absl/types:span",
    ],
)

cc_library(
    name = "span",
    hdrs = ["span.h"],
    deps = [
        "@abseil-cpp//absl/strings",
    ],
)

cc_library(
    name = "base_japanese_lattice",
    hdrs = ["base_japanese_lattice.h"],
    deps = [
        ":analyzer_diagnostics",
        ":base_japanese_node",
        ":japanese_text_analysis",
        ":path_constraint",
        ":span",
        ":util",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@subako_nlp//subako_nlp/mallocator",
        "@subako_nlp//subako_nlp/text_lattice",
        "@subako_nlp//subako_nlp/text_lattice:text_lattice_node",
    ],
)

cc_test(
    name = "base_japanese_lattice_test",
    srcs = ["base_japanese_lattice_test.cc"],
    deps = [
        ":base_japanese_lattice",
        ":base_japanese_node",
        "//mecari/lexicon:japanese_dictionary_tag",
        "//mecari/semiotic:japanese_semiotic_type",
        "//mecari/testing:lattice",
        "//mecari/testing:mecari_test_main",
    ],
)

cc_library(
    name = "base_japanese_lattice_mecari",
    hdrs = ["base_japanese_lattice_mecari.h"],
    deps = [
        ":base_japanese_lattice",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
    ],
)

cc_library(
    name = "japanese_lattice_mecari",
    hdrs = ["japanese_lattice_mecari.h"],
    deps = [
        ":base_japanese_lattice",
        ":base_japanese_lattice_mecari",
        ":japanese_node_mecari",
        "//mecari/pitch_accent:accent_label",
        "@subako_nlp//subako_nlp/mallocator",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/text_lattice",
    ],
)

cc_library(
    name = "japanese_lattice_populator_only",
    hdrs = ["japanese_lattice_populator_only.h"],
    deps = [
        ":base_japanese_lattice",
        ":japanese_node_populator_only",
    ],
)

cc_library(
    name = "lattice_viz",
    hdrs = ["lattice_viz.h"],
    deps = [
        ":base_japanese_lattice",
        ":base_japanese_node",
        ":special_prons",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/strings:str_format",
        "@abseil-cpp//absl/types:span",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/text_lattice",
        "@subako_nlp//subako_nlp/text_lattice:lattice_viz",
    ],
)

cc_test(
    name = "lattice_viz_test",
    srcs = ["lattice_viz_test.cc"],
    data = [
    ],
    deps = [
        ":analyzer_diagnostics",
        ":japanese_analyzer_linear",
        ":japanese_analyzer_linear_file_loader",
        ":japanese_lattice_mecari",
        ":japanese_node_mecari",
        ":lattice_viz",
        "//mecari/semiotic:japanese_semiotic_type",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/types:span",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/text_lattice",
    ],
)

cc_library(
    name = "detokenizer",
    srcs = ["detokenizer.cc"],
    hdrs = ["detokenizer.h"],
    deps = [
        ":corpus_cc_proto",
        "//mecari/char_category",
        "//mecari/char_category:char_category_enum",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/strings:string_view",
        "@gloop//gloop/util/status",
        "@subako_nlp//subako_nlp/unicode:utf8_decode",
    ],
)

cc_test(
    name = "detokenizer_test",
    srcs = ["detokenizer_test.cc"],
    deps = [
        ":corpus_cc_proto",
        ":detokenizer",
        "//mecari/testing:mecari_test_main",
    ],
)

cc_library(
    name = "evaluator",
    srcs = ["evaluator.cc"],
    hdrs = ["evaluator.h"],
    deps = [
        ":corpus_cc_proto",
        ":corpus_to_ltsv",
        ":detokenizer",
        ":special_prons",
        "//mecari/corpus:sentence_has_accents",
        "//mecari/pitch_accent:japanese_corpus_pitch_accent",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/container:inlined_vector",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/random:distributions",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@gloop//gloop/util/hash:farmhash",
        "@gloop//gloop/util/status:ret_check",
        "@protobuf",
        "@subako_nlp//subako_nlp/structured_perceptron:evaluation_cc_proto",
        "@subako_nlp//subako_nlp/structured_perceptron:metric_aggregator",
        "@subako_nlp//subako_nlp/unicode:utf8_decode",
    ],
)

cc_test(
    name = "evaluator_test",
    srcs = ["evaluator_test.cc"],
    deps = [
        ":corpus_cc_proto",
        ":evaluator",
        "//mecari/testing:mecari_test_main",
        "//mecari/testing:parse_text_proto",
        "@abseil-cpp//absl/strings:string_view",
        "@abseil-cpp//absl/types:span",
        "@subako_nlp//subako_nlp/structured_perceptron:evaluation_cc_proto",
    ],
)

cc_library(
    name = "io",
    srcs = ["io.cc"],
    hdrs = ["io.h"],
    deps = [
        ":corpus_cc_proto",
        ":corpus_to_ltsv",
        ":filesystem",
        ":japanese_mcorpus_format",
        ":ltsv",
        ":pron_type",
        ":proto_util",
        ":xz_decompress",
        "//mecari/corpus:concatenate_corpora",
        "//mecari/pitch_accent:japanese_pitch_accent_annotation_parser",
        "//mecari/pron_converter:convert_to_tenji_reading",
        "//mecari/pron_converter:pron_aligner_data",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_builder",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@gloop//gloop/base:sysinfo",
        "@gloop//gloop/thread/fiber/contrib/bounded_bundle",
        "@gloop//gloop/util/status:ret_check",
    ],
)

cc_test(
    name = "io_test",
    srcs = ["io_test.cc"],
    deps = [
        ":corpus_cc_proto",
        ":filesystem",
        ":io",
        ":pron_type",
        "//mecari/testing:mecari_test_main",
        "//mecari/testing:parse_text_proto",
        "@abseil-cpp//absl/strings",
        "@gloop//gloop/util/hash:farmhash",
    ],
)

cc_library(
    name = "special_prons",
    hdrs = ["special_prons.h"],
    deps = [
        ":corpus_cc_proto",
        "@abseil-cpp//absl/strings",
    ],
)

cc_library(
    name = "analyzer_diagnostics",
    hdrs = ["analyzer_diagnostics.h"],
    deps = [
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:source_location",
    ],
)

cc_library(
    name = "trainer_common",
    hdrs = ["trainer_common.h"],
    deps = [
        ":japanese_node_mecari",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/strings:string_view",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_build",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_cc_fbs",
    ],
)

cc_library(
    name = "trainer",
    srcs = ["trainer.cc"],
    hdrs = ["trainer.h"],
    deps = [
        ":corpus_cc_proto",
        ":corpus_to_ltsv",
        ":evaluator",
        ":filesystem",
        ":io",
        ":japanese_analyzer_linear_for_train",
        ":japanese_feature_extractor",
        ":japanese_feature_extractor_cc_fbs",
        ":japanese_feature_extractor_data_manip",
        ":japanese_lattice_mecari",
        ":japanese_lattice_populator_data_builder",
        ":japanese_lattice_populator_resources",
        ":japanese_model_cc_proto",
        ":japanese_model_linear_cc_fbs",
        ":japanese_model_linear_pron_only_cc_fbs",
        ":japanese_nodes_to_sentence",
        ":model_cc_proto",
        ":pron_type",
        ":timer",
        ":trainer_common",
        ":trainer_lattice_builder",
        "//mecari/corpus:sentence_has_accents",
        "//mecari/lexicon:japanese_lexicon",
        "//mecari/lexicon/builder:compile_japanese_lexicon_stats_cc_proto",
        "//mecari/lexicon/builder:japanese_dictionary_builder",
        "//mecari/lexicon/builder:japanese_dictionary_prune",
        "//mecari/pitch_accent:japanese_accent_feature_extractor_cc_fbs",
        "//mecari/pitch_accent:japanese_accent_feature_extractor_data_manip",
        "//mecari/pitch_accent/train:japanese_pitch_accent_trainer",
        "//mecari/pron_converter:pron_aligner_data_file_loader",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/base:nullability",
        "@abseil-cpp//absl/cleanup",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/random:distributions",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/synchronization",
        "@abseil-cpp//absl/types:span",
        "@flatbuffers",
        "@gloop//gloop/base:sysinfo",
        "@gloop//gloop/strings:numbers",
        "@gloop//gloop/thread/fiber",
        "@gloop//gloop/thread/fiber:channel",
        "@gloop//gloop/thread/fiber/contrib/bounded_bundle",
        "@gloop//gloop/util/gtl:comparator",
        "@gloop//gloop/util/gtl:value_or_die",
        "@gloop//gloop/util/status:ret_check",
        "@protobuf",
        "@protobuf//:any_cc_proto",
        "@protobuf//:protobuf_lite",
        "@subako_nlp//subako_nlp/flatbuffers:flatbuffers_build",
        "@subako_nlp//subako_nlp/structured_perceptron:concurrent_feature_collector",
        "@subako_nlp//subako_nlp/structured_perceptron:evaluation_cc_proto",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_build",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_cc_fbs",
        "@subako_nlp//subako_nlp/structured_perceptron:metric",
        "@subako_nlp//subako_nlp/structured_perceptron:mutable_feature_weights",
        "@subako_nlp//subako_nlp/structured_perceptron/trainer:instance",
        "@subako_nlp//subako_nlp/structured_perceptron/trainer:online_trainer",
        "@subako_nlp//subako_nlp/structured_perceptron/trainer:optimizer_from_params",
        "@subako_nlp//subako_nlp/textproto:textproto_print",
    ],
)

cc_test(
    name = "trainer_test",
    srcs = ["trainer_test.cc"],
    deps = [
        ":analyzer_diagnostics",
        ":corpus_cc_proto",
        ":filesystem",
        ":japanese_analyzer_linear_for_train",
        ":japanese_analyzer_linear_pron_only",
        ":japanese_analyzer_linear_pron_only_resources",
        ":japanese_feature_extractor",
        ":japanese_feature_extractor_cc_fbs",
        ":japanese_feature_extractor_config_cc_fbs",
        ":japanese_lattice_mecari",
        ":japanese_lattice_populator_cc_fbs",
        ":japanese_lattice_populator_resources",
        ":japanese_model_cc_proto",
        ":japanese_model_linear_cc_fbs",
        ":japanese_model_linear_pron_only_cc_fbs",
        ":japanese_node_mecari",
        ":model_cc_proto",
        ":pron_type",
        ":trainer",
        ":trainer_common",
        "//mecari/counter_suffix:suffix_word_map_cc_fbs",
        "//mecari/counter_suffix:suffix_word_verbalizer_cc_fbs",
        "//mecari/counter_suffix:suffix_word_verbalizer_rules_cc_fbs",
        "//mecari/lexicon:japanese_lexicon",
        "//mecari/lexicon/builder:japanese_dictionary_builder",
        "//mecari/pitch_accent:japanese_accent_feature_extractor",
        "//mecari/pitch_accent:japanese_accent_feature_extractor_cc_fbs",
        "//mecari/pitch_accent:japanese_accent_feature_extractor_config_cc_fbs",
        "//mecari/testing:mecari_test_main",
        "//mecari/testing:parse_text_proto",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/strings:string_view",
        "@abseil-cpp//absl/types:span",
        "@flatbuffers//:runtime_cc",
        "@subako_nlp//subako_nlp/flatbuffers:flatbuffers_build",
        "@subako_nlp//subako_nlp/structured_perceptron:evaluation_cc_proto",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_build",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_cc_fbs",
        "@subako_nlp//subako_nlp/structured_perceptron:mutable_feature_indexer",
        "@subako_nlp//subako_nlp/structured_perceptron/trainer:optimizer_params_cc_proto",
    ],
)

cc_library(
    name = "japanese_feature_extractor",
    hdrs = ["japanese_feature_extractor.h"],
    deps = [
        ":analyzer_diagnostics",
        ":code_point_distances",
        ":feature_adder",
        ":japanese_feature_extractor_cc_fbs",
        ":japanese_feature_extractor_config_cc_fbs",
        ":substring_distances",
        ":text",
        "//mecari/char_category",
        "//mecari/char_category:char_category_enum",
        "//mecari/char_category:japanese_char_categories",
        "//mecari/semiotic:japanese_number_factorization",
        "//mecari/semiotic:japanese_semiotic_type",
        "//mecari/semiotic:url_matcher",
        "@abseil-cpp//absl/container:inlined_vector",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@marisa-trie//:marisa-trie",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer",
    ],
)

cc_test(
    name = "japanese_feature_extractor_test",
    srcs = ["japanese_feature_extractor_test.cc"],
    deps = [
        ":japanese_feature_extractor",
        ":japanese_feature_extractor_config_cc_fbs",
        ":japanese_lattice_mecari",
        ":japanese_node_mecari",
        "//mecari/semiotic:japanese_semiotic_type",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@flatbuffers",
        "@marisa-trie//:marisa-trie",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_cc_fbs",
        "@subako_nlp//subako_nlp/structured_perceptron:mutable_feature_indexer",
    ],
)

proto_library(
    name = "japanese_feature_extractor_config_proto",
    srcs = ["japanese_feature_extractor_config.proto"],
    option_deps = ["@protobuf//:cpp_features_proto"],
)

cc_proto_library(
    name = "japanese_feature_extractor_config_cc_proto",
    deps = [":japanese_feature_extractor_config_proto"],
)

flatbuffers_library(
    name = "japanese_feature_extractor_config_fbs",
    srcs = ["japanese_feature_extractor_config.fbs"],
)

cc_lite_flatbuffers_library(
    name = "japanese_feature_extractor_config_cc_fbs",
    deps = [":japanese_feature_extractor_config_fbs"],
)

exports_files(["japanese_feature_extractor_config.textproto"])

cc_library(
    name = "japanese_feature_extractor_data_manip",
    srcs = ["japanese_feature_extractor_data_manip.cc"],
    hdrs = ["japanese_feature_extractor_data_manip.h"],
    deps = [
        ":japanese_feature_extractor_config_cc_fbs",
        ":japanese_feature_extractor_config_cc_proto",
        "@abseil-cpp//absl/log:check",
        "@flatbuffers",
        "@marisa-trie//:marisa-trie",
        "@protobuf//:protobuf_lite",
        "@subako_nlp//subako_nlp/flatbuffers:flatbuffers_build",
    ],
)

cc_library(
    name = "filesystem",
    srcs = ["filesystem.cc"],
    hdrs = ["filesystem.h"],
    deps = [
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_builder",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@gloop//gloop/util/gtl:unique_array",
        "@gloop//gloop/util/status",
        "@protobuf",
        "@subako_nlp//subako_nlp/textproto:textproto_parse",
    ],
)

cc_library(
    name = "xz_decompress",
    srcs = ["xz_decompress.cc"],
    hdrs = ["xz_decompress.h"],
    deps = [
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/strings",
        "@gloop//gloop/util/status",
        "@xz//:lzma",
    ],
)

cc_test(
    name = "xz_decompress_test",
    srcs = ["xz_decompress_test.cc"],
    deps = [
        ":xz_decompress",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/strings:string_view",
    ],
)

proto_library(
    name = "test_proto",
    testonly = True,
    srcs = ["test.proto"],
)

cc_proto_library(
    name = "test_cc_proto",
    testonly = True,
    deps = [":test_proto"],
)

cc_test(
    name = "filesystem_test",
    srcs = [
        "filesystem_test.cc",
    ],
    deps = [
        ":filesystem",
        ":test_cc_proto",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/strings",
    ],
)

cc_binary(
    name = "mecari_train_main",
    srcs = ["mecari_train_main.cc"],
    deps = [
        ":filesystem",
        ":japanese_feature_extractor_config_cc_proto",
        ":japanese_model_cc_proto",
        ":japanese_populator_resources_flags",
        ":model_cc_proto",
        ":pron_type",
        ":trainer",
        ":trainer_common",
        "//mecari/pitch_accent:japanese_accent_feature_extractor",
        "//mecari/pitch_accent:japanese_accent_feature_extractor_config_cc_proto",
        "@abseil-cpp//absl/flags:flag",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/strings:string_view",
        "@gloop//gloop/base:init_google",
        "@gloop//gloop/thread/fiber",
        "@gloop//gloop/thread/fiber:fiber-options",
        "@protobuf//:any_cc_proto",
        "@subako_nlp//subako_nlp/structured_perceptron/trainer:optimizer_params_cc_proto",
    ],
)

cc_binary(
    name = "mecari_analyze_main",
    srcs = ["mecari_analyze_main.cc"],
    deps = [
        ":corpus_cc_proto",
        ":corpus_format_flag",
        ":corpus_to_ltsv",
        ":detokenizer",
        ":filesystem",
        ":input_normalization",
        ":io",
        ":japanese_analyzer_file_loader",
        ":japanese_mcorpus_format",
        ":japanese_nodes_to_sentence",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/flags:flag",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@gloop//gloop/base:init_google",
        "@gloop//gloop/base:sysinfo",
        "@gloop//gloop/thread/fiber",
        "@gloop//gloop/thread/fiber:channel",
        "@gloop//gloop/thread/fiber:fiber-options",
        "@gloop//gloop/thread/fiber/contrib/bounded_bundle",
        "@gloop//gloop/util/gtl:value_or_die",
    ],
)

cc_test(
    name = "path_constraint_benchmark",
    srcs = ["path_constraint_benchmark.cc"],
    deps = [
        ":corpus_cc_proto",
        ":path_constraint",
        ":span",
        "//mecari/testing:mecari_test_main",
        "//mecari/testing:path_constraint_testing",
        "@abseil-cpp//absl/strings:string_view",
        "@abseil-cpp//absl/types:span",
    ],
)

cc_binary(
    name = "mecari_evaluate_main",
    srcs = ["mecari_evaluate_main.cc"],
    deps = [
        ":corpus_cc_proto",
        ":evaluator",
        ":filesystem",
        ":io",
        "@abseil-cpp//absl/flags:flag",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@gloop//gloop/base:init_google",
        "@subako_nlp//subako_nlp/structured_perceptron:metric",
    ],
)

cc_library(
    name = "text",
    hdrs = ["text.h"],
    deps = [
        "@subako_nlp//subako_nlp/unicode:unicode_string",
    ],
)

cc_binary(
    name = "japanese_build_base_model_main",
    srcs = ["japanese_build_base_model_main.cc"],
    deps = [
        ":corpus_cc_proto",
        ":filesystem",
        ":io",
        ":japanese_lattice_populator_data_builder",
        ":japanese_model_base_cc_fbs",
        ":japanese_populator_resources_flags",
        ":pron_type",
        "//mecari/lexicon/builder:japanese_dictionary_builder",
        "@abseil-cpp//absl/flags:flag",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/types:span",
        "@flatbuffers",
        "@gloop//gloop/base:init_google",
        "@protobuf//:any_cc_proto",
    ],
)

cc_library(
    name = "japanese_mcorpus_format",
    srcs = ["japanese_mcorpus_format.cc"],
    hdrs = ["japanese_mcorpus_format.h"],
    deps = [
        ":corpus_cc_proto",
        ":corpus_to_ltsv",
        ":special_prons",
        "//mecari/mcorpus:cst",
        "//mecari/mcorpus:cst_parse",
        "//mecari/mcorpus:cst_print",
        "//mecari/pitch_accent:japanese_corpus_pitch_accent",
        "//mecari/pitch_accent:japanese_pitch_accent_annotation_parser",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
    ],
)

cc_test(
    name = "japanese_mcorpus_format_test",
    srcs = ["japanese_mcorpus_format_test.cc"],
    deps = [
        ":corpus_cc_proto",
        ":japanese_mcorpus_format",
        "//mecari/testing:mecari_test_main",
        "//mecari/testing:parse_text_proto",
    ],
)

cc_library(
    name = "japanese_lattice_populator",
    srcs = ["japanese_lattice_populator.cc"],
    hdrs = ["japanese_lattice_populator.h"],
    deps = [
        ":analyzer_diagnostics",
        ":japanese_lattice_populator_resources",
        ":japanese_util",
        ":pron_type",
        ":span",
        ":special_prons",
        ":text",
        ":util",
        "//mecari/char_category",
        "//mecari/char_category:japanese_char_categories",
        "//mecari/counter_suffix:japanese_apply_number_suffix",
        "//mecari/foreign_script:japanese_transliterator",
        "//mecari/lexicon:japanese_lexicon",
        "//mecari/lexicon:japanese_pronunciation_list_data",
        "//mecari/mecab_mozc:japanese_node_mecab",
        "//mecari/mecab_mozc:mecab_context_info",
        "//mecari/semiotic:japanese_ascii_verbalization",
        "//mecari/semiotic:japanese_numeric_spans",
        "//mecari/semiotic:japanese_populate_base_prefixed_digits",
        "//mecari/semiotic:japanese_populate_dates",
        "//mecari/semiotic:japanese_populate_fractions",
        "//mecari/semiotic:japanese_populate_money",
        "//mecari/semiotic:japanese_populate_numbers",
        "//mecari/semiotic:japanese_populate_ratios",
        "//mecari/semiotic:japanese_populate_times",
        "//mecari/semiotic:japanese_semiotic_populator",
        "//mecari/semiotic:url_matcher",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_builder",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@gloop//gloop/util/gtl:unique_array",
        "@icu//icu4c/source/common:platform",
        "@subako_nlp//subako_nlp/text_matchers",
        "@subako_nlp//subako_nlp/text_matchers:text_matchers_emoji",
        "@subako_nlp//subako_nlp/text_matchers:text_matchers_unicode",
        "@subako_nlp//subako_nlp/unicode:utf8_fold_case",
        "@subako_nlp//subako_nlp/unicode:utf8_normalize",
    ],
)

cc_test(
    name = "japanese_lattice_populator_test",
    srcs = ["japanese_lattice_populator_test.cc"],
    deps = [
        ":base_japanese_lattice",
        ":base_japanese_node",
        ":corpus_cc_proto",
        ":japanese_lattice_populator",
        ":japanese_lattice_populator_resources",
        ":pron_type",
        ":span",
        "//mecari/char_category:japanese_char_categories",
        "//mecari/lexicon:japanese_lexicon",
        "//mecari/lexicon/builder:japanese_dictionary_builder",
        "//mecari/lexicon/builder:japanese_lexicon_builder",
        "//mecari/testing:mecari_test_main",
        "//mecari/testing:mock_japanese_transliterator",
        "@abseil-cpp//absl/strings:string_view",
        "@flatbuffers",
        "@subako_nlp//subako_nlp/unicode:unicode_string",
    ],
)

cc_library(
    name = "japanese_annotation_populator",
    hdrs = ["japanese_annotation_populator.h"],
    deps = [
        ":analyzer_diagnostics",
        ":corpus_cc_proto",
        ":detokenizer",
        ":japanese_lattice_populator",
        ":path_constraint",
        ":span",
        ":special_prons",
        "//mecari/fuzzy_pron:fuzzy_token_to_node_aligner",
        "//mecari/fuzzy_pron:japanese_fuzzy_pron_match",
        "//mecari/lexicon:japanese_dictionary_tag",
        "//mecari/pitch_accent:accent_label",
        "//mecari/semiotic:japanese_semiotic_type",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_builder",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@gloop//gloop/util/status:ret_check",
        "@protobuf",
        "@subako_nlp//subako_nlp/unicode:utf8_decode",
    ],
)

cc_library(
    name = "path_constraint",
    srcs = ["path_constraint.cc"],
    hdrs = ["path_constraint.h"],
    deps = [
        ":corpus_cc_proto",
        ":span",
        ":special_prons",
        "//mecari/fuzzy_pron:japanese_fuzzy_pron_match",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/container:inlined_vector",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@protobuf",
        "@subako_nlp//subako_nlp/text_lattice:viterbi_decoder",
    ],
)

cc_test(
    name = "path_constraint_test",
    srcs = ["path_constraint_test.cc"],
    deps = [
        ":corpus_cc_proto",
        ":japanese_lattice_mecari",
        ":japanese_node_mecari",
        ":path_constraint",
        ":span",
        "//mecari/testing:mecari_test_main",
        "//mecari/testing:path_constraint_testing",
        "@abseil-cpp//absl/strings:string_view",
        "@abseil-cpp//absl/types:span",
    ],
)

cc_library(
    name = "base_japanese_analyzer",
    hdrs = ["base_japanese_analyzer.h"],
    deps = [
        ":analyzer_diagnostics",
        ":base_analyzer",
        ":japanese_annotation_populator",
        ":japanese_lattice_populator",
        ":japanese_lattice_populator_resources",
        ":path_constraint",
        ":pron_type",
        "//mecari/counter_suffix:suffix_word_verbalizer",
        "//mecari/lexicon:japanese_lexicon",
        "//mecari/semiotic/japanese_monetary_data",
        "//mecari/semiotic/time_zone_data",
        "@abseil-cpp//absl/status",
        "@subako_nlp//subako_nlp/text_lattice:viterbi_decoder",
    ],
)

cc_library(
    name = "japanese_lattice_populator_resources",
    hdrs = ["japanese_lattice_populator_resources.h"],
    deps = [
        ":japanese_lattice_populator_cc_fbs",
        ":pron_type",
        "//mecari/counter_suffix:suffix_word_verbalizer",
        "//mecari/foreign_script:japanese_transliterator",
        "//mecari/lexicon:japanese_lexicon",
        "//mecari/semiotic/japanese_monetary_data",
        "//mecari/semiotic/time_zone_data",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings:string_view",
        "@flatbuffers//:runtime_cc",
    ],
)

cc_library(
    name = "base_analyzer",
    hdrs = ["base_analyzer.h"],
    deps = [
        ":analyzer_diagnostics",
        ":corpus_cc_proto",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
    ],
)

cc_library(
    name = "japanese_lattice_populator_resources_file_loader",
    srcs = ["japanese_lattice_populator_resources_file_loader.cc"],
    hdrs = ["japanese_lattice_populator_resources_file_loader.h"],
    deps = [
        ":filesystem",
        ":japanese_lattice_populator_resources",
        ":japanese_lattice_populator_resources_loader",
        ":xz_decompress",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@gloop//gloop/util/status:ret_check",
    ],
)

cc_library(
    name = "japanese_lattice_populator_resources_loader",
    srcs = ["japanese_lattice_populator_resources_loader.cc"],
    hdrs = ["japanese_lattice_populator_resources_loader.h"],
    deps = [
        ":japanese_lattice_populator_cc_fbs",
        ":japanese_lattice_populator_resources",
        ":japanese_model_base_cc_fbs",
        ":japanese_model_linear_cc_fbs",
        ":japanese_model_linear_pron_only_cc_fbs",
        "//mecari/mecab_mozc:japanese_model_mecab_cc_fbs",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/types:span",
        "@flatbuffers",
    ],
)

cc_library(
    name = "japanese_lattice_populator_data_builder",
    srcs = ["japanese_lattice_populator_data_builder.cc"],
    hdrs = ["japanese_lattice_populator_data_builder.h"],
    deps = [
        ":filesystem",
        ":japanese_lattice_populator_cc_fbs",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@flatbuffers",
        "@subako_nlp//subako_nlp/flatbuffers:flatbuffers_build",
    ],
)

cc_library(
    name = "japanese_analyzer_populator_only",
    hdrs = ["japanese_analyzer_populator_only.h"],
    deps = [
        ":base_japanese_analyzer",
        ":japanese_lattice_populator_only",
        "@subako_nlp//subako_nlp/text_lattice:viterbi_decoder",
    ],
)

cc_library(
    name = "japanese_analyzer_with_linear_node_scorer",
    hdrs = ["japanese_analyzer_with_linear_node_scorer.h"],
    deps = [
        ":analyzer_diagnostics",
        ":base_japanese_analyzer",
        ":japanese_feature_extractor",
        ":japanese_lattice_populator_resources",
        ":path_constraint",
        "@abseil-cpp//absl/container:flat_hash_set",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/strings:string_view",
        "@gloop//gloop/util/status:ret_check",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/text_lattice",
        "@subako_nlp//subako_nlp/text_lattice:ambiguity_calculator",
        "@subako_nlp//subako_nlp/text_lattice:viterbi_decoder",
    ],
)

cc_library(
    name = "japanese_analyzer_with_linear_node_scorer_for_train",
    hdrs = ["japanese_analyzer_with_linear_node_scorer_for_train.h"],
    deps = [
        ":base_japanese_analyzer",
        ":japanese_analyzer_with_linear_node_scorer",
        ":japanese_annotation_populator",
        ":japanese_feature_extractor",
        ":japanese_lattice_populator_resources",
        ":span",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/types:span",
        "@gloop//gloop/util/status:ret_check",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
    ],
)

cc_library(
    name = "japanese_analyzer_linear",
    hdrs = ["japanese_analyzer_linear.h"],
    deps = [
        ":base_japanese_analyzer",
        ":japanese_analyzer_linear_resources",
        ":japanese_analyzer_with_linear_node_scorer",
        ":japanese_lattice_mecari",
        "//mecari/pitch_accent:japanese_analyzer_with_linear_accent_scorer",
    ],
)

cc_library(
    name = "japanese_analyzer_linear_resources",
    hdrs = ["japanese_analyzer_linear_resources.h"],
    deps = [
        ":japanese_feature_extractor",
        ":japanese_lattice_populator_resources",
        ":japanese_model_linear_cc_fbs",
        "//mecari/pitch_accent:japanese_accent_feature_extractor",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@flatbuffers",
    ],
)

cc_library(
    name = "japanese_analyzer_linear_for_train",
    hdrs = ["japanese_analyzer_linear_for_train.h"],
    deps = [
        ":base_japanese_analyzer",
        ":japanese_analyzer_with_linear_node_scorer_for_train",
        ":japanese_feature_extractor",
        ":japanese_lattice_mecari",
        ":japanese_lattice_populator_resources",
        "//mecari/pitch_accent:japanese_accent_feature_extractor",
        "//mecari/pitch_accent/train:japanese_analyzer_with_linear_accent_scorer_for_train",
    ],
)

cc_library(
    name = "japanese_analyzer_file_loader",
    hdrs = ["japanese_analyzer_file_loader.h"],
    deps = [
        ":base_japanese_analyzer",
        ":filesystem",
        ":japanese_analyzer_linear",
        ":japanese_analyzer_linear_pron_only",
        ":japanese_analyzer_linear_pron_only_resources",
        ":japanese_analyzer_linear_resources",
        ":japanese_analyzer_populator_only",
        ":japanese_lattice_mecari",
        ":japanese_lattice_mecari_pron_only",
        ":japanese_lattice_populator_only",
        ":japanese_model_base_cc_fbs",
        ":japanese_model_linear_cc_fbs",
        ":japanese_model_linear_pron_only_cc_fbs",
        ":xz_decompress",
        "//mecari/mecab_mozc:japanese_analyzer_mecab",
        "//mecari/mecab_mozc:japanese_analyzer_mecab_resources",
        "//mecari/mecab_mozc:japanese_lattice_mecab",
        "//mecari/mecab_mozc:japanese_model_mecab_cc_fbs",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@flatbuffers",
    ],
)

cc_library(
    name = "japanese_analyzer_linear_file_loader",
    hdrs = ["japanese_analyzer_linear_file_loader.h"],
    deps = [
        ":filesystem",
        ":japanese_analyzer_linear",
        ":japanese_analyzer_linear_resources",
        ":japanese_lattice_mecari",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/memory",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/strings",
        "@flatbuffers",
        "@gloop//gloop/util/status:ret_check",
    ],
)

cc_library(
    name = "japanese_nodes_to_sentence",
    hdrs = ["japanese_nodes_to_sentence.h"],
    deps = [
        ":corpus_cc_proto",
        ":text",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/strings",
        "@gloop//gloop/util/status:ret_check",
    ],
)

cc_library(
    name = "japanese_pron_and_lex_accent",
    srcs = ["japanese_pron_and_lex_accent.cc"],
    hdrs = ["japanese_pron_and_lex_accent.h"],
    deps = [
        "@abseil-cpp//absl/container:inlined_vector",
        "@abseil-cpp//absl/strings",
    ],
)

cc_library(
    name = "japanese_populator_resources_flags",
    srcs = ["japanese_populator_resources_flags.cc"],
    hdrs = ["japanese_populator_resources_flags.h"],
    deps = ["@abseil-cpp//absl/flags:flag"],
)

cc_test(
    name = "japanese_nodes_to_sentence_test",
    srcs = ["japanese_nodes_to_sentence_test.cc"],
    deps = [
        ":corpus_cc_proto",
        ":japanese_node_mecari",
        ":japanese_node_mecari_pron_only",
        ":japanese_node_populator_only",
        ":japanese_nodes_to_sentence",
        ":text",
        "//mecari/mecab_mozc:japanese_node_mecab",
        "//mecari/testing:mecari_test_main",
        "//mecari/testing:parse_text_proto",
    ],
)

cc_test(
    name = "japanese_annotation_populator_test",
    srcs = ["japanese_annotation_populator_test.cc"],
    deps = [
        ":corpus_cc_proto",
        ":japanese_annotation_populator",
        ":japanese_lattice_mecari",
        ":japanese_lattice_mecari_pron_only",
        ":japanese_lattice_populator",
        ":japanese_lattice_populator_resources",
        ":path_constraint",
        ":span",
        ":special_prons",
        "//mecari/lexicon:japanese_lexicon",
        "//mecari/lexicon/builder:japanese_dictionary_builder",
        "//mecari/mecab_mozc:japanese_lattice_mecab",
        "//mecari/testing:mecari_test_main",
        "//mecari/testing:parse_text_proto",
        "//mecari/testing:tokens",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/strings:string_view",
        "@flatbuffers",
    ],
)

cc_test(
    name = "base_japanese_analyzer_test",
    srcs = ["base_japanese_analyzer_test.cc"],
    deps = [
        ":base_japanese_analyzer",
        ":corpus_cc_proto",
        ":japanese_lattice_populator_only",
        ":japanese_lattice_populator_resources",
        ":japanese_node_debug",
        ":japanese_node_populator_only",
        ":pron_type",
        "//mecari/lexicon:japanese_lexicon",
        "//mecari/lexicon/builder:japanese_dictionary_builder",
        "//mecari/testing:mecari_test_main",
        "//mecari/testing:parse_text_proto",
        "@flatbuffers",
    ],
)

cc_test(
    name = "japanese_analyzer_with_linear_node_scorer_test",
    srcs = ["japanese_analyzer_with_linear_node_scorer_test.cc"],
    deps = [
        ":japanese_analyzer_with_linear_node_scorer",
        ":japanese_lattice_mecari",
        ":japanese_lattice_populator_resources",
        ":pron_type",
        "//mecari/lexicon:japanese_lexicon",
        "//mecari/lexicon/builder:japanese_dictionary_builder",
        "//mecari/testing:mecari_test_main",
        "//mecari/testing:mock_feature_extractor",
        "@flatbuffers",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer_cc_fbs",
        "@subako_nlp//subako_nlp/structured_perceptron:mutable_feature_indexer",
    ],
)

cc_test(
    name = "japanese_analyzer_with_linear_node_scorer_for_train_test",
    srcs = ["japanese_analyzer_with_linear_node_scorer_for_train_test.cc"],
    deps = [
        ":japanese_analyzer_with_linear_node_scorer_for_train",
        ":japanese_lattice_mecari",
        ":japanese_node_mecari",
        ":span",
        "//mecari/testing:mecari_test_main",
    ],
)

cc_library(
    name = "japanese_text_analysis",
    srcs = ["japanese_text_analysis.cc"],
    hdrs = ["japanese_text_analysis.h"],
    deps = [
        ":analyzer_diagnostics",
        ":text",
        "//mecari/char_category:japanese_char_categories",
        "//mecari/semiotic:url_matcher",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/strings",
    ],
)

cc_library(
    name = "japanese_analyzer_linear_pron_only_resources",
    hdrs = ["japanese_analyzer_linear_pron_only_resources.h"],
    deps = [
        ":japanese_feature_extractor",
        ":japanese_lattice_populator_resources",
        ":japanese_model_linear_pron_only_cc_fbs",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_macros",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@flatbuffers",
    ],
)

cc_library(
    name = "japanese_node_mecari_pron_only",
    hdrs = ["japanese_node_mecari_pron_only.h"],
    deps = [
        ":base_japanese_node",
        "@abseil-cpp//absl/types:span",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/text_lattice:text_lattice_node",
        "@subako_nlp//subako_nlp/text_lattice:viterbi_decoder_node_data",
    ],
)

cc_library(
    name = "japanese_lattice_mecari_pron_only",
    hdrs = ["japanese_lattice_mecari_pron_only.h"],
    deps = [
        ":base_japanese_lattice",
        ":base_japanese_lattice_mecari",
        ":japanese_node_mecari_pron_only",
        "@subako_nlp//subako_nlp/mallocator",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/text_lattice",
    ],
)

cc_library(
    name = "japanese_analyzer_linear_pron_only",
    hdrs = ["japanese_analyzer_linear_pron_only.h"],
    deps = [
        ":base_japanese_analyzer",
        ":japanese_analyzer_linear_pron_only_resources",
        ":japanese_analyzer_with_linear_node_scorer",
    ],
)

cc_library(
    name = "japanese_linear_model_manip",
    srcs = ["japanese_linear_model_manip.cc"],
    hdrs = ["japanese_linear_model_manip.h"],
    deps = [
        ":japanese_feature_extractor_cc_fbs",
        ":japanese_model_linear_cc_fbs",
        ":japanese_model_linear_pron_only_cc_fbs",
        "//mecari/pitch_accent:japanese_accent_feature_extractor_cc_fbs",
        "@abseil-cpp//absl/status",
        "@abseil-cpp//absl/status:status_builder",
        "@abseil-cpp//absl/status:statusor",
        "@abseil-cpp//absl/strings",
        "@flatbuffers",
    ],
)

cc_library(
    name = "substring_distances",
    srcs = ["substring_distances.cc"],
    hdrs = ["substring_distances.h"],
    deps = [
        ":text",
        "@abseil-cpp//absl/container:flat_hash_map",
        "@abseil-cpp//absl/strings",
        "@marisa-trie//:marisa-trie",
    ],
)

cc_library(
    name = "code_point_distances",
    hdrs = ["code_point_distances.h"],
    deps = [
        ":text",
        "@gloop//gloop/util/gtl:unique_array",
    ],
)

cc_library(
    name = "feature_adder",
    hdrs = ["feature_adder.h"],
    deps = [
        "@abseil-cpp//absl/container:inlined_vector",
        "@abseil-cpp//absl/strings",
        "@subako_nlp//subako_nlp/structured_perceptron:feature",
        "@subako_nlp//subako_nlp/structured_perceptron:feature_indexer",
    ],
)

cc_library(
    name = "trainer_lattice_builder",
    hdrs = ["trainer_lattice_builder.h"],
    deps = [
        ":corpus_cc_proto",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/functional:function_ref",
        "@abseil-cpp//absl/log:check",
        "@abseil-cpp//absl/status",
        "@gloop//gloop/thread/fiber",
        "@gloop//gloop/thread/fiber:channel",
        "@protobuf//:protobuf_lite",
    ],
)

cc_library(
    name = "japanese_moras",
    srcs = ["japanese_moras.cc"],
    hdrs = ["japanese_moras.h"],
    deps = [
        "@abseil-cpp//absl/strings",
        "@subako_nlp//subako_nlp/unicode:utf8_decode",
    ],
)

cc_test(
    name = "substring_distances_test",
    srcs = ["substring_distances_test.cc"],
    deps = [
        ":substring_distances",
        ":text",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/strings",
        "@marisa-trie//:marisa-trie",
    ],
)

cc_test(
    name = "code_point_distances_test",
    srcs = ["code_point_distances_test.cc"],
    deps = [
        ":code_point_distances",
        ":text",
        "//mecari/testing:mecari_test_main",
    ],
)

cc_test(
    name = "japanese_moras_test",
    srcs = ["japanese_moras_test.cc"],
    deps = [
        ":japanese_moras",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/strings",
        "@abseil-cpp//absl/strings:string_view",
    ],
)
