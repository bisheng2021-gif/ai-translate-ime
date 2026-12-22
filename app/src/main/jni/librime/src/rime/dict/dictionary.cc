//
// Copyright RIME Developers
// Distributed under the BSD License
//
// 2011-07-05 GONG Chen <chen.sst@gmail.com>
//
#include <filesystem>
#include <algorithm>
#include <rime/algo/syllabifier.h>
#include <rime/common.h>
#include <t9_lookup_trace.h>
#include <rime/dict/dictionary.h>
#include <rime/resource.h>
#include <rime/schema.h>
#include <rime/service.h>
#include <rime/ticket.h>
#include <utility>

namespace rime {

namespace dictionary {

struct Chunk {
  Table* table = nullptr;
  Code code;
  const table::Entry* entries = nullptr;
  size_t size = 0;
  size_t cursor = 0;
  string remaining_code;  // for predictive queries
  size_t matching_code_size = 0;
  double credibility = 0.0;
  double quality_len = 0.0;

  Chunk() = default;
  Chunk(Table* t,
        const Code& c,
        const table::Entry* e,
        size_t m,
        double cr = 0.0,
        double q = 0.0)
      : table(t),
        code(c),
        entries(e),
        size(1),
        cursor(0),
        matching_code_size(m),
        credibility(cr),
        quality_len(q) {}
  Chunk(Table* t, const TableAccessor& a, double cr = 0.0, double q = 0.0)
      : Chunk(t, a, string(), cr, q) {}
  Chunk(Table* t,
        const TableAccessor& a,
        const string& r,
        double cr = 0.0,
        double q = 0.0)
      : table(t),
        code(a.index_code()),
        entries(a.entry()),
        size(a.remaining()),
        cursor(0),
        remaining_code(r),
        matching_code_size(a.matching_code_size()),
        credibility(cr),
        quality_len(q) {}

  // CyIME: takes the accessor's code instead of copying it; for accessors whose results are not read again.
  Chunk(Table* t, TableAccessor&& a, double cr, double q)
      : table(t),
        entries(a.entry()),
        size(a.remaining()),
        cursor(0),
        matching_code_size(a.matching_code_size()),
        credibility(cr),
        quality_len(q) {
    code = a.TakeIndexCode();
  }

  bool is_exact_match() const { return matching_code_size == code.size(); }

  bool is_predictive_match() const { return matching_code_size < code.size(); }
};

// The order key of a chunk's head entry, as compare_chunk_by_head_element reads it: rank is
// kExhausted for a spent chunk, else (not exact) * 2^31 + remaining code length; ties go to the
// higher score (credibility + weight, the same sum the comparison computes).
struct HeadKey {
  static constexpr uint64_t kExhausted = ~uint64_t(0);
  uint64_t rank = kExhausted;
  double score = 0.0;
};

struct QueryResult {
  vector<Chunk> chunks;
  // Head keys in chunk order for DictEntryIterator::Sort; empty when not in use. Every reordering
  // of chunks moves the keys along or clears them, and every cursor move reads its key again.
  vector<HeadKey> keys;
};

bool compare_chunk_by_head_element(const Chunk& a, const Chunk& b) {
  if (!a.entries || a.cursor >= a.size)
    return false;
  if (!b.entries || b.cursor >= b.size)
    return true;
  if (a.is_exact_match() != b.is_exact_match())
    return a.is_exact_match() > b.is_exact_match();
  if (a.remaining_code.length() != b.remaining_code.length())
    return a.remaining_code.length() < b.remaining_code.length();
  return a.credibility + a.entries[a.cursor].weight >
         b.credibility + b.entries[b.cursor].weight;  // by weight desc
}

inline HeadKey head_key(const Chunk& c) {
  HeadKey k;
  if (!c.entries || c.cursor >= c.size)
    return k;
  k.rank = (c.is_exact_match() ? 0 : uint64_t(1) << 31) +
           std::min<uint64_t>(c.remaining_code.length(), (uint64_t(1) << 31) - 1);
  k.score = c.credibility + c.entries[c.cursor].weight;
  return k;
}

// Same result as compare_chunk_by_head_element on the chunks the keys were read from.
inline bool head_key_before(const HeadKey& a, const HeadKey& b) {
  if (a.rank != b.rank)
    return a.rank < b.rank;
  return a.rank != HeadKey::kExhausted && a.score > b.score;
}

struct CodeMatch {
  bool success;
  size_t depth;
  size_t end_pos;
  // Spelling credit of the matched syllables beyond the 3-syllable index;
  // accumulated only when the caller asks for it (credit_extra_spelling).
  double quality_len = 0.0;
  double credibility = 0.0;
  // Whether the match reads a corrected syllable (SpellingProperties::is_correction).
  bool corrected = false;
};

CodeMatch match_extra_code(const table::Code* extra_code,
                           size_t depth,
                           const SyllableGraph& syll_graph,
                           size_t current_pos,
                           bool predict_word,
                           bool credit_extra_spelling,
                           int corrections_left = -1) {
  T9ObserveExtra(current_pos);
  T9_WORK_COUNT(dict_extra_code_steps); const CodeMatch kFailed{false, 0, 0};
  if (!extra_code || depth >= extra_code->size)
    return {true, depth, current_pos};
  if (current_pos >= syll_graph.interpreted_length) {
    if (predict_word)
      return {true, depth, syll_graph.interpreted_length};
    else
      return kFailed;
  }
  auto index = syll_graph.indices.find(current_pos);
  if (index == syll_graph.indices.end())
    return kFailed;
  SyllableId current_syll_id = extra_code->at[depth];
  auto spellings = index->second.find(current_syll_id);
  if (spellings == index->second.end())
    return kFailed;
  CodeMatch best_match = kFailed;
  for (const SpellingProperties* props : spellings->second) {
    if (props->is_correction && corrections_left == 0)
      continue;
    CodeMatch match = match_extra_code(extra_code, depth + 1, syll_graph,
                                       props->end_pos, predict_word,
                                       credit_extra_spelling,
                                       props->is_correction && corrections_left > 0 ? corrections_left - 1
                                                                                    : corrections_left);
    if (!match.success)
      continue;
    match.corrected = match.corrected || props->is_correction;
    if (!credit_extra_spelling) {
      if (match.end_pos > best_match.end_pos)
        best_match = match;
      continue;
    }
    // Credit a typed syllable as Table::Query credits the indexed ones: a
    // full spelling adds its length, abbreviation/fuzzy/completion add none.
    // Predicted (untyped) syllables return above and add nothing.
    if (props->type == kNormalSpelling)
      match.quality_len += static_cast<double>(props->end_pos - current_pos);
    match.credibility += props->credibility;
    if (!best_match.success || match.end_pos > best_match.end_pos ||
        (match.end_pos == best_match.end_pos &&
         (match.quality_len > best_match.quality_len ||
          (match.quality_len == best_match.quality_len &&
           match.credibility > best_match.credibility))))
      best_match = match;
  }
  return best_match;
}

// The ends a long word's syllables past the index reach: the farthest, and when that one reads a corrected syllable,
// also the farthest typed one. Only the farthest was kept, so with 九键打字时纠错 on a word typed exactly (我发不了 over
// 9632285426) moved onto a longer corrected reading of its last syllable (54266) and was lost where it was typed.
// The corrected syllables of the whole word stay within SyllableGraph::cyime_max_word_corrections (最好的自己 read
// 好测 and 一次 each through a slip, and came before 最好测一次 typed exactly).
template <class Add>
void match_extra_code_ends(const TableAccessor& accessor,
                           const SyllableGraph& syll_graph,
                           size_t current_pos,
                           bool predict_word,
                           bool credit_extra_spelling,
                           Add add) {
  const int max = syll_graph.cyime_max_word_corrections;
  const int left = max < 0 ? -1 : std::max(0, max - accessor.corrections());
  const CodeMatch match = match_extra_code(accessor.extra_code(), 0, syll_graph, current_pos, predict_word,
                                           credit_extra_spelling, left);
  if (!match.success) return;  // a typed path would have been found too: it reads no corrected syllable
  add(match);
  if (match.corrected) {
    const CodeMatch typed = match_extra_code(accessor.extra_code(), 0, syll_graph, current_pos, predict_word,
                                             credit_extra_spelling, 0);
    if (typed.success && typed.end_pos != match.end_pos) add(typed);
  }
}

}  // namespace dictionary

DictEntryIterator::DictEntryIterator()
    : query_result_(New<dictionary::QueryResult>()) {}

void DictEntryIterator::AddChunk(dictionary::Chunk&& chunk) { T9_WORK_COUNT(dict_chunks); T9_WORK_ADD(dict_chunk_entries, chunk.size);
  query_result_->keys.clear();
  query_result_->chunks.push_back(std::move(chunk));
  entry_count_ += chunk.size;
}

void DictEntryIterator::Sort() {
  auto& chunks = query_result_->chunks;
  // partial-sort remaining chunks, move best match to chunk_index_
  if (!preferred_) {
    // std::partial_sort(first, first + 1, last) walks first + 1 .. last once and swaps an element
    // with *first whenever it comes strictly before it. Large results (nine-key decoding: hundreds
    // of chunks, one sort per entry taken) do the same walk over cached head keys instead of
    // calling the comparison on the chunks, so the swaps and the resulting order are unchanged.
    auto& keys = query_result_->keys;
    const size_t n = chunks.size();
    if (chunk_index_ >= n)
      return;
    if (keys.empty() && n - chunk_index_ <= 16) {
      std::partial_sort(chunks.begin() + chunk_index_,
                        chunks.begin() + chunk_index_ + 1, chunks.end(),
                        dictionary::compare_chunk_by_head_element);
      return;
    }
    if (keys.size() != n) {
      keys.resize(n);
      for (size_t i = 0; i < n; ++i)
        keys[i] = dictionary::head_key(chunks[i]);
    }
    auto* key = keys.data();
    auto* chunk = chunks.data();
    for (size_t i = chunk_index_ + 1; i < n; ++i) {
      if (dictionary::head_key_before(key[i], key[chunk_index_])) {
        std::swap(chunk[chunk_index_], chunk[i]);
        std::swap(key[chunk_index_], key[i]);
      }
    }
    return;
  }
  query_result_->keys.clear();
  std::partial_sort(chunks.begin() + chunk_index_,
                    chunks.begin() + chunk_index_ + 1, chunks.end(),
                    [this](const dictionary::Chunk& a, const dictionary::Chunk& b) {
                      if (a.entries && a.cursor < a.size && b.entries && b.cursor < b.size &&
                          a.is_exact_match() && b.is_exact_match()) {
                        const bool x = preferred_(a.code), y = preferred_(b.code);
                        if (x != y)
                          return x;
                      }
                      return dictionary::compare_chunk_by_head_element(a, b);
                    });
}

bool DictEntryIterator::PreferCodes(function<bool(const Code& code)> preferred) {
  const auto& chunks = query_result_->chunks;
  const bool any = std::any_of(chunks.begin() + chunk_index_, chunks.end(),
      [&](const dictionary::Chunk& c) {
        return c.entries && c.cursor < c.size && c.is_exact_match() && preferred(c.code);
      });
  if (!any || exhausted())
    return any;
  preferred_ = std::move(preferred);
  Sort();
  entry_.reset();
  while (filter_ && !exhausted() && !filter_(Peek())) {
    entry_.reset();
    FindNextEntry();
  }
  return true;
}

void DictEntryIterator::AddFilter(DictEntryFilter filter) {
  DictEntryFilterBinder::AddFilter(filter);
  // the introduced filter could invalidate the current or even all the
  // remaining entries
  while (!exhausted() && !filter_(Peek())) {
    entry_.reset();
    FindNextEntry();
  }
}

an<DictEntry> DictEntryIterator::Peek() {
  if (!entry_ && !exhausted()) {
    // get next entry from current chunk
    const auto& chunk = query_result_->chunks[chunk_index_];
    const auto& e = chunk.entries[chunk.cursor];
    DLOG(INFO) << "creating temporary dict entry '"
               << chunk.table->GetEntryText(e) << "'.";
    entry_ = New<DictEntry>();
    entry_->code = chunk.code;
    entry_->text = chunk.table->GetEntryText(e);
    const double kS = 18.420680743952367;  // log(1e8)
    entry_->weight = e.weight - kS + chunk.credibility;
    entry_->quality_len = chunk.quality_len;
    if (!chunk.remaining_code.empty()) {
      entry_->comment = "~" + chunk.remaining_code;
      entry_->remaining_code_length = chunk.remaining_code.length();
    }
    if (chunk.is_predictive_match()) {
      entry_->matching_code_size = chunk.matching_code_size;
    }
  }
  return entry_;
}

an<DictEntry> DictEntryIterator::PeekCode(const function<bool(const Code& code)>& wanted) const {
  const dictionary::Chunk* best = nullptr;
  double best_weight = 0;
  const auto& chunks = query_result_->chunks;
  for (size_t i = chunk_index_; i < chunks.size(); ++i) {
    const auto& c = chunks[i];
    if (!c.entries || c.cursor >= c.size || !c.is_exact_match() || !wanted(c.code))
      continue;
    const double weight = c.entries[c.cursor].weight + c.credibility;
    if (!best || weight > best_weight) {
      best = &c;
      best_weight = weight;
    }
  }
  if (!best)
    return nullptr;
  const auto& e = best->entries[best->cursor];
  auto entry = New<DictEntry>();
  entry->code = best->code;
  entry->text = best->table->GetEntryText(e);
  const double kS = 18.420680743952367;  // log(1e8)
  entry->weight = e.weight - kS + best->credibility;
  entry->quality_len = best->quality_len;
  return entry;
}

bool DictEntryIterator::FindNextEntry() {
  if (exhausted()) {
    return false;
  }
  auto& chunk = query_result_->chunks[chunk_index_];
  ++chunk.cursor;
  if (chunk_index_ < query_result_->keys.size())
    query_result_->keys[chunk_index_] = dictionary::head_key(chunk);
  if (chunk.cursor >= chunk.size) {
    ++chunk_index_;
  }
  if (exhausted()) {
    return false;
  }
  // reorder chunks to move the one with the best entry to head
  Sort();
  return true;
}

bool DictEntryIterator::Next() {
  do {
    entry_.reset();
    if (!FindNextEntry()) {
      return false;
    }
  } while (filter_ && !filter_(Peek()));
  return true;
}

// Note: does not apply filters
bool DictEntryIterator::Skip(size_t num_entries) {
  while (num_entries > 0) {
    if (exhausted())
      return false;
    auto& chunk = query_result_->chunks[chunk_index_];
    if (chunk.cursor + num_entries < chunk.size) {
      chunk.cursor += num_entries;
      if (chunk_index_ < query_result_->keys.size())
        query_result_->keys[chunk_index_] = dictionary::head_key(chunk);
      return true;
    }
    num_entries -= (chunk.size - chunk.cursor);
    ++chunk_index_;
  }
  return true;
}

bool DictEntryIterator::exhausted() const {
  return chunk_index_ >= query_result_->chunks.size();
}

// Dictionary members

Dictionary::Dictionary(string name,
                       vector<string> packs,
                       vector<of<Table>> tables,
                       an<Prism> prism)
    : name_(name),
      packs_(std::move(packs)),
      tables_(std::move(tables)),
      prism_(std::move(prism)) {}

Dictionary::~Dictionary() {
  // should not close shared table and prism objects
}

static void lookup_table(Table* table,
                         DictEntryCollector* collector,
                         const SyllableGraph& syllable_graph,
                         size_t start_pos,
                         bool predict_word,
                         double initial_credibility,
                         size_t min_end_pos = 0,
                         bool complete_short_prefix = false,
                         bool credit_extra_spelling = false) {
  TableQueryResult result;
  if (!table->Query(syllable_graph, start_pos, &result, min_end_pos, complete_short_prefix)) {
    return;
  }
  // copy result
  for (auto& v : result) {
    size_t end_pos = v.first;
    for (TableAccessor& a : v.second) {
      double cr = initial_credibility + a.credibility();
      double q = a.quality_len();
      if (a.extra_code()) {
        do {
          dictionary::match_extra_code_ends(
              a, syllable_graph, end_pos, predict_word, credit_extra_spelling,
              [&](const dictionary::CodeMatch& match) {
                if (min_end_pos != 0 && match.end_pos < min_end_pos)
                  return;
                size_t matching_code_size = a.index_code().size() + match.depth;
                (*collector)[match.end_pos].AddChunk(
                    {table, a.code(), a.entry(), matching_code_size,
                     cr + match.credibility, q + match.quality_len});
              });
        } while (a.Next());
      } else {
        (*collector)[end_pos].AddChunk(dictionary::Chunk(table, std::move(a), cr, q));
      }
    }
  }
}

static void collect_chunks(DictEntryCollector* collector,
                           Table* table,
                           TableQueryResult& result,
                           const SyllableGraph& syllable_graph,
                           bool predict_word,
                           double initial_credibility,
                           size_t min_end_pos,
                           bool credit_extra_spelling,
                           size_t skip_end = 0) {
  for (auto& v : result) {
    size_t end_pos = v.first;
    for (TableAccessor& a : v.second) {
      double cr = initial_credibility + a.credibility();
      double q = a.quality_len();
      if (a.extra_code()) {
        do {
          dictionary::match_extra_code_ends(
              a, syllable_graph, end_pos, predict_word, credit_extra_spelling,
              [&](const dictionary::CodeMatch& match) {
                if (min_end_pos != 0 && match.end_pos < min_end_pos)
                  return;
                if (match.end_pos <= skip_end)
                  return;
                size_t matching_code_size = a.index_code().size() + match.depth;
                (*collector)[match.end_pos].AddChunk(
                    {table, a.code(), a.entry(), matching_code_size,
                     cr + match.credibility, q + match.quality_len});
              });
        } while (a.Next());
      } else if (end_pos > skip_end) {
        // `result` is the caller's own and is dropped after this.
        (*collector)[end_pos].AddChunk(dictionary::Chunk(table, std::move(a), cr, q));
      }
    }
  }
}

static void sort_and_filter(DictEntryCollector* collector,
                            const hash_set<string>* blacklist) {
  for (auto& v : *collector) {
    v.second.Sort();
    if (blacklist && !blacklist->empty()) {
      v.second.AddFilter([blacklist](an<DictEntry> entry) {
        return entry && !blacklist->count(entry->text);
      });
    }
  }
}

an<DictEntryCollector> Dictionary::Lookup(const SyllableGraph& syllable_graph,
                                          size_t start_pos,
                                          const hash_set<string>* blacklist,
                                          bool predict_word,
                                          double initial_credibility,
                                          size_t min_end_pos,
                                          bool complete_short_prefix,
                                          bool credit_extra_spelling) {
  if (!loaded())
    return nullptr;
  auto collector = New<DictEntryCollector>(); T9_WORK_COUNT(dict_lookup_calls);
  for (const auto& table : tables_) {
    if (!table->IsOpen())
      continue;
    T9_WORK_COUNT(dict_table_queries); lookup_table(table.get(), collector.get(), syllable_graph, start_pos,
                 predict_word, initial_credibility, min_end_pos, complete_short_prefix,
                 credit_extra_spelling);
  }
  if (collector->empty())
    return nullptr;
  // for each group of equal code length, sort it and filter words
  sort_and_filter(collector.get(), blacklist);
  return collector;
}

map<int, an<DictEntryCollector>> Dictionary::LookupAll(
    const SyllableGraph& syllable_graph,
    const vector<size_t>& start_positions,
    const hash_set<string>* blacklist,
    bool predict_word,
    size_t min_end_pos,
    size_t sentence_beam_width,
    bool credit_extra_spelling,
    size_t skip_end) {
  map<int, an<DictEntryCollector>> result;
  if (!loaded() || start_positions.empty())
    return result;
  // T9 增量（min_end_pos > 0）：新桶只可能由「索引 3 层可达范围」内的
  // start 产生——3 层每层的边跨度 ≤ 图中观测到的最大跨度。
  // 据此把 start 窗口和 advance 下限压到新桶附近，避免全图遍历。
  size_t min_start_pos = 0;
  vector<size_t> starts = start_positions; T9_WORK_COUNT(dict_lookup_all_calls); T9_WORK_ADD(dict_lookup_all_starts, start_positions.size());
  if (min_end_pos != 0) {
    size_t max_span = 0;
    for (const auto& x : syllable_graph.edges) {
      for (const auto& y : x.second) {
        if (y.first > x.first && y.first - x.first > max_span)
          max_span = y.first - x.first;
      }
    }
    const size_t kReach = max_span * Code::kIndexCodeMaxLength;
    min_start_pos = min_end_pos > kReach ? min_end_pos - kReach : 0;
    if (min_start_pos != 0) {
      starts.erase(std::remove_if(starts.begin(), starts.end(),
                                  [&](size_t s) {
                                    return s < min_start_pos;
                                  }),
                   starts.end());
    }
  }
  if (starts.empty())
    return result;
  // 每表一次多源 BFS（共享音节树遍历），chunk 归属需要表指针，按表收集
  for (const auto& table : tables_) {
    if (!table->IsOpen())
      continue;
    map<int, TableQueryResult> per_start;
    T9_WORK_COUNT(dict_table_queries); if (!table->QueryMulti(syllable_graph, starts, &per_start, min_end_pos,
                           min_start_pos, false, sentence_beam_width, skip_end))
      continue;
    for (auto& sv : per_start) {
      auto& collector = result[sv.first]; T9_WORK_COUNT(dict_buckets);
      if (!collector)
        collector = New<DictEntryCollector>();
      T9OriginScope origin(sv.first);
      collect_chunks(collector.get(), table.get(), sv.second, syllable_graph,
                     predict_word, 0.0, min_end_pos, credit_extra_spelling, skip_end);
    }
  }
  for (auto it = result.begin(); it != result.end();) {
    if (it->second->empty()) {
      it = result.erase(it);
      continue;
    }
    sort_and_filter(it->second.get(), blacklist);
    ++it;
  }
  return result;
}

size_t Dictionary::LookupWords(DictEntryIterator* result,
                               const string& str_code,
                               bool predictive,
                               size_t expand_search_limit,
                               const hash_set<string>* blacklist) {
  DLOG(INFO) << "lookup: " << str_code;
  if (!loaded())
    return 0;
  vector<Prism::Match> keys;
  if (predictive) {
    prism_->ExpandSearch(str_code, &keys, expand_search_limit);
  } else {
    Prism::Match match{0, 0};
    if (prism_->GetValue(str_code, &match.value)) {
      keys.push_back(match);
    }
  }
  DLOG(INFO) << "found " << keys.size() << " matching keys thru the prism.";
  size_t code_length(str_code.length());
  for (auto& match : keys) {
    SpellingAccessor accessor(prism_->QuerySpelling(match.value));
    while (!accessor.exhausted()) {
      SyllableId syllable_id = accessor.syllable_id();
      SpellingType type = accessor.properties().type;
      accessor.Next();
      if (type > kNormalSpelling)
        continue;
      string remaining_code;
      if (match.length > code_length) {
        string syllable = primary_table()->GetSyllableById(syllable_id);
        if (syllable.length() > code_length)
          remaining_code = syllable.substr(code_length);
      }
      for (const auto& table : tables_) {
        if (!table->IsOpen())
          continue;
        TableAccessor a = table->QueryWords(syllable_id);
        if (!a.exhausted()) {
          DLOG(INFO) << "remaining code: " << remaining_code;
          result->AddChunk({table.get(), a, remaining_code});
        }
      }
    }
  }
  if (blacklist && !blacklist->empty()) {
    result->AddFilter([blacklist](an<DictEntry> entry) {
      return entry && !blacklist->count(entry->text);
    });
  }
  return keys.size();
}

bool Dictionary::Decode(const Code& code, vector<string>* result) {
  if (!result || tables_.empty())
    return false;
  result->clear();
  for (SyllableId c : code) {
    string s = primary_table()->GetSyllableById(c);
    if (s.empty())
      return false;
    result->push_back(s);
  }
  return true;
}

bool Dictionary::Exists() const {
  return std::filesystem::exists(prism_->file_path()) && !tables_.empty() &&
         std::filesystem::exists(tables_[0]->file_path());
}

bool Dictionary::Remove() {
  if (loaded())
    return false;
  prism_->Remove();
  for (const auto& table : tables_) {
    table->Remove();
  }
  return true;
}

bool Dictionary::Load() {
  LOG(INFO) << "loading dictionary '" << name_ << "'.";
  if (tables_.empty()) {
    LOG(ERROR) << "Cannot load dictionary '" << name_
               << "'; it contains no tables.";
    return false;
  }
  auto& primary_table = tables_[0];
  if (!primary_table || (!primary_table->IsOpen() && !primary_table->Load())) {
    LOG(ERROR) << "Error loading table for dictionary '" << name_ << "'.";
    return false;
  }
  if (!prism_ || (!prism_->IsOpen() && !prism_->Load())) {
    LOG(ERROR) << "Error loading prism for dictionary '" << name_ << "'.";
    return false;
  }
  // packs are optional
  for (int i = 1; i < tables_.size(); ++i) {
    const auto& table = tables_[i];
    if (!table->IsOpen() && table->Exists() && table->Load()) {
      LOG(INFO) << "loaded pack: " << packs_[i - 1];
    }
  }
  return true;
}

bool Dictionary::loaded() const {
  return !tables_.empty() && tables_[0]->IsOpen() && prism_ && prism_->IsOpen();
}

// DictionaryComponent members

static const ResourceType kPrismResourceType = {"prism", "", ".prism.bin"};

static const ResourceType kTableResourceType = {"table", "", ".table.bin"};

DictionaryComponent::DictionaryComponent()
    : prism_resource_resolver_(
          Service::instance().CreateDeployedResourceResolver(
              kPrismResourceType)),
      table_resource_resolver_(
          Service::instance().CreateDeployedResourceResolver(
              kTableResourceType)) {}

DictionaryComponent::~DictionaryComponent() {}

Dictionary* DictionaryComponent::Create(const Ticket& ticket) {
  if (!ticket.schema)
    return nullptr;
  Config* config = ticket.schema->config();
  string dict_name;
  if (!config->GetString(ticket.name_space + "/dictionary", &dict_name)) {
    LOG(ERROR) << ticket.name_space << "/dictionary not specified in schema '"
               << ticket.schema->schema_id() << "'.";
    return nullptr;
  }
  if (dict_name.empty()) {
    return nullptr;  // not requiring static dictionary
  }
  string prism_name;
  if (!config->GetString(ticket.name_space + "/prism", &prism_name)) {
    prism_name = dict_name;
  }
  vector<string> packs;
  if (auto pack_list = config->GetList(ticket.name_space + "/packs")) {
    for (const auto& item : *pack_list) {
      if (auto value = As<ConfigValue>(item)) {
        packs.push_back(value->str());
      }
    }
  }
  return Create(std::move(dict_name), std::move(prism_name), std::move(packs));
}

Dictionary* DictionaryComponent::Create(string dict_name,
                                        string prism_name,
                                        vector<string> packs) {
  // obtain prism and primary table objects
  auto primary_table = table_map_[dict_name].lock();
  if (!primary_table) {
    auto file_path = table_resource_resolver_->ResolvePath(dict_name);
    table_map_[dict_name] = primary_table = New<Table>(file_path);
  }
  auto prism = prism_map_[prism_name].lock();
  if (!prism) {
    auto file_path = prism_resource_resolver_->ResolvePath(prism_name);
    prism_map_[prism_name] = prism = New<Prism>(file_path);
  }
  vector<of<Table>> tables = {std::move(primary_table)};
  for (const auto& pack : packs) {
    auto table = table_map_[pack].lock();
    if (!table) {
      auto file_path = table_resource_resolver_->ResolvePath(pack);
      table_map_[pack] = table = New<Table>(file_path);
    }
    tables.push_back(std::move(table));
  }
  return new Dictionary(std::move(dict_name), std::move(packs),
                        std::move(tables), std::move(prism));
}

}  // namespace rime
