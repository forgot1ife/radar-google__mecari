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

#ifndef MECARI_SEMIOTIC_JAPANESE_POPULATE_NUMBERS_H_
#define MECARI_SEMIOTIC_JAPANESE_POPULATE_NUMBERS_H_

#include <utility>

#include "absl/container/inlined_vector.h"
#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/string_view.h"
#include "absl/types/span.h"
#include "mecari/japanese_pron_and_lex_accent.h"
#include "mecari/pron_type.h"
#include "mecari/semiotic/japanese_base_populator.h"
#include "mecari/semiotic/japanese_number_factorization.h"
#include "mecari/semiotic/japanese_number_verbalization.h"
#include "mecari/semiotic/japanese_numeric_spans.h"
#include "mecari/semiotic/japanese_semiotic_populator.h"
#include "mecari/semiotic/japanese_semiotic_type.h"
#include "mecari/span.h"
#include "mecari/text.h"

namespace mecari {

template <typename LatticeT>
class NumberPopulator : BaseLatticePopulator<LatticeT> {
 public:
  using BaseLatticePopulator<LatticeT>::BaseLatticePopulator;

  void Populate(absl::Span<const NumericSpan> numeric_spans) {
    for (int i = 0; i < numeric_spans.size(); ++i) {
      const auto& span = numeric_spans[i];

      if (span.is_decimal_int) {
        if (i == numeric_spans.size() - 1) {
          LOG(ERROR) << "Internal error: `decimal_int` not followed by a "
                        "`decimal_frac_span`:\n  "
                     << span.DebugString(TextSlice{this->lattice_.text()})
                     << "\n  (end)";
          continue;
        }
        const NumericSpan& frac_span = numeric_spans[i + 1];
        if (!frac_span.is_decimal_frac()) {
          LOG(ERROR) << "Internal error: `decimal_int` not followed by a "
                        "`decimal_frac_span`:\n  "
                     << span.DebugString(TextSlice{this->lattice_.text()})
                     << "\n. "
                     << frac_span.DebugString(TextSlice{this->lattice_.text()});
          continue;
        }
        const absl::Status status = PopulateDecimal(span, frac_span);
        if (status.ok()) {
          ++i;
        } else {
          LOG(WARNING) << "Verbalization error: " << status;
        }
      } else if (!span.digits.empty()) {
        if (span.verbalizable_as_cardinal() ||
            (!span.has_kanji() && span.is_two_digits_with_leading_zero())) {
          PopulateCardinal(span);
        }
        if (!span.has_kanji_power && span.group_separator != U' ') {
          const PronType pron_type = this->pron_type();
          if (span.digits.size() > 1) {
            PopulateDigits(JapaneseSemioticType::DIGITS,
                           JapaneseSemioticType::DIGITS_S, span, kZero,
                           [pron_type](int digit) {
                             return GetNativeDigitPronLong(digit, pron_type);
                           });
          } else if (span.digits[0] == 2) {
            this->AddOrUpdate(JapaneseSemioticType::DIGITS, span.span,
                              {kTwoLong});
          } else if (span.digits[0] == 5) {
            this->AddOrUpdate(JapaneseSemioticType::DIGITS, span.span,
                              {kFiveLong});
          }
          if (span.has_zero()) {
            PopulateDigits(
                JapaneseSemioticType::DIGITS_ZERO_REI,
                JapaneseSemioticType::DIGITS_ZERO_REI_S, span,
                pron_type == PronType::kProns ? kZeroRei : kZeroReiReading,
                [pron_type](int digit) {
                  return GetNativeDigitPronLong(digit, pron_type);
                });
            PopulateDigits(JapaneseSemioticType::DIGITS_ZERO_MARU,
                           JapaneseSemioticType::DIGITS_ZERO_MARU_S, span,
                           kZeroMaru, [pron_type](int digit) {
                             return GetNativeDigitPronLong(digit, pron_type);
                           });
          }
          if (pron_type != PronType::kTenji && !span.has_kanji_digit &&
              (span.digits.size() > 1 || span.digits[0] != 0)) {
            absl::InlinedVector<PronAndLexAccent, kMaxCardinalDigits> digits;
            digits.reserve(span.digits.size());
            for (const auto digit : span.digits) {
              digits.push_back(GetEnglishDigitPron(digit));
            }
            this->AddOrUpdate(JapaneseSemioticType::DIGITS_EN, span.span,
                              std::move(digits));
          }
        }
      }
    }
  }

 private:
  void PopulateCardinal(const NumericSpan& num_span) {
    absl::InlinedVector<PronAndLexAccent, kMaxCardinalDigits> parts;
    if (num_span.is_two_digits_with_leading_zero()) {
      // Two digits with a leading zero.
      Digits digits = num_span.digits;
      digits.erase(digits.begin());
      parts = UnsafeVerbalizeCardinalFromDigits(digits, /*zero_rei=*/false,
                                                this->pron_type());
    } else {
      parts = UnsafeVerbalizeCardinalFromDigits(
          num_span.digits, /*zero_rei=*/false, this->pron_type());
    }
    this->AddOrUpdate(JapaneseSemioticType::INTEGER, num_span.span, parts);
  }

  template <typename GetPronFn>
  void PopulateDigits(JapaneseSemioticType type,
                      JapaneseSemioticType non_elongated_type,
                      const NumericSpan& span, PronAndLexAccent zero,
                      GetPronFn get_pron) {
    absl::InlinedVector<PronAndLexAccent, kMaxCardinalDigits> digits;
    digits.reserve(span.digits.size());
    for (const auto digit : span.digits) {
      if (digit == 0) {
        digits.push_back(zero);
      } else {
        digits.push_back(get_pron(digit));
      }
    }
    AddOrUpdateWithOptionalTwoFiveElongation(type, non_elongated_type,
                                             span.span, std::move(digits));
  }

  absl::Status PopulateDecimal(const NumericSpan& int_span,
                               const NumericSpan& frac_span) {
    ABSL_ASSIGN_OR_RETURN(
        auto parts,
        VerbalizeDecimalFromDigits(
            int_span.digits, frac_span.digits,
            this->lattice_.slice(frac_span.decimal_quantity_start,
                                 frac_span.span.end),
            /*omit_nil_frac_part=*/false,
            /*omit_trailing_frac_part_zeroes=*/false, this->pron_type()));

    // For cases like 0.5, delete the existing ". てん" node.
    // This is to avoid duplicate prons in the lattice.
    for (const auto& node :
         this->lattice_.begin_nodes(frac_span.span.begin - 1)) {
      if (node->surface() == "." && node->subnodes.size() == 1 &&
          node->subnodes[0].pron() == kDotTenPron.pron) {
        this->MarkForDeletion(node);
      }
    }

    AddOrUpdateWithOptionalTwoFiveElongation(
        JapaneseSemioticType::DECIMAL, JapaneseSemioticType::DECIMAL_S,
        Span::Merge(int_span.span, frac_span.span), std::move(parts));
    return absl::OkStatus();
  }

  void AddOrUpdateWithOptionalTwoFiveElongation(
      JapaneseSemioticType type, JapaneseSemioticType non_elongated_type,
      Span span,
      absl::InlinedVector<PronAndLexAccent, kMaxCardinalDigits> parts) {
    this->AddOrUpdate(type, span, parts);
    if (parts.back().pron == kTwoLong.pron) {
      parts.back() = kTwoShort;
      this->AddOrUpdate(non_elongated_type, span, parts);
    } else if (parts.back().pron == kFiveLong.pron) {
      parts.back() = kFiveShort;
      this->AddOrUpdate(non_elongated_type, span, parts);
    }
  }
};

template <typename LatticeT>
void PopulateNumbers(absl::Span<const NumericSpan> numeric_spans,
                     SemioticLatticePopulator<LatticeT>* semiotic_populator) {
  return NumberPopulator<LatticeT>(semiotic_populator).Populate(numeric_spans);
}

}  // namespace mecari

#endif  // MECARI_SEMIOTIC_JAPANESE_POPULATE_NUMBERS_H_
