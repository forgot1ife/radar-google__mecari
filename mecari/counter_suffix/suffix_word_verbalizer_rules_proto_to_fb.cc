// Copyright 2026 Google LLC.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "mecari/counter_suffix/suffix_word_verbalizer_rules_proto_to_fb.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/log/check.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/status/statusor.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "flatbuffers/string.h"
#include "flatbuffers/vector.h"
#include "google/protobuf/message.h"
#include "google/protobuf/repeated_ptr_field.h"
#include "mecari/counter_suffix/suffix_word_verbalizer_rules.lite.fbs.h"
#include "mecari/counter_suffix/suffix_word_verbalizer_rules.pb.h"
#include "mecari/counter_suffix/suffix_word_verbalizer_rules_matchers.lite.fbs.h"
#include "mecari/counter_suffix/suffix_word_verbalizer_rules_matchers.pb.h"
#include "mecari/pron_converter/convert_to_tenji_reading.h"
#include "mecari/pron_type.h"

namespace mecari::counter_suffix {

namespace {

using ::flatbuffers::FlatBufferBuilder;
using ::flatbuffers::Offset;
using ::flatbuffers::String;
using ::flatbuffers::Vector;

class Converter {
 public:
  Converter(FlatBufferBuilder* fbb, PronType pron_type)
      : fbb_(*fbb), pron_type_(pron_type) {}

 private:
  Offset<NumTextMatcher> From(const fbsproto::NumTextMatcher& proto) {
    const auto eq = SortedFrom(proto.eq());
    const auto pron = From(proto.pron());
    return CreateNumTextMatcher(fbb_, eq, pron);
  }

  Offset<LastDigitMatcher> From(const fbsproto::LastDigitMatcher& proto) {
    const auto eq = ToUint8(proto.eq());
    const auto pron = From(proto.pron());
    return CreateLastDigitMatcher(fbb_, eq, pron);
  }

  absl::Status ValidateNumberMatcher(const fbsproto::NumberMatcher& proto) {
    for (const auto eq : proto.eq()) {
      if (eq < 0 || (eq > 10 && eq != 14 && eq != 17 && eq != 24 && eq != 27)) {
        return absl::InvalidArgumentError(
            "`num.eq` must be in the [0, 10] range or 14, 17, 24, 27");
      }
    }
    return absl::OkStatus();
  }

  absl::Status ValidateNumberMatchers(
      const google::protobuf::RepeatedPtrField<fbsproto::NumberMatcher>&
          proto) {
    for (const auto& x : proto) ABSL_RETURN_IF_ERROR(ValidateNumberMatcher(x));
    return absl::OkStatus();
  }

  Offset<NumberMatcher> From(const fbsproto::NumberMatcher& proto) {
    const auto code_point_before = From(proto.code_point_before());
    const auto eq = ToUint8(proto.eq());
    const auto pron = From(proto.pron());
    return CreateNumberMatcher(fbb_, code_point_before, eq, pron);
  }

  Offset<PronReplacements> From(const fbsproto::PronReplacements& proto) {
    const auto num = From(proto.num());
    const auto suf = From(proto.suf());
    return CreatePronReplacements(fbb_, num, suf, proto.preserve());
  }

  Offset<DefaultMatcher> From(const fbsproto::DefaultMatcher& proto) {
    return CreateDefaultMatcher(fbb_, From(proto.pron()));
  }

  Offset<NumPronSuffixMatcher> From(
      const fbsproto::NumPronSuffixMatcher& proto) {
    // Validate oneofs.
    CHECK(!(proto.sokuon() && !proto.replace().empty()))
        << google::protobuf::Utf8Format(proto);
    CHECK(!(proto.suf() != fbsproto::NumPronSuffixMatcher::NIL &&
            !proto.suf_replace().empty()))
        << google::protobuf::Utf8Format(proto);
    CHECK_LE(proto.decimal_fraction_digits_count_lt(), 0xff);
    const auto replace = From(proto.replace());
    const auto suf_replace = From(proto.suf_replace());
    return CreateNumPronSuffixMatcher(
        fbb_, static_cast<NumPronSuffix>(proto.val()), proto.sokuon(), replace,
        static_cast<CounterSuffixModificationType>(proto.suf()), suf_replace,
        proto.decimal_fraction_digits_count_lt());
  }

  template <typename T>
  auto From(const google::protobuf::RepeatedPtrField<T>& proto) -> auto {
    using ReturnElementType = decltype(From(proto[0]));
    if (proto.empty()) return Offset<Vector<ReturnElementType>>{};
    std::vector<ReturnElementType> elements;
    elements.reserve(proto.size());
    for (auto& x : proto) elements.push_back(From(x));
    return fbb_.CreateVector<ReturnElementType>(elements);
  }

  Offset<ExceptionRuleValue> From(
      const fbsproto::SuffixWordVerbalizerRules::ExceptionRule& proto) {
    CHECK_OK(ValidateNumberMatchers(proto.num()))
        << google::protobuf::Utf8Format(proto);
    const auto code_point_before_ne = SortedFrom(proto.code_point_before_ne());
    const auto num = From(proto.num());
    const auto last_digit = From(proto.last_digit());
    const auto num_text = From(proto.num_text());
    const Offset<DefaultMatcher> otherwise =
        proto.has_otherwise() ? From(proto.otherwise()) : 0;
    return CreateExceptionRuleValue(fbb_, code_point_before_ne, num, last_digit,
                                    num_text, otherwise);
  }

  Offset<UniDicCategoryRuleValue> From(
      const fbsproto::SuffixWordVerbalizerRules::UniDicCategoryRule& proto) {
    return CreateUniDicCategoryRuleValue(fbb_, From(proto.num_pron()));
  }

  Offset<GeneralCategoryRule> From(
      const fbsproto::SuffixWordVerbalizerRules::GeneralCategoryRule& proto) {
    return CreateGeneralCategoryRule(
        fbb_, static_cast<GeneralCategory>(proto.category()),
        From(proto.num_pron()));
  }

  Offset<Vector<Offset<String>>> SortedFrom(
      const google::protobuf::RepeatedPtrField<std::string>& xs) {
    if (xs.empty()) return {};
    std::vector<std::string> sorted_xs(xs.begin(), xs.end());
    absl::c_sort(sorted_xs);
    std::vector<Offset<String>> strings;
    strings.reserve(sorted_xs.size());
    for (const auto& x : sorted_xs)
      strings.push_back(fbb_.CreateSharedString(x));
    return fbb_.CreateVector(strings);
  }

  template <typename T>
  Offset<Vector<T>> From(const google::protobuf::RepeatedField<T>& xs) {
    if (xs.empty()) return {};
    return fbb_.CreateVector(xs.data(), xs.size());
  }

  Offset<Vector<std::uint8_t>> ToUint8(
      const google::protobuf::RepeatedField<std::int32_t>& xs) {
    if (xs.empty()) return {};
    return fbb_.CreateVector<std::uint8_t>(
        xs.size(), [&](const std::size_t i) -> std::uint8_t {
          CHECK_GE(xs[i], 0);
          CHECK_LE(xs[i], 0xff);
          return static_cast<std::uint8_t>(xs[i]);
        });
  }

  Offset<flatbuffers::String> From(absl::string_view str) {
    if (str.empty()) return {};
    return fbb_.CreateSharedString(str.data(), str.size());
  }

  // Finds the first non-unique element in a sorted vector.
  template <typename T, typename KeyFn>
  absl::Status ValidateKeyUniqueness(const Vector<Offset<T>>& xs,
                                     KeyFn key_fn) {
    if (xs.size() == 0) return absl::OkStatus();
    auto prev = key_fn(*xs[0]);
    for (std::size_t i = 1; i < xs.size(); ++i) {
      const auto cur = key_fn(*xs[i]);
      if (cur == prev)
        return absl::InvalidArgumentError(absl::StrCat("Duplicate key: ", cur));
      prev = cur;
    }
    return absl::OkStatus();
  }

  absl::StatusOr<Offset<Vector<Offset<ExceptionRuleMapping>>>>
  BuildExceptionRulesMapping(
      const google::protobuf::RepeatedPtrField<
          fbsproto::SuffixWordVerbalizerRules::ExceptionRule>& proto) {
    std::vector<Offset<ExceptionRuleMapping>> mappings;
    for (std::size_t i = 0; i < proto.size(); i++) {
      if (proto[i].suf().empty())
        return absl::InvalidArgumentError("exception_rule.suf cannot be empty");
      for (const auto& key : proto[i].suf())
        mappings.push_back(CreateExceptionRuleMapping(fbb_, From(key), i));
      for (const fbsproto::SuffixWordVerbalizerRules::SufWithPron&
               suf_with_pron : proto[i].suf_with_pron()) {
        switch (pron_type_) {
          case PronType::kProns:
            for (const std::string& pron : suf_with_pron.pron()) {
              mappings.push_back(CreateExceptionRuleMapping(
                  fbb_, From(absl::StrCat(suf_with_pron.suf(), "\t", pron)),
                  i));
            }
            break;
          case PronType::kReadings: {
            const google::protobuf::RepeatedPtrField<std::string>& prons =
                suf_with_pron.reading().empty() ? suf_with_pron.pron()
                                                : suf_with_pron.reading();
            for (const std::string& pron : prons) {
              mappings.push_back(CreateExceptionRuleMapping(
                  fbb_, From(absl::StrCat(suf_with_pron.suf(), "\t", pron)),
                  i));
            }
          } break;
          case PronType::kTenji:
            for (int j = 0; j < suf_with_pron.pron_size(); ++j) {
              if (suf_with_pron.reading().size() == suf_with_pron.pron_size()) {
                ABSL_ASSIGN_OR_RETURN(
                    std::string tenji_reading,
                    ConvertToTenjiReading(suf_with_pron.reading(j),
                                          suf_with_pron.pron(j)));
                mappings.push_back(CreateExceptionRuleMapping(
                    fbb_,
                    From(
                        absl::StrCat(suf_with_pron.suf(), "\t", tenji_reading)),
                    i));
              } else {
                mappings.push_back(CreateExceptionRuleMapping(
                    fbb_,
                    From(absl::StrCat(suf_with_pron.suf(), "\t",
                                      suf_with_pron.pron(j))),
                    i));
              }
            }
            break;
        }
      }
    }
    const auto result = fbb_.CreateVectorOfSortedTables(&mappings);
    ABSL_RETURN_IF_ERROR(ValidateKeyUniqueness(*Get(result), [](const auto& x) {
      return x.suf()->string_view();
    })) << " (exception_rule.suf)";
    return result;
  }

  absl::StatusOr<Offset<Vector<Offset<UniDicCategoryRuleMapping>>>>
  BuildUniDicMapping(
      const google::protobuf::RepeatedPtrField<
          fbsproto::SuffixWordVerbalizerRules::UniDicCategoryRule>& proto) {
    std::vector<Offset<UniDicCategoryRuleMapping>> mappings;
    for (std::size_t i = 0; i < proto.size(); i++) {
      if (proto[i].category().empty()) {
        return absl::InvalidArgumentError(
            "unidic_category_rule.category cannot be empty");
      }
      for (const auto& key : proto[i].category())
        mappings.push_back(CreateUniDicCategoryRuleMapping(fbb_, From(key), i));
    }
    const auto result = fbb_.CreateVectorOfSortedTables(&mappings);
    ABSL_RETURN_IF_ERROR(ValidateKeyUniqueness(*Get(result), [](const auto& x) {
      return x.category()->string_view();
    })) << " (unidic_category_rule.category)";
    return result;
  }

  absl::StatusOr<Offset<Vector<Offset<GeneralCategoryRule>>>>
  BuildGeneralCategoryRules(
      const google::protobuf::RepeatedPtrField<
          fbsproto::SuffixWordVerbalizerRules::GeneralCategoryRule>& proto) {
    std::vector<Offset<GeneralCategoryRule>> categories;
    categories.reserve(proto.size());
    for (auto& proto_rule : proto) categories.push_back(From(proto_rule));
    const auto result = fbb_.CreateVectorOfSortedTables(&categories);
    ABSL_RETURN_IF_ERROR(ValidateKeyUniqueness(*Get(result), [](const auto& x) {
      return x.category();
    })) << " (general_category_rule.category)";
    return result;
  }

 public:
  absl::StatusOr<Offset<SuffixWordVerbalizerRules>> From(
      const fbsproto::SuffixWordVerbalizerRules& proto) {
    const auto fb_exception_rules_values = From(proto.exception_rule());
    ABSL_ASSIGN_OR_RETURN(const auto fb_exception_rules_map,
                          BuildExceptionRulesMapping(proto.exception_rule()));

    const auto fb_unidic_rules_values = From(proto.unidic_category_rule());
    ABSL_ASSIGN_OR_RETURN(const auto fb_unidic_rules_map,
                          BuildUniDicMapping(proto.unidic_category_rule()));

    ABSL_ASSIGN_OR_RETURN(
        const auto fb_general_category_rules,
        BuildGeneralCategoryRules(proto.general_category_rule()));

    return CreateSuffixWordVerbalizerRules(
        fbb_, fb_exception_rules_map, fb_exception_rules_values,
        fb_unidic_rules_map, fb_unidic_rules_values, fb_general_category_rules);
  }

 private:
  template <typename T>
  const T* Get(const Offset<T>& offset) {
    return flatbuffers::GetTemporaryPointer(fbb_, offset);
  }

  FlatBufferBuilder& fbb_;
  PronType pron_type_;
};

}  // namespace

absl::StatusOr<flatbuffers::Offset<SuffixWordVerbalizerRules>> ToFlatBuffer(
    flatbuffers::FlatBufferBuilder* fbb,
    const fbsproto::SuffixWordVerbalizerRules& proto, PronType pron_type) {
  return Converter(fbb, pron_type).From(proto);
}

}  // namespace mecari::counter_suffix
