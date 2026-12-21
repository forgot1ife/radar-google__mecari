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
    name = "japanese_monetary_data_fbs",
    srcs = ["japanese_monetary_data.fbs"],
)

cc_lite_flatbuffers_library(
    name = "japanese_monetary_data_cc_fbs",
    deps = [":japanese_monetary_data_fbs"],
)

cc_binary(
    name = "build_japanese_monetary_data_main",
    srcs = ["build_japanese_monetary_data_main.cc"],
    deps = [
        ":japanese_monetary_data_cc_fbs",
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
        "@abseil-cpp//absl/types:span",
        "@flatbuffers",
        "@icu//icu4c/source/common:platform",
        "@marisa-trie//:marisa-trie",
        "@subako_nlp//subako_nlp/unicode:utf8_decode",
    ],
)

genrule(
    name = "currencies_with_dollar_affix_tsv",
    srcs = ["data/currencies_with_dollar_affix.txt"],
    outs = ["currencies_with_dollar_affix.tsv"],
    cmd = "sed '/^#/d; s/.*/$$\\0\\t\\0$$/' '$<' > '$@'",
)

genrule(
    name = "japanese_monetary_data_bin",
    srcs = [
        ":currencies_with_dollar_affix.tsv",
        "data/currency_symbols_to_iso.tsv",
        "data/currency_symbols_with_abbreviated_country_to_iso.tsv",
        "data/iso4217_code_mappings.tsv",
        "data/iso4217_currencies_0_subunits.txt",
        "data/iso4217_currencies_1000_subunits.txt",
        "data/iso4217_currencies_100_subunits.txt",
        "data/iso4217_currencies_100_subunits_eurozone_legacy.txt",
        "data/iso4217_currencies_5_subunits.txt",
        "data/pron_subunit_with_country.tsv",
        "data/pron_subunit_without_country.tsv",
        "data/pron_unit_with_country.tsv",
        "data/pron_unit_without_country.tsv",
        "data/symbol_to_iso4217.tsv",
        "data/symbol_to_iso4217_with_country.tsv",
        "data/symbol_to_iso4217_without_country.tsv",
    ],
    outs = ["japanese_monetary_data.bin"],
    cmd = "$(execpath :build_japanese_monetary_data_main) " + " ".join([
        "--iso4217_subunits_100='$(execpath data/iso4217_currencies_100_subunits.txt)'",
        "--iso4217_subunits_100_eurozone_legacy='$(execpath data/iso4217_currencies_100_subunits_eurozone_legacy.txt)'",
        "--iso4217_subunits_1000='$(execpath data/iso4217_currencies_1000_subunits.txt)'",
        "--iso4217_subunits_5='$(execpath data/iso4217_currencies_5_subunits.txt)'",
        "--iso4217_subunits_0='$(execpath data/iso4217_currencies_0_subunits.txt)'",
        "--symbols_to_iso4217='%s'" % ",".join([
            "$(execpath data/iso4217_code_mappings.tsv)",
            "$(execpath data/symbol_to_iso4217.tsv)",
        ]),
        "--symbols_to_iso4217_with_country='%s'" % ",".join([
            "$(execpath data/currency_symbols_with_abbreviated_country_to_iso.tsv)",
            "$(execpath data/symbol_to_iso4217_with_country.tsv)",
        ]),
        "--symbols_to_iso4217_without_country='%s'" % ",".join([
            "$(execpath data/currency_symbols_to_iso.tsv)",
            "$(execpath data/symbol_to_iso4217_without_country.tsv)",
        ]),
        "--symbols_to_symbols='$(execpath :currencies_with_dollar_affix.tsv)'",
        "--pron_subunit_with_country='$(execpath data/pron_subunit_with_country.tsv)'",
        "--pron_subunit_without_country='$(execpath data/pron_subunit_without_country.tsv)'",
        "--pron_unit_with_country='$(execpath data/pron_unit_with_country.tsv)'",
        "--pron_unit_without_country='$(execpath data/pron_unit_without_country.tsv)'",
        "--output='$@'",
    ]),
    message = "Building Japanese monetary units data...",
    tools = [":build_japanese_monetary_data_main"],
)

cc_library(
    name = "japanese_monetary_data",
    srcs = ["japanese_monetary_data.cc"],
    hdrs = ["japanese_monetary_data.h"],
    deps = [
        ":japanese_monetary_data_cc_fbs",
        "//mecari:japanese_pron_and_lex_accent",
        "@abseil-cpp//absl/algorithm:container",
        "@abseil-cpp//absl/container:inlined_vector",
        "@abseil-cpp//absl/log",
        "@abseil-cpp//absl/strings",
        "@flatbuffers",
        "@marisa-trie//:marisa-trie",
    ],
)

cc_test(
    name = "japanese_monetary_data_test",
    srcs = ["japanese_monetary_data_test.cc"],
    data = [":japanese_monetary_data.bin"],
    deps = [
        ":japanese_monetary_data",
        ":japanese_monetary_data_cc_fbs",
        "//mecari:filesystem",
        "//mecari/testing:get_runfiles_dir",
        "//mecari/testing:mecari_test_main",
        "@abseil-cpp//absl/log:check",
        "@flatbuffers",
    ],
)
