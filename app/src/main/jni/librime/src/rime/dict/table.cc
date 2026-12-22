//
// Copyright RIME Developers
// Distributed under the BSD License
//
// 2011-07-02 GONG Chen <chen.sst@gmail.com>
//
#include <cfloat>
#include <cstring>
#include <algorithm>
#include <queue>
#include <tuple>
#include <utility>
#include <rime/common.h>
#include <t9_lookup_trace.h>
#include <rime/algo/syllabifier.h>
#include <rime/dict/table.h>

namespace rime {

const char kTableFormatLatest[] = "Rime::Table/4.0";
const int kTableFormatLowestCompatible = 4.0;

const char kTableFormatPrefix[] = "Rime::Table/";
const size_t kTableFormatPrefixLen = sizeof(kTableFormatPrefix) - 1;

TableAccessor::TableAccessor(const Code& index_code,
                             const List<table::Entry>* list,
                             double credibility,
                             double quality_len)
    : index_code_(index_code),
      entries_(list->at.get()),
      size_(list->size),
      credibility_(credibility),
      quality_len_(quality_len) {}

TableAccessor::TableAccessor(const Code& index_code,
                             const Array<table::Entry>* array,
                             double credibility,
                             double quality_len)
    : index_code_(index_code),
      entries_(array->at),
      size_(array->size),
      credibility_(credibility),
      quality_len_(quality_len) {}

TableAccessor::TableAccessor(const Code& index_code,
                             const table::TailIndex* code_map,
                             double credibility,
                             double quality_len)
    : index_code_(index_code),
      long_entries_(code_map->at),
      size_(code_map->size),
      credibility_(credibility),
      quality_len_(quality_len) {}

bool TableAccessor::exhausted() const {
  if (entries_ || long_entries_) {
    return !(size_ - cursor_);
  }
  return true;
}

size_t TableAccessor::remaining() const {
  if (entries_ || long_entries_) {
    return size_ - cursor_;
  }
  return 0;
}

const table::Entry* TableAccessor::entry() const {
  if (exhausted())
    return NULL;
  if (entries_)
    return &entries_[cursor_];
  else
    return &long_entries_[cursor_].entry;
}

const table::Code* TableAccessor::extra_code() const {
  if (!long_entries_ || cursor_ >= size_)
    return NULL;
  return &long_entries_[cursor_].extra_code;
}

Code TableAccessor::code() const {
  auto extra = extra_code();
  if (!extra) {
    return index_code();
  }
  Code code(index_code());
  for (auto p = extra->begin(); p != extra->end(); ++p) {
    code.push_back(*p);
  }
  return code;
}

bool TableAccessor::Next() {
  if (exhausted())
    return false;
  ++cursor_;
  return !exhausted();
}

bool TableQuery::Advance(SyllableId syllable_id,
                         double credibility,
                         double quality_len,
                         size_t last_pos) {
  if (!Walk(syllable_id)) {
    return false;
  }
  index_code_[level_] = syllable_id;
  credibility_[level_] = credibility_sum() + credibility;
  quality_len_[level_] = quality_len_sum() + quality_len;
  last_pos_[level_] = last_pos;
  ++level_;
  return true;
}

bool TableQuery::Backdate() {
  if (level_ == 0)
    return false;
  --level_;
  return true;
}

void TableQuery::Reset() {
  level_ = 0;
}

inline static bool node_less(const table::TrunkIndexNode& a,
                             const table::TrunkIndexNode& b) {
  return a.key < b.key;
}

static table::TrunkIndexNode* find_node(table::TrunkIndexNode* first,
                                        table::TrunkIndexNode* last,
                                        const SyllableId& key) {
  table::TrunkIndexNode target;
  target.key = key;
  auto it = std::lower_bound(first, last, target, node_less);
  return it == last || key < it->key ? last : it;
}

bool TableQuery::Walk(SyllableId syllable_id) {
  if (level_ == 0) {
    if (!lv1_index_ || syllable_id < 0 ||
        syllable_id >= static_cast<SyllableId>(lv1_index_->size))
      return false;
    auto node = &lv1_index_->at[syllable_id];
    if (!node->next_level)
      return false;
    lv2_index_ = &node->next_level->trunk();
  } else if (level_ == 1) {
    if (!lv2_index_)
      return false;
    auto node = find_node(lv2_index_->begin(), lv2_index_->end(), syllable_id);
    if (node == lv2_index_->end())
      return false;
    if (!node->next_level)
      return false;
    lv3_index_ = &node->next_level->trunk();
  } else if (level_ == 2) {
    if (!lv3_index_)
      return false;
    auto node = find_node(lv3_index_->begin(), lv3_index_->end(), syllable_id);
    if (node == lv3_index_->end())
      return false;
    if (!node->next_level)
      return false;
    lv4_index_ = &node->next_level->tail();
  } else {
    return false;
  }
  return true;
}

void TableAccessor::AssignIndexCode(const SyllableId* path, size_t depth, SyllableId last) {
  index_code_.clear();
  index_code_.reserve(depth + (last >= 0 ? 1 : 0));
  index_code_.insert(index_code_.end(), path, path + depth);
  if (last >= 0)
    index_code_.push_back(last);
}

SyllableId TableQuery::LowerBoundSyllable(SyllableId id) const {
  if (level_ == 0)
    return lv1_index_ && id >= 0 && id < static_cast<SyllableId>(lv1_index_->size)
               ? id : -1;
  const auto* index = level_ == 1 ? lv2_index_ : level_ == 2 ? lv3_index_ : nullptr;
  if (!index) return -1;
  table::TrunkIndexNode target;
  target.key = id;
  auto node = std::lower_bound(index->begin(), index->end(), target, node_less);
  return node == index->end() ? -1 : node->key;
}

SyllableId TableQuery::LowerBoundSyllable(SyllableId id, Child* child) const {
  child->head = nullptr;
  child->trunk = nullptr;
  if (level_ == 0) {
    if (!lv1_index_ || id < 0 || id >= static_cast<SyllableId>(lv1_index_->size))
      return -1;
    child->head = &lv1_index_->at[id];
    return id;
  }
  auto* index = level_ == 1 ? lv2_index_ : level_ == 2 ? lv3_index_ : nullptr;
  if (!index) return -1;
  auto* first = index->begin();
  auto* const last = index->end();
  // Everything before `from` is below the id asked last time, so below this one when ids rise.
  if (child->from_index == index && child->from && child->from >= first && child->from < last &&
      child->from->key <= id)
    first = child->from;
  child->from_index = index;
  size_t step = 1;
  while (static_cast<size_t>(last - first) > step && first[step].key < id) {
    first += step;
    step <<= 1;
  }
  auto* const stop = static_cast<size_t>(last - first) > step ? first + step + 1 : last;
  table::TrunkIndexNode target;
  target.key = id;
  auto node = std::lower_bound(first, stop, target, node_less);
  child->from = node;
  if (node == last) return -1;
  child->trunk = node;
  return node->key;
}

TableAccessor TableQuery::Access(const Child& child, SyllableId syllable_id,
                                 double credibility, double quality_len) const {
  credibility += credibility_sum();
  quality_len += quality_len_sum();
  if (level_ == 0) {
    if (!child.head || child.head->entries.size == 0) return TableAccessor();
    TableAccessor accessor(Code(), &child.head->entries, credibility, quality_len);
    accessor.AssignIndexCode(index_code_.data(), level_, syllable_id);
    return accessor;
  }
  if (level_ == 1 || level_ == 2) {
    if (!child.trunk || child.trunk->key != syllable_id || child.trunk->entries.size == 0)
      return TableAccessor();
    TableAccessor accessor(Code(), &child.trunk->entries, credibility, quality_len);
    accessor.AssignIndexCode(index_code_.data(), level_, syllable_id);
    return accessor;
  }
  return TableAccessor();
}

bool TableQuery::Advance(const Child& child, SyllableId syllable_id,
                         double credibility, double quality_len, size_t last_pos) {
  if (level_ == 0) {
    if (!child.head || !child.head->next_level) return false;
    lv2_index_ = &child.head->next_level->trunk();
  } else if (level_ == 1) {
    if (!child.trunk || child.trunk->key != syllable_id || !child.trunk->next_level) return false;
    lv3_index_ = &child.trunk->next_level->trunk();
  } else if (level_ == 2) {
    if (!child.trunk || child.trunk->key != syllable_id || !child.trunk->next_level) return false;
    lv4_index_ = &child.trunk->next_level->tail();
  } else {
    return false;
  }
  index_code_[level_] = syllable_id;
  credibility_[level_] = credibility_sum() + credibility;
  quality_len_[level_] = quality_len_sum() + quality_len;
  last_pos_[level_] = last_pos;
  ++level_;
  return true;
}

TableAccessor TableQuery::Access(SyllableId syllable_id,
                                 double credibility,
                                 double quality_len) const {
  credibility += credibility_sum();
  quality_len += quality_len_sum();
  if (level_ == 0) {
    if (!lv1_index_ || syllable_id < 0 ||
        syllable_id >= static_cast<SyllableId>(lv1_index_->size))
      return TableAccessor();
    auto node = &lv1_index_->at[syllable_id];
    if (node->entries.size == 0) return TableAccessor();
    TableAccessor accessor(Code(), &node->entries, credibility, quality_len);
    accessor.AssignIndexCode(index_code_.data(), level_, syllable_id);
    return accessor;
  } else if (level_ == 1 || level_ == 2) {
    auto index = (level_ == 1) ? lv2_index_ : lv3_index_;
    if (!index)
      return TableAccessor();
    auto node = find_node(index->begin(), index->end(), syllable_id);
    if (node == index->end())
      return TableAccessor();
    if (node->entries.size == 0) return TableAccessor();
    TableAccessor accessor(Code(), &node->entries, credibility, quality_len);
    accessor.AssignIndexCode(index_code_.data(), level_, syllable_id);
    return accessor;
  } else if (level_ == 3) {
    if (!lv4_index_)
      return TableAccessor();
    TableAccessor accessor(Code(), lv4_index_, credibility, quality_len);
    accessor.AssignIndexCode(index_code_.data(), level_, -1);
    return accessor;
  }
  return TableAccessor();
}

// Bounded, one-syllable lookahead for short incomplete readings. Does not scan
// the dictionary or alter the mapping/commit length of the typed prefix.
vector<TableAccessor> TableQuery::PredictNextSyllable(size_t limit) const {
  vector<TableAccessor> result;
  auto index = level_ == 1 ? lv2_index_ : level_ == 2 ? lv3_index_ : nullptr;
  if (!index) return result;
  for (auto node = index->begin(); node != index->end() && result.size() < limit; ++node) {
    auto accessor = Access(node->key);
    if (accessor.exhausted()) continue;
    accessor.set_matching_code_size(level_);
    result.push_back(accessor);
  }
  return result;
}

// string Table::GetString_v1(const table::StringType& x) {
//  return x.str().c_str();
// }

// bool Table::AddString_v1(const string& src, table::StringType* dest,
//                          double /*weight*/) {
//   return CopyString(src, &dest->str());
// }

string Table::GetString(const table::StringType& x) {
  return string_table_->GetString(x.str_id());
}

bool Table::AddString(const string& src,
                      table::StringType* dest,
                      double weight) {
  string_table_builder_->Add(src, weight, &dest->str_id());
  return true;
}

bool Table::OnBuildStart() {
  string_table_builder_.reset(new StringTableBuilder);
  return true;
}

bool Table::OnBuildFinish() {
  string_table_builder_->Build();
  // saving string table image
  size_t image_size = string_table_builder_->BinarySize();
  char* image = Allocate<char>(image_size);
  if (!image) {
    LOG(ERROR) << "Error creating string table image.";
    return false;
  }
  string_table_builder_->Dump(image, image_size);
  metadata_->string_table = image;
  metadata_->string_table_size = image_size;
  return true;
}

bool Table::OnLoad() {
  string_table_.reset(new StringTable(metadata_->string_table.get(),
                                      metadata_->string_table_size));
  return true;
}

Table::Table(const path& file_path) : MappedFile(file_path) {}

Table::~Table() {}

bool Table::Load() {
  LOG(INFO) << "loading table file: " << file_path();

  if (IsOpen())
    Close();

  if (!OpenReadOnly()) {
    LOG(ERROR) << "Error opening table file '" << file_path() << "'.";
    return false;
  }

  metadata_ = Find<table::Metadata>(0);
  if (!metadata_) {
    LOG(ERROR) << "metadata not found.";
    Close();
    return false;
  }
  if (strncmp(metadata_->format, kTableFormatPrefix, kTableFormatPrefixLen)) {
    LOG(ERROR) << "invalid metadata.";
    Close();
    return false;
  }
  double format_version = atof(&metadata_->format[kTableFormatPrefixLen]);
  if (format_version < kTableFormatLowestCompatible - DBL_EPSILON) {
    LOG(ERROR) << "table format version " << format_version
               << " is no longer supported. please upgrade to version "
               << kTableFormatLatest;
    return false;
  }

  syllabary_ = metadata_->syllabary.get();
  if (!syllabary_) {
    LOG(ERROR) << "syllabary not found.";
    Close();
    return false;
  }
  index_ = metadata_->index.get();
  if (!index_) {
    LOG(ERROR) << "table index not found.";
    Close();
    return false;
  }

  return OnLoad();
}

bool Table::Save() {
  LOG(INFO) << "saving table file: " << file_path();

  if (!index_) {
    LOG(ERROR) << "the table has not been constructed!";
    return false;
  }

  return ShrinkToFit();
}

uint32_t Table::dict_file_checksum() const {
  return metadata_ ? metadata_->dict_file_checksum : 0;
}

bool Table::Build(const Syllabary& syllabary,
                  const Vocabulary& vocabulary,
                  size_t num_entries,
                  uint32_t dict_file_checksum) {
  const size_t kReservedSize = 4096;
  size_t num_syllables = syllabary.size();
  size_t estimated_file_size =
      kReservedSize + 32 * num_syllables + 64 * num_entries;
  LOG(INFO) << "building table.";
  LOG(INFO) << "num syllables: " << num_syllables;
  LOG(INFO) << "num entries: " << num_entries;
  LOG(INFO) << "estimated file size: " << estimated_file_size;
  if (!Create(estimated_file_size)) {
    LOG(ERROR) << "Error creating table file '" << file_path() << "'.";
    return false;
  }

  LOG(INFO) << "creating metadata.";
  metadata_ = Allocate<table::Metadata>();
  if (!metadata_) {
    LOG(ERROR) << "Error creating metadata in file '" << file_path() << "'.";
    return false;
  }
  metadata_->dict_file_checksum = dict_file_checksum;
  metadata_->num_syllables = num_syllables;
  metadata_->num_entries = num_entries;

  if (!OnBuildStart()) {
    return false;
  }

  LOG(INFO) << "creating syllabary.";
  syllabary_ = CreateArray<table::StringType>(num_syllables);
  if (!syllabary_) {
    LOG(ERROR) << "Error creating syllabary.";
    return false;
  } else {
    size_t i = 0;
    for (const string& syllable : syllabary) {
      AddString(syllable, &syllabary_->at[i++], 0.0);
    }
  }
  metadata_->syllabary = syllabary_;

  LOG(INFO) << "creating table index.";
  index_ = BuildIndex(vocabulary, num_syllables);
  if (!index_) {
    LOG(ERROR) << "Error creating table index.";
    return false;
  }
  metadata_->index = index_;

  if (!OnBuildFinish()) {
    return false;
  }

  // at last, complete the metadata
  std::strncpy(metadata_->format, kTableFormatLatest,
               table::Metadata::kFormatMaxLength);
  return true;
}

table::Index* Table::BuildIndex(const Vocabulary& vocabulary,
                                size_t num_syllables) {
  return reinterpret_cast<table::Index*>(
      BuildHeadIndex(vocabulary, num_syllables));
}

table::HeadIndex* Table::BuildHeadIndex(const Vocabulary& vocabulary,
                                        size_t num_syllables) {
  auto index = CreateArray<table::HeadIndexNode>(num_syllables);
  if (!index) {
    return NULL;
  }
  for (const auto& v : vocabulary) {
    int syllable_id = v.first;
    auto& node(index->at[syllable_id]);
    const auto& entries(v.second.entries);
    if (!BuildEntryList(entries, &node.entries)) {
      return NULL;
    }
    if (v.second.next_level) {
      Code code;
      code.push_back(syllable_id);
      auto next_level_index = BuildTrunkIndex(code, *v.second.next_level);
      if (!next_level_index) {
        return NULL;
      }
      node.next_level = reinterpret_cast<table::PhraseIndex*>(next_level_index);
    }
  }
  return index;
}

table::TrunkIndex* Table::BuildTrunkIndex(const Code& prefix,
                                          const Vocabulary& vocabulary) {
  auto index = CreateArray<table::TrunkIndexNode>(vocabulary.size());
  if (!index) {
    return NULL;
  }
  size_t count = 0;
  for (const auto& v : vocabulary) {
    int syllable_id = v.first;
    auto& node(index->at[count++]);
    node.key = syllable_id;
    const auto& entries(v.second.entries);
    if (!BuildEntryList(entries, &node.entries)) {
      return NULL;
    }
    if (v.second.next_level) {
      Code code(prefix);
      code.push_back(syllable_id);
      if (code.size() < Code::kIndexCodeMaxLength) {
        auto next_level_index = BuildTrunkIndex(code, *v.second.next_level);
        if (!next_level_index) {
          return NULL;
        }
        node.next_level =
            reinterpret_cast<table::PhraseIndex*>(next_level_index);
      } else {
        auto tail_index = BuildTailIndex(code, *v.second.next_level);
        if (!tail_index) {
          return NULL;
        }
        node.next_level = reinterpret_cast<table::PhraseIndex*>(tail_index);
      }
    }
  }
  return index;
}

table::TailIndex* Table::BuildTailIndex(const Code& prefix,
                                        const Vocabulary& vocabulary) {
  if (vocabulary.find(-1) == vocabulary.end()) {
    return NULL;
  }
  const auto& page(vocabulary.find(-1)->second);
  DLOG(INFO) << "page size: " << page.entries.size();
  auto index = CreateArray<table::LongEntry>(page.entries.size());
  if (!index) {
    return NULL;
  }
  size_t count = 0;
  for (const auto& src : page.entries) {
    DLOG(INFO) << "count: " << count;
    DLOG(INFO) << "entry: " << src->text;
    auto& dest(index->at[count++]);
    size_t extra_code_length = src->code.size() - Code::kIndexCodeMaxLength;
    DLOG(INFO) << "extra code length: " << extra_code_length;
    dest.extra_code.size = extra_code_length;
    dest.extra_code.at = Allocate<SyllableId>(extra_code_length);
    if (!dest.extra_code.at) {
      LOG(ERROR) << "Error creating code sequence; file size: " << file_size();
      return NULL;
    }
    std::copy(src->code.begin() + Code::kIndexCodeMaxLength, src->code.end(),
              dest.extra_code.begin());
    BuildEntry(*src, &dest.entry);
  }
  return index;
}

Array<table::Entry>* Table::BuildEntryArray(const ShortDictEntryList& entries) {
  auto array = CreateArray<table::Entry>(entries.size());
  if (!array) {
    return NULL;
  }
  for (size_t i = 0; i < entries.size(); ++i) {
    if (!BuildEntry(*entries[i], &array->at[i])) {
      return NULL;
    }
  }
  return array;
}

bool Table::BuildEntryList(const ShortDictEntryList& src,
                           List<table::Entry>* dest) {
  if (!dest)
    return false;
  dest->size = src.size();
  dest->at = Allocate<table::Entry>(src.size());
  if (!dest->at) {
    LOG(ERROR) << "Error creating table entries; file size: " << file_size();
    return false;
  }
  size_t i = 0;
  for (auto d = src.begin(); d != src.end(); ++d, ++i) {
    if (!BuildEntry(**d, &dest->at[i]))
      return false;
  }
  return true;
}

bool Table::BuildEntry(const ShortDictEntry& dict_entry, table::Entry* entry) {
  if (!entry)
    return false;
  if (!AddString(dict_entry.text, &entry->text, dict_entry.weight)) {
    LOG(ERROR) << "Error creating table entry '" << dict_entry.text
               << "'; file size: " << file_size();
    return false;
  }
  entry->weight = static_cast<table::Weight>(dict_entry.weight);
  return true;
}

bool Table::GetSyllabary(Syllabary* result) {
  if (!result || !syllabary_)
    return false;
  for (size_t i = 0; i < syllabary_->size; ++i) {
    result->insert(GetSyllableById(static_cast<SyllableId>(i)));
  }
  return true;
}
string Table::GetSyllableById(SyllableId syllable_id) {
  if (!syllabary_ || syllable_id < 0 ||
      syllable_id >= static_cast<SyllableId>(syllabary_->size))
    return string();
  return GetString(syllabary_->at[syllable_id]);
}

TableAccessor Table::QueryWords(SyllableId syllable_id) {
  TableQuery query(index_);
  return query.Access(syllable_id);
}

TableAccessor Table::QueryPhrases(const Code& code) {
  if (code.empty())
    return TableAccessor();
  TableQuery query(index_);
  for (size_t i = 0; i < Code::kIndexCodeMaxLength; ++i) {
    if (code.size() == i + 1)
      return query.Access(code[i]);
    if (!query.Advance(code[i]))
      return TableAccessor();
  }
  return query.Access(-1);
}

// log(0.05) ≈ -3.0
const double kPenaltyForAmbiguousSyllable = -2.995732274;

bool Table::Query(const SyllableGraph& syll_graph,
                  size_t start_pos,
                  TableQueryResult* result,
                  size_t min_end_pos,
                  bool complete_short_prefix) {
  if (!result)
    return false;
  result->clear();
  map<int, TableQueryResult> per_start;
  if (!QueryMulti(syll_graph, {start_pos}, &per_start, min_end_pos, 0, complete_short_prefix))
    return false;
  *result = std::move(per_start[start_pos]);
  return !result->empty();
}

bool Table::QueryMulti(const SyllableGraph& syll_graph,
                       const vector<size_t>& start_positions,
                       map<int, TableQueryResult>* result,
                       size_t min_end_pos,
                       size_t min_start_pos,
                       bool complete_short_prefix,
                       size_t sentence_beam_width,
                       size_t skip_end) {
  if (!result || !index_ || start_positions.empty())
    return false;
  // 多起点 BFS：队列元素携带来源 start（结果分组键）与当前遍历位置。
  // min_end_pos == 0 means no lower bound (default); otherwise only
  // collect entries ending at or beyond it (T9 incremental compose).
  // min_start_pos > 0 时（T9 增量），advance 只进入 >= min_start_pos
  // 的位置：从更低位置出发即使走满 3 层索引也到不了新桶区域。
  struct QueueItem {
    size_t origin;       // 结果分组的来源 start
    size_t current_pos;  // BFS 当前位置
    TableQuery query;
    double syllable_weight = 0.0;
    int corrections = 0;  // corrected syllables read so far (SyllableGraph::cyime_max_word_corrections)
  };
  std::queue<QueueItem> q;
  // Sentence decoding keeps the best dictionary-prefix hypotheses at each
  // (origin, input position, trie depth). Direct phrase lookup stays exhaustive.
  // Prefixes through a corrected syllable (cyime_max_word_corrections) keep a beam of their own: sharing one, they
  // pushed typed prefixes out and the typed word never reached the decoder (九键 963228542663: 我发不了 lost at the
  // eleventh key to corrected readings, and 我打不了呢 came first). Theirs holds kCorrectedPrefixBeam: with the full
  // width 九键打字时纠错 spent about a sixth more time a key, for few more slips read back.
  constexpr size_t kCorrectedPrefixBeam = 4;
  map<std::tuple<size_t, size_t, bool>, vector<QueueItem>> next_level;
  auto enqueue = [&](QueueItem next) {
    if (!sentence_beam_width) { q.push(std::move(next)); return; }
    auto& beam = next_level[std::make_tuple(next.origin, next.current_pos, next.corrections > 0)];
    auto better = [](const QueueItem& a, const QueueItem& b) {
      if (a.query.quality_len_sum() != b.query.quality_len_sum())
        return a.query.quality_len_sum() > b.query.quality_len_sum();
      return a.query.credibility_sum() + a.syllable_weight >
             b.query.credibility_sum() + b.syllable_weight;
    };
    auto at = std::find_if(beam.begin(), beam.end(),
                           [&](const QueueItem& old) { return better(next, old); });
    const size_t width = next.corrections > 0 ? std::min(sentence_beam_width, kCorrectedPrefixBeam) : sentence_beam_width;
    if (at == beam.end() && beam.size() >= width) return;
    beam.insert(at, std::move(next));
    if (beam.size() > width) beam.pop_back();
  };
  for (size_t start_pos : start_positions) {
    if (start_pos >= syll_graph.interpreted_length)
      continue;
    if (min_start_pos != 0 && start_pos < min_start_pos)
      continue;
    q.push(QueueItem{start_pos, start_pos, TableQuery(index_)});
  }
  if (q.empty())
    return false;
  while (!q.empty() || !next_level.empty()) {
    if (q.empty()) {
      for (auto& group : next_level)
        for (auto& item : group.second) q.push(std::move(item));
      next_level.clear();
    }
    QueueItem item(std::move(q.front()));
    q.pop();
    size_t current_pos = item.current_pos; T9_WORK_COUNT(table_nodes);
    T9ObservePosition(item.origin, current_pos);
    TableQuery& query = item.query;
    // The results of this origin, looked up when the first one is found (an origin without any has no entry).
    TableQueryResult* found = nullptr;
    auto keep = [&](size_t end, TableAccessor&& accessor) {
      if (!found) found = &(*result)[static_cast<int>(item.origin)];
      (*found)[static_cast<int>(end)].push_back(std::move(accessor));
    };
    auto index = syll_graph.indices.find(current_pos);
    if (index == syll_graph.indices.end()) {
      continue;
    }
    // min_end_pos == 0 means no lower bound (default); otherwise only
    // collect entries ending at or beyond it (T9 incremental compose).
    bool collect_here = min_end_pos == 0 || current_pos >= min_end_pos;
    if (query.level() == Code::kIndexCodeMaxLength) {
      if (collect_here) {
        TableAccessor accessor(query.Access(-1));
        if (!accessor.exhausted()) {
          accessor.set_corrections(item.corrections);
          keep(current_pos, std::move(accessor));
        }
      }
      continue;
    }
    TableQuery::Child child_at;  // one for all the syllables of this position: it carries where the last was found
    for (auto spelling = index->second.begin(); spelling != index->second.end();) {
      const auto child = query.LowerBoundSyllable(spelling->first, &child_at);
      if (child < 0) break;
      if (child != spelling->first) {
        spelling = index->second.lower_bound(child);
        continue;
      }
      const auto& spellings = *spelling++;
      SyllableId syll_id = spellings.first;
      for (auto props : spellings.second) {
        if (props->is_correction && syll_graph.cyime_max_word_corrections >= 0 &&
            item.corrections >= syll_graph.cyime_max_word_corrections)
          continue;
        size_t end_pos = props->end_pos; T9_WORK_COUNT(table_edges);
        T9ObservePosition(item.origin, end_pos);

        double penalty = 0.0;
        if (false) {
          size_t last_pos = query.last_pos();
          if (props->ambiguous_source_positions.count(last_pos)) {
            penalty = kPenaltyForAmbiguousSyllable;
            DLOG(INFO) << "conditional penalty applied: ambiguous path ["
                       << last_pos << ", " << end_pos << ")";
          }
        }
        double next_credibility = props->credibility + penalty;

        // 全碼匹配長度積分
        bool is_normal_spelling = props->type == kNormalSpelling;
        double delta_quality_len =
            (is_normal_spelling ? 1.0 : 0.0) * (end_pos - current_pos);
        const int corrections = item.corrections + (props->is_correction ? 1 : 0);
        const bool too_short = corrections > 0 && syll_graph.cyime_corrected_word_min_syllables > 0 &&
                               static_cast<int>(query.level()) + 1 < syll_graph.cyime_corrected_word_min_syllables;
        if ((min_end_pos == 0 || end_pos >= min_end_pos) && end_pos > skip_end && !too_short) {
          TableAccessor accessor =
              query.Access(child_at, syll_id, next_credibility, delta_quality_len);
          if (!accessor.exhausted()) {
            accessor.set_corrections(corrections);
            keep(end_pos, std::move(accessor));
          }
        }
        if (complete_short_prefix && props->type == kCompletion &&
            end_pos == syll_graph.interpreted_length &&
            query.Advance(child_at, syll_id, next_credibility, delta_quality_len, current_pos)) {
          for (auto& predicted : query.PredictNextSyllable(128)) {
            keep(end_pos, std::move(predicted));
          }
          query.Backdate();
        }
        if (end_pos < syll_graph.interpreted_length &&
            (min_start_pos == 0 || end_pos >= min_start_pos) &&
            query.Advance(child_at, syll_id, next_credibility, delta_quality_len,
                          current_pos)) {
          // The weight only ranks a beam; without one it is not read (two more places in the table file per edge).
          double weight = 0.0;
          if (sentence_beam_width) {
            const auto& syllable_entries = index_->at[syll_id].entries;
            weight = syllable_entries.size ? syllable_entries.at[0].weight : 0.0;
          }
          enqueue(QueueItem{item.origin, end_pos, query, item.syllable_weight + weight, corrections});
          query.Backdate();
        }
      }
    }
  }
  return !result->empty();
}

string Table::GetEntryText(const table::Entry& entry) {
  return GetString(entry.text);
}

}  // namespace rime
