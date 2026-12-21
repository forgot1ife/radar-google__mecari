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

#ifndef MECARI_TOOLS_FIXUP_CORPUS_PRONS_H_
#define MECARI_TOOLS_FIXUP_CORPUS_PRONS_H_

#include "absl/status/status.h"
#include "mecari/corpus.pb.h"

namespace mecari {

// Replaces visually similar non-hiragana characters in pronunciations with
// hiragana equivalents (e.g. ベ -> べ, ペ -> ぺ, －/― -> ー).
void FixNonHiraganaInProns(TrainingCorpus& corpus);

// Merges tokens whose pronunciation starts with a hiragana yoon or elongation
// mark into the preceding annotated token (e.g. ちゅ{ちゅ}うに{ーに} ->
// ちゅうに{ちゅーに}, ハツラツ{はつらつ}ぅ{ぅ} -> ハツラツぅ{はつらつぅ}).
absl::Status MergePronsStartingWithYoon(TrainingCorpus& corpus);

// Clears `summary` fields on all tokens across all sentences in `corpus`.
void StripSummaries(TrainingCorpus& corpus);

}  // namespace mecari

#endif  // MECARI_TOOLS_FIXUP_CORPUS_PRONS_H_
