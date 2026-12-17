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

#include "mecari/corpus/fix_ja_sentence_accents.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "absl/log/check.h"
#include "absl/log/log.h"
#include "absl/strings/match.h"
#include "absl/strings/string_view.h"
#include "absl/types/span.h"
#include "mecari/corpus.pb.h"
#include "mecari/corpus_to_ltsv.h"
#include "mecari/detokenizer.h"
#include "mecari/japanese_moras.h"
#include "mecari/special_prons.h"

namespace mecari {

void FixOutOfBoundsAccents(AnnotatedSentence* sentence) {
  for (auto& token : *sentence->mutable_tokens()) {
    for (auto& part : *token.mutable_pron_parts()) {
      // Fix out-of-bounds accent.
      if (!part.has_accent() || part.accent().type() == 0) continue;
      const std::size_t num_moras = LengthInMora(part.pron());
      if (part.accent().type() <= num_moras) continue;
      LOG(ERROR) << "Invalid accent type " << part.accent().type()
                 << " for a pron with " << num_moras << " moras ["
                 << part.pron() << "] in sentence:\n"
                 << Detokenize(*sentence);
      part.mutable_accent()->set_type(num_moras);
    }
  }
}

namespace {

bool IsInvalidDownPitchMora(absl::string_view mora) {
  return mora == "ん" || mora == "ー" || mora == "っ";
}

struct ShiftTarget {
  // Earliest index in `parts` inspected while shifting the down-pitch left.
  std::size_t first_part_index;
  // Index in `parts` receiving the shifted down-pitch, or `std::nullopt` if no
  // valid mora precedes it within the same accent phrase.
  std::optional<std::size_t> part_index;
  // 1-based down-pitch mora position within `parts[*part_index]`, or 0 when
  // `part_index` is `std::nullopt`.
  std::uint32_t type = 0;
};

// Finds the nearest preceding valid down-pitch mora within the same accent
// phrase, starting from an invalid down-pitch at `parts[part_index]`.
ShiftTarget FindShiftedAccentTarget(
    absl::Span<Token::PronPart* const> parts, std::size_t part_index,
    absl::Span<const absl::string_view> start_moras) {
  std::size_t cur_index = part_index;
  std::uint32_t cur_type = parts[part_index]->accent().type();
  absl::Span<const absl::string_view> cur_moras = start_moras;
  std::vector<absl::string_view> prev_moras_storage;

  while (true) {
    if (cur_type > 1) {
      --cur_type;
      if (!IsInvalidDownPitchMora(cur_moras[cur_type - 1])) {
        return ShiftTarget{
            .first_part_index = cur_index,
            .part_index = cur_index,
            .type = cur_type,
        };
      }
      continue;
    }

    // Cannot shift past mora 1 of an accent phrase boundary or sentence start.
    if (parts[cur_index]->accent().begin_group() || cur_index == 0) {
      return ShiftTarget{
          .first_part_index = cur_index,
          .part_index = std::nullopt,
          .type = 0,
      };
    }

    Token::PronPart* const prev_part = parts[cur_index - 1];
    if (!prev_part->has_accent() || prev_part->accent().type() != 0) {
      return ShiftTarget{
          .first_part_index = cur_index,
          .part_index = std::nullopt,
          .type = 0,
      };
    }

    prev_moras_storage = SplitIntoMoras(prev_part->pron());
    if (prev_moras_storage.empty()) {
      return ShiftTarget{
          .first_part_index = cur_index,
          .part_index = std::nullopt,
          .type = 0,
      };
    }

    --cur_index;
    cur_moras = prev_moras_storage;
    cur_type = static_cast<std::uint32_t>(cur_moras.size());
    if (!IsInvalidDownPitchMora(cur_moras[cur_type - 1])) {
      return ShiftTarget{
          .first_part_index = cur_index,
          .part_index = cur_index,
          .type = cur_type,
      };
    }
  }
}

std::string DebugAccentsString(absl::Span<Token::PronPart* const> parts) {
  std::string result;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    if (i > 0) result += ' ';
    CHECK_OK(ToString(*parts[i], &result, kMCorpusSentenceFlags));
  }
  return result;
}

}  // namespace

void FixAccentsOnInvalidMora(AnnotatedSentence* sentence) {
  std::vector<Token::PronPart*> non_empty_parts;
  for (auto& token : *sentence->mutable_tokens()) {
    for (auto& part : *token.mutable_pron_parts()) {
      if (part.pron() != kEmptyPron) {
        non_empty_parts.push_back(&part);
      }
    }
  }

  const absl::Span<Token::PronPart* const> parts = non_empty_parts;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    Token::PronPart& part = *parts[i];
    if (!part.has_accent() || part.accent().type() == 0) continue;
    const std::vector<absl::string_view> moras = SplitIntoMoras(part.pron());
    if (part.accent().type() > moras.size()) continue;
    const absl::string_view mora = moras[part.accent().type() - 1];
    if (!IsInvalidDownPitchMora(mora)) continue;

    const ShiftTarget target = FindShiftedAccentTarget(parts, i, moras);
    const absl::Span<Token::PronPart* const> affected_parts =
        parts.subspan(target.first_part_index, i - target.first_part_index + 1);
    const std::string before = DebugAccentsString(affected_parts);
    part.mutable_accent()->set_type(0);
    if (target.part_index.has_value()) {
      parts[*target.part_index]->mutable_accent()->set_type(target.type);
    }
    const std::string after = DebugAccentsString(affected_parts);
    LOG(WARNING) << "Adjusted invalid down-pitch on " << mora << " [" << before
                 << " -> " << after << "] in sentence:\n"
                 << Detokenize(*sentence);
  }
}

// Ensures begin_group after silences and no accent on special prons.
// Also detects and fixes out-of-bounds accents types.
void FixupAccents(AnnotatedSentence* sentence) {
  Token::PronPart* prev_non_empty_part = nullptr;
  for (auto& token : *sentence->mutable_tokens()) {
    for (auto& part : *token.mutable_pron_parts()) {
      // Ensure sils and unks have no accent.
      // Ensure begin group after sil.
      if (absl::StartsWith(part.pron(), kAnySil) || part.pron() == kUnkPron) {
        part.clear_accent();
      } else if (part.has_accent() &&
                 (prev_non_empty_part == nullptr ||
                  absl::StartsWith(prev_non_empty_part->pron(), kAnySil))) {
        part.mutable_accent()->set_begin_group(true);
      }
      if (part.pron() != kEmptyPron) prev_non_empty_part = &part;
    }
  }
  FixOutOfBoundsAccents(sentence);
}

}  // namespace mecari
