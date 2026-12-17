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

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/algorithm/container.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/flags/flag.h"
#include "absl/log/check.h"
#include "absl/log/log.h"
#include "absl/status/status.h"
#include "absl/strings/ascii.h"
#include "absl/strings/match.h"
#include "absl/strings/string_view.h"
#include "flatbuffers/buffer.h"
#include "flatbuffers/flatbuffer_builder.h"
#include "gloop/base/init_google.h"
#include "gloop/base/sysinfo.h"
#include "gloop/thread/fiber/contrib/bounded_bundle/bounded_bundle.h"
#include "gloop/thread/fiber/fiber-options.h"
#include "gloop/thread/fiber/fiber.h"
#include "gloop/thread/fiber/init-domain.h"
#include "gloop/util/gtl/comparator.h"
#include "google/protobuf/repeated_ptr_field.h"
#include "mecari/corpus.pb.h"
#include "mecari/corpus_to_ltsv.h"
#include "mecari/counter_suffix/suffix_word_verbalizer.h"
#include "mecari/counter_suffix/suffix_word_verbalizer.lite.fbs.h"
#include "mecari/filesystem.h"
#include "mecari/importers/import.h"
#include "mecari/io.h"
#include "mecari/japanese_analyzer_populator_only.h"
#include "mecari/japanese_lattice_populator_resources.h"
#include "mecari/japanese_populator_resources_flags.h"
#include "mecari/japanese_util.h"
#include "mecari/lexicon/builder/japanese_dictionary_builder.h"
#include "mecari/lexicon/japanese_lexicon.h"
#include "mecari/lexicon/japanese_lexicon_data.lite.fbs.h"
#include "mecari/mecab_mozc/japanese_lattice_mecab.h"
#include "mecari/mecab_mozc/japanese_node_mecab.h"
#include "mecari/mecab_mozc/transition_matrix.h"
#include "mecari/mecab_mozc/transition_matrix.lite.fbs.h"
#include "mecari/mecab_mozc/transition_matrix_build_from_mecab.h"
#include "mecari/pron_type.h"
#include "mecari/semiotic/japanese_monetary_data/japanese_monetary_data.h"
#include "mecari/semiotic/japanese_monetary_data/japanese_monetary_data.lite.fbs.h"
#include "mecari/special_prons.h"
#include "mecari/text.h"
#include "mecari/util.h"
#include "subako_nlp/unicode/utf8_decode.h"
#include "subako_nlp/unicode/utf8_fold_case.h"

ABSL_FLAG(std::string, base_dictionary, "",
          "base dictionary file(s). (Unidic)");
ABSL_FLAG(std::string, mozc_dictionary_ltsv, "",
          "Path to the mozc dictionary in LTSV format with readings, "
          "pronunciations, and lexical accents.");
ABSL_FLAG(
    std::string, mozc_connection_single_column_txt, "",
    "Path to the connection_single_column.txt file with transition costs.");
ABSL_FLAG(std::string, output, "", "output mecari text dictionary file.");
ABSL_FLAG(std::string, output_corpus, "",
          "training corpus of singleton mozc dictionary entries.");
ABSL_FLAG(std::size_t, min_compound_length, 1,
          "The minimum word length to consider it as a potential compound. "
          "Entries below this length are always imported as single words.");
ABSL_FLAG(mecari::PronType, pron_type, mecari::PronType::kProns,
          "Pronunciation type: prons, readings, or tenji");

namespace mecari {
namespace {

using ::subako_nlp::UnsafeFirstUtf8CodePoint;
using ::subako_nlp::UnsafeFirstUtf8CodePointSlice;
using ::subako_nlp::UnsafeLastUtf8CodePoint;
using ::subako_nlp::Utf8StrLen;

// surface length -> token mapping.
class DictionaryLengthMap {
 public:
  void Add(int len, const Token* entry) {
    if (data_.size() < len) data_.resize(len);
    data_[len - 1].push_back(entry);
  }

  const std::vector<const Token*>& Get(int len) const { return data_[len - 1]; }

  std::size_t MaxLength() const { return data_.size(); }

 private:
  std::vector<std::vector<const Token*>> data_;
};

struct MaxLengthEntryFilter {
  bool operator()(absl::string_view surface) const {
    return surface.size() <= max_surface_len ||
           Utf8StrLen(surface).value() <= max_surface_len;
  }

  std::size_t max_surface_len;
};

// Class to make dummy analyzer from text dictionary.
// This analyzer is only used to find the aligment.
class AnalyzerBuilder {
 public:
  AnalyzerBuilder()
      : dictionary_size_(0),
        dictionary_builder_(/*populate_mecab_context_info=*/true),
        suffix_word_verbalizer_data_(
            filesystem::GetContents(
                absl::GetFlag(FLAGS_japanese_suffix_word_verbalizer_data_path),
                /*is_binary=*/true)
                .value()),
        suffix_word_verbalizer_(
            flatbuffers::GetRoot<counter_suffix::SuffixWordVerbalizerData>(
                suffix_word_verbalizer_data_.data())),
        monetary_data_buffer_(
            filesystem::GetContents(
                absl::GetFlag(FLAGS_japanese_monetary_data_path),
                /*is_binary=*/true)
                .value()),
        monetary_data_(flatbuffers::GetRoot<JapaneseMonetaryDataBuffer>(
            monetary_data_buffer_.data())) {
    CHECK_OK(suffix_word_verbalizer_.status());
  }

  JapaneseAnalyzerPopulatorOnly<JapaneseLatticeMecab> Build(
      std::size_t max_surface_len) {
    LOG(INFO) << "Building new Analyzer from " << dictionary_size_
              << " entries.";
    fbb_.Clear();
    fbb_.Finish(
        dictionary_builder_.Build(&fbb_, MaxLengthEntryFilter{max_surface_len})
            .value());
    dictionary_.emplace(HamlexJapaneseLexicon::From(
                            flatbuffers::GetRoot<HamlexJapaneseLexiconDataFb>(
                                fbb_.GetBufferPointer()))
                            .value());
    return JapaneseAnalyzerPopulatorOnly<JapaneseLatticeMecab>(
        JapaneseLatticePopulatorResources{
            .dictionary = &dictionary_.value(),
            .suffix_word_verbalizer = &suffix_word_verbalizer_,
            .monetary_data = &monetary_data_,
            .time_zone_data = nullptr,
            .japanese_transliterator = nullptr,
            .pron_type = absl::GetFlag(FLAGS_pron_type),
        });
  }

  absl::Status AddDictionaryEntry(const Token& token) {
    ++dictionary_size_;
    return dictionary_builder_.Add(token);
  }

 private:
  std::size_t dictionary_size_;
  JapaneseDictionaryBuilder dictionary_builder_;
  std::optional<HamlexJapaneseLexicon> dictionary_;
  flatbuffers::FlatBufferBuilder fbb_;

  // Analyzer resources:
  const std::string suffix_word_verbalizer_data_;
  const counter_suffix::SuffixWordVerbalizer suffix_word_verbalizer_;
  const std::string monetary_data_buffer_;
  const JapaneseMonetaryData monetary_data_;
};

class Aligner {
 public:
  struct NodeInfo {
    std::string surface;
    std::string pron;
    bool has_rid;
    bool has_semiotic_type;
    bool is_unk;
  };

  using Alignment = std::pair<const Token*, std::vector<NodeInfo>>;

  Aligner(const JapaneseAnalyzerPopulatorOnly<JapaneseLatticeMecab>& analyzer,
          const std::vector<const Token*>& entries)
      : analyzer_(analyzer), entries_(entries) {}

  // Aligner must outlive the result of this method.
  std::vector<Alignment> AlignAll() {
    std::vector<Alignment> results(entries_.size());
    {
      thread::BoundedBundle bundle(NumCPUs());
      for (std::size_t i = 0; i < entries_.size(); ++i) {
        auto& result = results[i];
        result.first = entries_[i];
        bundle.Add([this, &result]() { Align(&result); });
      }
      bundle.JoinAll();
    }
    return results;
  }

  const HamlexJapaneseLexicon& dictionary() const {
    return analyzer_.dictionary();
  }

 private:
  void Align(Alignment* alignment) {
    JapaneseLatticeMecab lattice;
    lattice.set_annotation_inserted_allowed(false);
    AnnotatedSentence sentence;
    auto* added = sentence.add_tokens();
    *added = *alignment->first;
    added->set_token_type(Token::COMPOUND);
    added->set_eos(true);
    CHECK_OK(analyzer_.PopulateNodes(sentence, &lattice));
    const auto path = analyzer_.FindBestPath(lattice);
    alignment->second.reserve(path.size());
    for (auto* node : path) alignment->second.push_back(ExtractNodeInfo(node));
  }

  NodeInfo ExtractNodeInfo(JapaneseNodeMecab* node) {
    return NodeInfo{.surface = std::string(node->surface()),
                    .pron = node->concat_pron(),
                    .has_rid = node->rid != 0,
                    .has_semiotic_type = node->has_semiotic_type(),
                    .is_unk = node->has_attribute(JapaneseNodeMecab::UNK_NODE)};
  }

  const JapaneseAnalyzerPopulatorOnly<JapaneseLatticeMecab>& analyzer_;
  const std::vector<const Token*>& entries_;
};

// Case-fold ALL CAPS and Capitalized entries.
// Mozc dictionary contains lots of regular words (not abbreviations or
// acronyms) as all-caps or capitalized.
std::optional<Token> MaybeCaseFold(const Token& entry) {
  const absl::string_view surface = entry.surface();
  if (!mecari_util::IsCaseSensitive(surface)) return std::nullopt;

  std::string folded;
  if (!subako_nlp::Utf8FoldCase(surface, folded).ok()) return std::nullopt;

  if (mecari_util::IsAllCaps(surface)) {
    Token result = entry;
    result.set_surface(std::move(folded));
    return result;
  }

  // Capitalized:
  const absl::string_view folded_0 = UnsafeFirstUtf8CodePointSlice(folded);
  const absl::string_view surface_0 = UnsafeFirstUtf8CodePointSlice(surface);
  std::string folded_surface_0;
  const bool is_capitalized =
      folded_0 != surface_0 &&
      subako_nlp::Utf8FoldCase(surface_0, folded_surface_0).ok() &&
      folded_0 == folded_surface_0 &&
      folded.substr(folded_0.size()) == surface.substr(surface_0.size());
  if (is_capitalized) {
    Token result = entry;
    result.set_surface(std::move(folded));
    return result;
  }

  return std::nullopt;
}

void TweakEntries(TextDictionary* output_dictionary) {
  absl::flat_hash_map<absl::string_view /*surface*/, std::vector<Token*>> dict;
  for (auto& token : *output_dictionary->mutable_entries()) {
    token.set_cost(std::clamp(
        static_cast<int64_t>(token.cost()),
        static_cast<int64_t>(std::numeric_limits<int16_t>::min() + 1),
        static_cast<int64_t>(std::numeric_limits<int16_t>::max())));
    dict[token.surface()].push_back(&token);
  }

  // Keep iPad/Pod/etc together.
  for (const absl::string_view surface : {"iPad", "iPod", "iOS", "iTunes"}) {
    for (auto& token : dict[surface]) token->set_cost(-32767);
  }

  const auto force_pron = [&](absl::string_view surface, absl::string_view pron,
                              int lex_accent_type, int cost) {
    for (auto& token : dict[surface]) {
      auto& first_part = *token->mutable_pron_parts(0);
      first_part.set_pron(pron);
      first_part.clear_lex_accent_type();
      first_part.add_lex_accent_type(lex_accent_type);
      token->set_cost(cost);
    }
  };

  force_pron("iPhone", "あいふぉん", 1, -32767);
  force_pron("iMac", "あいまっく", 3, -32767);
}

// Whether this entry is explicitly allowed.
// Explicitly allowed entries are always added to the dictionary,
// even if they're not in Mozc N-best or do not match other filters.
bool IsExplicitlyAllowed(absl::string_view surface, absl::string_view pron) {
  // Explicitly allowed entries
  // NB: ASCII entries have been de-capitalized by this point when loading the
  // dictionary in `NormalizeDictionarySurface`.
  static const auto* const kAllowed =
      new absl::flat_hash_set<std::pair<absl::string_view, absl::string_view>>{
          // Foreign script words:
          {"klein", "くらいん"},
          {"maker", "めーかー"},
          {"MARKETS", "まーけっつ"},
          {"penalty", "ぺなるてぃー"},
          {"pump", "ぱんぷ"},  // DA PUMP (band)
          {"reference", "れふぁれんす"},
          {"rush", "らっしゅ"},
          {"salle", "さーる"},
          {"salt", "そると"},

          // Katakana words (for better segmentation):
          {"アリマ", "ありま"},
          {"シャア", "しゃー"},
          {"シャア", "しゃあ"},

          // These words are mostly named entities:
          {"賢", "さとし"},  // 貴源治 賢
          {"匠", "しょー"},
          {"匠", "しょう"},
          {"匠真", "しょーま"},  // for better segmentation
          {"匠真", "しょうま"},
          {"匠馬", "しょーま"},
          {"匠馬", "しょうま"},
          {"直通", "なおみち"},  // 野々村 直通
          {"真珠", "まじゅ"},    // 小沢 真珠
          {"荒井", "まじゅ"},    // 荒井麻珠
          {"余田", "はぐり"},
          {"利倉", "とくら"},
          {"南平", "なんぺー"},
          {"南平", "なんぺい"},
          {"柔整", "じゅーせー"},
          {"柔整", "じゅうせい"},
          {"決斗", "けっとー"},
          {"決斗", "けっとう"},
          {"聖心", "みこころ"},
          {"船隠", "ふなかくし"},
          {"船隠", "ふながくし"},
          {"阿木", "あき"},  // e.g. 阿木 燿子
  };
  return kAllowed->contains({surface, pron});
}

// Tries to split an unalignable compound of length 4 or 5 into 2 parts:
// a known part and an unknown part.
//
// If successful, adds the unknown part to the dictionary, and adds a compound
// training example.
//
// Such compounds are common entries for person names.
bool TrySplitCompound(const Token* entry,
                      const HamlexJapaneseLexicon& dictionary,
                      AnalyzerBuilder* builder,
                      TextDictionary* output_dictionary,
                      absl::flat_hash_set<std::string>* dup_out_token,
                      TrainingCorpus* output_corpus) {
  if (entry->pron_parts_size() != 2) return false;
  if (absl::ascii_isascii(entry->surface()[0])) return false;
  Text text;
  QCHECK_OK(text.Set(entry->surface()));
  const std::size_t len = text.size();
  if (len != 4 && len != 5) return false;
  const auto try_split = [&, len, entry](std::size_t split_len) {
    Token new_entry;
    const absl::string_view prefix = text.utf8_slice(0, split_len);
    const absl::string_view suffix = text.utf8_slice(split_len, len);
    if (dictionary.Contains(prefix, entry->pron_parts(0).pron())) {
      new_entry.set_surface(suffix);
      *new_entry.add_pron_parts() = entry->pron_parts(1);
      if (!entry->reading_parts().empty())
        *new_entry.add_reading_parts() = entry->reading_parts(1);
    } else if (dictionary.Contains(suffix, entry->pron_parts(1).pron())) {
      new_entry.set_surface(prefix);
      *new_entry.add_pron_parts() = entry->pron_parts(0);
      if (!entry->reading_parts().empty())
        *new_entry.add_reading_parts() = entry->reading_parts(0);
    } else {
      return false;
    }
    if (dup_out_token->insert(import::GetTokenKey(new_entry)).second) {
      QCHECK_OK(builder->AddDictionaryEntry(new_entry));
      *output_dictionary->add_entries() = new_entry;
      LOG(INFO) << "Extracted " << new_entry.surface() << "{"
                << mecari::ToString(new_entry.pron_parts(),
                                    kMCorpusSentenceFlags)
                       .value()
                << "} from " << entry->surface() << "{"
                << mecari::ToString(entry->pron_parts(), kMCorpusSentenceFlags)
                       .value()
                << "}";
    }
    auto& token = *output_corpus->add_sentences()->add_tokens();
    token.set_surface(entry->surface());
    *token.mutable_pron_parts() = entry->pron_parts();
    token.set_token_type(Token::COMPOUND);
    token.set_summary("mozc:autosplit");
    token.set_eos(true);
    return true;
  };
  if (len == 5)
    return try_split(3) || try_split(2) || try_split(1) || try_split(4);
  // len == 4
  return try_split(2) || try_split(1) || try_split(3);
}

bool IsValidEntry(const Token& entry,
                  absl::flat_hash_set<std::string>& dup_token) {
  if (dup_token.contains(import::GetTokenKey(entry))) return false;

  const std::string concatenated_pron = import::ConcatProns(entry);
  if (IsExplicitlyAllowed(entry.surface(), concatenated_pron)) return true;

  // Mozc contains entries with invalid pronunciations. Skip them.
  if (!japanese_util::IsValidPron(concatenated_pron)) return false;

  // Mozc contains lots of foreign word compounds with spaces. Skip them.
  // if (absl::StrContains(entry.surface(), " ")) return false;

  // Mozc contains lots of noisy Kana entries that are not common words.
  if (japanese_util::IsKana(entry.surface())) return false;

  // Remove potentially noisy candidates.
  // Mozc dic has entries where surface has no "株式会社" while
  // pron has "かぶしき[がか]いしゃ".
  if ((absl::StrContains(concatenated_pron, "かぶしきがいしゃ") ||
       absl::StrContains(concatenated_pron, "かぶしきかいしゃ")) &&
      absl::StrContains(entry.surface(), "株式会社")) {
    return false;
  }

  // NB: ASCII entries have been de-capitalized by this point when loading the
  // dictionary in `NormalizeDictionarySurface`.
  static const auto* const kExcluded =
      new absl::flat_hash_set<std::pair<absl::string_view, absl::string_view>>{
          // Exclude some archaic/rare forms that would otherwise become
          // training
          // examples without context.
          {"五月五日", "さつきいつか"},
          {"三月十日", "みつきとーか"},
          {"三月十日", "みつきとおか"},
          {"十月九日", "とつきここのか"},
          {"メダル数", "めだるす"},

          // 岩美町 -- いわみちょう is the correct pronunciation
          // https://ja.wikipedia.org/wiki/%E5%B2%A9%E7%BE%8E%E7%94%BA
          {"岩美町", "いわみまち"},

          // まだまだ should always be 2 tokens, so that the correct
          // pitch accents can be assigned: ^ま!だ ^ま!だ
          {"まだまだ", "まだまだ"},

          // This is a correct pronunciation but we prefer じっぱ or じゅっぱ.
          {"十羽", "じゅーわ"},
          {"十羽", "じゅうわ"},

          // We prefer えぬえちけー
          {"NHK", "えぬえいちけー"},
          {"NHK", "えぬえっちけー"},
          {"NHKラジオ", "えぬえいちけーらじお"},

          // Not longvowelized correctly
          {"聖☆おにいさん", "せいんとおにいさん"},
          {"関ジャニ∞", "かんじゃにえいと"},

          // This is a Japanese composer's name:
          // 宮崎道 みやざきみち https://ja.wikipedia.org/wiki/宮崎道_(作曲家)
          //
          // However, without context, this can also be the name of a highway:
          // 宮崎道 みやざきどー https://ja.wikipedia.org/wiki/宮崎自動車道
          //
          // Without context, we prefer the highway name, so we exclude the
          // composer name here.
          {"宮崎道", "みやざきみち"},

          // We prefer えーぽんど
          {"英ポンド", "いぎりすぽんど"},

          // We prefer きろわっとじ over きろわっとあわー
          {"kWとkWh", "きろわっとときろわっとあわー"},

          // Prefer うぇーぶ (from UniDic) over うえーぶ
          {"WAVE", "うえーぶ"},
          {"wave", "うえーぶ"},
          {"J-WAVE", "じぇーうえーぶ"},

          // entry: Prefer えんとりー from UniDic over えんとり
          {"WAVE", "えんとり"},

          // Prefer "SSD" rather than "Solid State Drive".
          {"SSD", "そりっどすてーとどらいぶ"},

          // Prefer unabbreviated えあびーあんどびー
          {"Airbnb", "えあびー"},

          // Prefer こすとこ_0
          {"costco", "かすこ"},
          {"costco", "こすこ"},
          {"COSTCO", "こすとこ"},

          // Date pronunciations                // preferred
          {"四月八日", "しがつはちにち"},          // しがつ よーか
          {"十一月九日", "じゅーいちがつくにち"},  // じゅーいちがつ ここのか
          {"十一月九日", "じゅういちがつくにち"},

          // These are all compounds 菅原 + 町.
          // We prefer the more common すがはらちょー
          {"菅原町", "すがはらまち"},
          {"菅原町", "すがわらまち"},
          {"菅原町", "すがわらちょー"},

          // We prefer あっぷる てぃーびー
          {"AppleTV", "あっぷるてれび"},

          // Exclude some wrong or less common prons.
          {"日", "ひび"},
          {"江田駅", "こーだえき"},        // correct: えだえき
          {"近田雄一", "こんだゆーいち"},  // more common: ちかだゆーいち
          {"佐川町", "さがわまち"},        // correct: さかわちょー
          {"北栄町", "ほくえーまち"},      // correct: ほくえーちょー
          {"その人は昔",
           "こころのすてれおそのひとはむかしとうきょうのそらのしたで"},
          {"ALEX", "あれく"},
          {"alex", "あれく"},
          {"audacious", "おーでぃしゃす"},
          {"alors", "からーず"},
          {"bag", "ぶらっく"},
          {"bing", "びーいんぐ"},
          {"CASCAVEL", "かすかゔぇう"},  // correct: かすかゔぇる
          {"cascavel", "かすかゔぇう"},
          // Prefer ちゃん_1 from person_names.ltsv / Mozc over ちゃーん_1 /
          // ちゃんぐ.
          {"CHANG", "ちゃーん"},
          {"chang", "ちゃーん"},
          {"chang", "ちゃんぐ"},
          {"chole", "えこーる"},
          {"debugging", "でばっぐ"},
          {"FFFFF", "えふふぁいぶ"},
          {"files", "ふぁいる"},
          {"giant", "じゃいあんつ"},  // correct: じゃいあんと
          {"GION", "じおん"},
          {"gion", "じおん"},
          {"HAMA", "はんま"},
          {"hama", "はんま"},
          {"ITS", "あいてぃえす"},  // correct: あいてぃーえす
          {"jully", "じゅりー"},    // correct: じゅりー
          {"KLEIN", "くれーん"},
          {"klein", "くれーん"},
          {"Manuals", "まにゅある"},
          {"maker", "まーかー"},
          {"markets", "まーけっと"},
          {"modernization",
           "もだないぜーしょん"},  // もだにぜーしょん for the en-US spelling.
          {"naver", "ねーばー"},   // https://ja.wikipedia.org/wiki/naver
          {"narcissu", "なるきっそす"},
          {"PCAP", "きゃっぷ"},
          {"REFERENCE", "りふぁれんす"},
          {"reference", "りふぁれんす"},
          {"references", "りふぁれんす"},
          {"RIGHT", "りーる"},
          {"RRR", "あーる"},
          {"right", "りーる"},
          {"rush", "りらっしゅ"},
          {"salle", "さる"},
          {"SALT", "せーる"},
          {"specifications", "さいず"},
          // Prefer un-elongated とれいん_2 / とれいんず_2 from en.ltsv.
          {"TRAIN", "とれーん"},
          {"train", "とれーん"},
          {"TRAINS", "とれーんず"},
          {"trains", "とれーんず"},
          {"TTT", "てぃー"},
          {"ttt", "てぃー"},
          {"tttttan", "たん"},
          {"verbatim", "ばーべーたむ"},
          {"wechat", "うぃちゃっと"},
          {"WeChat", "うぃちゃっと"},
          {"XX", "えっくす"},
          {"yuko", "ゆーこ"},
          {"オスマン朝", "おすまんとも"},
          {"ポルトガル領インド", "または"},
          {"ハレ晴レユカイ", "はれはれれゆかい"},
          {"西11号北", "にしじっいちごーきた"},
          {"西11号北", "にしじっいちごうきた"},
          {"富士山本宮浅間大社", "ぐじさんほんぐせんげんたいしゃ"},
          {"三洋テクノソリューションズ鳥取", "さんよーでんきかぶしきかいしゃ"},
          {"三洋テクノソリューションズ鳥取", "さんようでんきかぶしきかいしゃ"},
          {"鯨偶蹄目", "くじらぐーてーもくげーぐーてーもく"},
          {"鯨偶蹄目", "くじらぐうていもくげいぐうていもく"},
          {"選挙人", "せんきょじん"},
          {"東口順昭", "ひがしぐちじゅんしょー"},
          {"東口順昭", "ひがしぐちじゅんしょう"},
          {"クルマ好き", "くるますき"},
          {"東横店", "ひがしよこてん"},
          {"空が青い", "そらがおい"},
          {"駅前通", "えきまえどー"},  // causes bad tokenization of 駅前通り
          {"駅前通", "えきまえどお"},
          {"松屋町筋", "まっちゃまちすじ"},  // correct: まつやまちすじ
          {"流水", "ながみ"},                // prefer りゅーすい from UniDic
          {"周囲", "しゆうい"},              // prefer しゅうい from UniDic
          {"周囲", "しゆーい"},              // prefer しゅーい from UniDic
          {"稲荷", "とーか"},                // prefer いなり from UniDic
          {"稲荷", "とうか"},                // prefer いなり from UniDic
          {"羽片", "はがた"},                // prefer うへん from UniDic
          {"勘平", "かんぴら"},              // prefer かんぺー from UniDic
          {"嘉平", "かびら"},                // prefer かへー from UniDic
          {"早尾", "わさじり"},              // prefer compositional はやお
          {"五大", "いつひろ"},              // prefer ごだい from UniDic
          {"牛堂", "ごどー"},                // prefer compositional ぎゅーどー
          {"牛堂", "ごどう"},                // prefer compositional ぎゅーどー
          {"正三", "しょーそー"},            // prefer しょーざん/しょーぞー
          {"正三", "しょうそう"},            // prefer しょーざん/しょーぞー
          {"重慶", "しげよし"},              // prefer じゅーけー from UniDic
          {"重慶", "たーちん"},    // Daqing misreading; prefer じゅーけー
          {"艦娘", "かんむすめ"},  // prefer かんむす from named_ent.ltsv
  };
  if (kExcluded->contains({entry.surface(), concatenated_pron})) return false;

  return true;
}

void Run() {
  const TextDictionary base_dictionary =
      io::LoadTextDictionaryFromFile(absl::GetFlag(FLAGS_base_dictionary))
          .value();

  TextDictionary mozc_dictionary =
      io::LoadTextDictionaryFromFile(absl::GetFlag(FLAGS_mozc_dictionary_ltsv))
          .value();

  if (absl::GetFlag(FLAGS_pron_type) == PronType::kProns) {
    import::ReplaceSayIuWithYuu(mozc_dictionary);
  }

  flatbuffers::FlatBufferBuilder fbb;
  flatbuffers::Offset<TransitionMatrixData> matrix_data_offset =
      BuildTransitionMatrixFromMozcConnectionSingleColumnTxt(
          absl::GetFlag(FLAGS_mozc_connection_single_column_txt), fbb)
          .value();
  const TransitionMatrix transition_matrix{
      flatbuffers::GetTemporaryPointer(fbb, matrix_data_offset)};
  QCHECK_OK(transition_matrix.status());

  const std::size_t min_compound_length =
      absl::GetFlag(FLAGS_min_compound_length);

  // We ignore mozc entries that are also present in the base dictionary and
  // have mecab attributes.
  LOG(INFO) << "Building token identity set";
  absl::flat_hash_set<std::string> dup_token;
  absl::flat_hash_set<std::string> dup_out_token;
  dup_token.reserve(base_dictionary.entries_size());
  for (const auto& entry : base_dictionary.entries()) {
    if (entry.rid() != 0) {
      std::string key = import::GetTokenKey(entry);
      dup_token.insert(key);
      dup_out_token.insert(std::move(key));
    }
  }

  const auto is_valid_as_dic = [&dup_token](const Token& entry) {
    return IsValidEntry(entry, dup_token);
  };

  DictionaryLengthMap dic_length_map;
  {
    LOG(INFO) << "Selecting from " << mozc_dictionary.entries_size()
              << " entries";
    std::vector<const Token*> valid_entries;
    {
      thread::BoundedBundle bundle(NumCPUs());
      valid_entries.reserve(mozc_dictionary.entries_size());
      for (const Token& entry : mozc_dictionary.entries()) {
        valid_entries.push_back(&entry);
        const Token** entry_ptr = &valid_entries.back();
        bundle.Add([&is_valid_as_dic, entry_ptr]() {
          if (!is_valid_as_dic(**entry_ptr)) *entry_ptr = nullptr;
        });
      }
      bundle.JoinAll();
    }
    LOG(INFO) << "Populating length => entries map";
    for (const Token* entry : valid_entries) {
      if (entry == nullptr) continue;
      dup_token.insert(import::GetTokenKey(*entry));
      dic_length_map.Add(Utf8StrLen(entry->surface()).value(), entry);
    }
  }

  LOG(INFO) << "Populating initial dictionary";
  TrainingCorpus output_corpus;
  absl::flat_hash_map<std::string, Token> output_examples_map;
  absl::flat_hash_map<std::string, int> single_token_cost_map;
  TextDictionary output_dictionary;
  AnalyzerBuilder builder;
  const std::size_t max_mozc_entry_surface_len = dic_length_map.MaxLength();
  {
    const auto entry_filter = MaxLengthEntryFilter{max_mozc_entry_surface_len};
    for (const auto& entry : base_dictionary.entries()) {
      if (entry_filter(entry.surface())) {
        CHECK_OK(builder.AddDictionaryEntry(entry));
      }
    }
  }

  const auto add_output_dictionary_entry = [&output_dictionary, &builder,
                                            &dup_out_token](
                                               const Token& entry,
                                               bool add_to_text_dictionary =
                                                   false) {
    if (!dup_out_token.insert(import::GetTokenKey(entry)).second) return;
    *output_dictionary.add_entries() = entry;
    if (add_to_text_dictionary) CHECK_OK(builder.AddDictionaryEntry(entry));

    auto case_folded = MaybeCaseFold(entry);
    if (case_folded.has_value() &&
        dup_out_token.insert(import::GetTokenKey(case_folded.value())).second) {
      if (add_to_text_dictionary) {
        CHECK_OK(builder.AddDictionaryEntry(case_folded.value()));
      }
      *output_dictionary.add_entries() = std::move(case_folded).value();
    }
  };

  // Import dic from shorter candidates in order to prevent from
  // over-importing entries. Longer words can be covered by shorter words.
  for (std::size_t surface_len = 1; surface_len <= dic_length_map.MaxLength();
       ++surface_len) {
    const auto& entries = dic_length_map.Get(surface_len);
    if (entries.empty()) continue;
    const auto analyzer = builder.Build(surface_len);
    LOG(INFO) << "Trying to import " << entries.size()
              << " entries of surface length " << surface_len;
    const int prev_size = output_dictionary.entries_size();
    Aligner aligner(analyzer, entries);
    for (const auto& [entry, path] : aligner.AlignAll()) {
      if (path.empty() ||
          (IsExplicitlyAllowed(entry->surface(), import::ConcatProns(*entry)) &&
           path[0].has_rid)) {
        // Special handling for person names: Try to split them
        if (TrySplitCompound(entry, aligner.dictionary(), &builder,
                             &output_dictionary, &dup_out_token,
                             &output_corpus))
          continue;

        // No alignment => add to dictionary
        add_output_dictionary_entry(*entry, /*add_to_text_dictionary=*/true);
      } else if (path.size() == 1 || surface_len < min_compound_length) {
        // Record the lowest-cost single token surface, so that
        // we can skip compound examples with higher cost.
        if (const auto it = single_token_cost_map.find(entry->surface());
            it == single_token_cost_map.end() ||
            it->second > transition_matrix.GetStandaloneEntryCost(*entry)) {
          single_token_cost_map[entry->surface()] =
              transition_matrix.GetStandaloneEntryCost(*entry);
        }
        if (path[0].has_rid) continue;

        // Matched a node that does not have mecab attributes.
        // We either skip it or add a dictionary entry.

        // Skip Japanese semiotics (numbers etc).
        if (path[0].has_semiotic_type) continue;

        // We do not skip foreign words as there could be multiple prons for a
        // foreign word, where not all prons can be generated by G2P and LSEQ.
        //
        // Surfaces that only have prons that can be generated will be pruned at
        // training time.

        // A dictionary entry with the same pron is also present in the Mozc
        // dictionary. Log it and add to the output dictionary.
        //
        // We skip logging for non-dictionary nodes, including G2P and
        // LSEQ-generated nodes.
        if (!path[0].is_unk) {
          LOG(INFO) << "Entry aligns but has mecab attributes: "
                    << entry->surface();
        }

        // Add an entry with mecab attributes to the output dictionary
        // for better importer segmentation.
        add_output_dictionary_entry(*entry, /*add_to_text_dictionary=*/false);
      } else if (path.size() > 1 && surface_len >= min_compound_length) {
        // Aligned path longer than 1 node => add training example
        const auto it = output_examples_map.find(entry->surface());
        // Pick the example with the lowest cost.
        if (it != output_examples_map.end() &&
            transition_matrix.GetStandaloneEntryCost(it->second) <
                transition_matrix.GetStandaloneEntryCost(*entry)) {
          continue;
        }

        Token token;
        token.set_cost(entry->cost());
        token.set_lid(entry->lid());
        token.set_rid(entry->rid());
        token.set_surface(entry->surface());
        google::protobuf::RepeatedPtrField<Token::PronPart>& pron_parts =
            *token.mutable_pron_parts();
        pron_parts.Reserve(path.size());
        for (size_t i = 0; i < path.size(); ++i) {
          const Aligner::NodeInfo& node = path[i];
          // Mozc dictionary contains entries for road names,
          // such as "雨粉・新旭川通", without a pause on the interpunct.
          // In TTS, we want the pause:
          if (node.surface == "・" && node.pron == kEmptyPron && i > 0 &&
              japanese_util::IsKanji(
                  UnsafeLastUtf8CodePoint(path[i - 1].surface)) &&
              i + 1 < path.size() &&
              japanese_util::IsKanji(
                  UnsafeFirstUtf8CodePoint(path[i + 1].surface))) {
            token.add_pron_parts()->set_pron("sil-s");
          } else {
            token.add_pron_parts()->set_pron(node.pron);
          }
        }
        token.set_token_type(Token::COMPOUND);
        token.set_summary("mozc");
        token.set_eos(true);
        output_examples_map[entry->surface()] = std::move(token);
      }
    }
    std::vector<Token> example_tokens;
    example_tokens.reserve(output_examples_map.size());
    for (auto& [surface, token] : output_examples_map) {
      if (const auto it = single_token_cost_map.find(surface);
          it != single_token_cost_map.end() &&
          it->second < transition_matrix.GetStandaloneEntryCost(token)) {
        continue;
      }
      token.clear_cost();
      token.clear_lid();
      token.clear_rid();
      example_tokens.push_back(std::move(token));
    }
    output_examples_map.clear();
    single_token_cost_map.clear();
    absl::c_sort(example_tokens, gtl::OrderBy(&Token::surface));
    for (Token& token : example_tokens) {
      *output_corpus.add_sentences()->add_tokens() = std::move(token);
    }

    LOG(INFO) << output_dictionary.entries_size() - prev_size
              << " entries are imported from " << entries.size() << " entries.";
  }

  TweakEntries(&output_dictionary);

  CHECK_OK(io::SaveTextDictionaryAsLTSV(absl::GetFlag(FLAGS_output),
                                        output_dictionary));
  CHECK_OK(io::SaveTrainingCorpusAsLTSV(absl::GetFlag(FLAGS_output_corpus),
                                        output_corpus));

  LOG(INFO) << "Produced a dictionary with " << output_dictionary.entries_size()
            << " entries and a training corpus with "
            << output_corpus.sentences_size() << " examples.";
}
}  // namespace
}  // namespace mecari

int main(int argc, char* argv[]) {
  InitGoogle(argv[0], &argc, &argv, true);
  thread::TreeOptions tree_options;
  tree_options.set_max_cpu_slots(thread::DefaultDomain()->max_concurrency());
  thread::NewTree(tree_options, [] { mecari::Run(); })->Join();
  return 0;
}
