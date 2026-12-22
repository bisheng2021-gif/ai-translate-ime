//
// Copyright RIME Developers
// Distributed under the BSD License
//
// 2011-07-01 GONG Chen <chen.sst@gmail.com>
//

#ifndef RIME_TABLE_H_
#define RIME_TABLE_H_

#include <cstring>
#include <array>
#include <rime/common.h>
#include <rime/dict/mapped_file.h>
#include <rime/dict/vocabulary.h>
#include <rime/dict/string_table.h>

#define RIME_TABLE_UNION(U, V, A, a, B, b)      \
  struct U {                                    \
    V value;                                    \
    const A& a() const {                        \
      return *reinterpret_cast<const A*>(this); \
    }                                           \
    const B& b() const {                        \
      return *reinterpret_cast<const B*>(this); \
    }                                           \
    A& a() {                                    \
      return *reinterpret_cast<A*>(this);       \
    }                                           \
    B& b() {                                    \
      return *reinterpret_cast<B*>(this);       \
    }                                           \
  }

namespace rime {

namespace table {

// union StringType {
//   String str;
//   StringId str_id;
// };
RIME_TABLE_UNION(StringType, int32_t, String, str, StringId, str_id);

using Syllabary = Array<StringType>;

using Code = List<SyllableId>;

using Weight = float;

struct Entry {
  StringType text;
  Weight weight;
};

struct LongEntry {
  Code extra_code;
  Entry entry;
};

struct PhraseIndex;

struct HeadIndexNode {
  List<Entry> entries;
  OffsetPtr<PhraseIndex> next_level;
};

using HeadIndex = Array<HeadIndexNode>;

struct TrunkIndexNode {
  SyllableId key;
  List<Entry> entries;
  OffsetPtr<PhraseIndex> next_level;
};

using TrunkIndex = Array<TrunkIndexNode>;

using TailIndex = Array<LongEntry>;

// union PhraseIndex {
//   TrunkIndex trunk;
//   TailIndex tail;
// };
RIME_TABLE_UNION(PhraseIndex, Array<char>, TrunkIndex, trunk, TailIndex, tail);

using Index = HeadIndex;

struct Metadata {
  static const int kFormatMaxLength = 32;
  char format[kFormatMaxLength];
  uint32_t dict_file_checksum;
  uint32_t num_syllables;
  uint32_t num_entries;
  OffsetPtr<Syllabary> syllabary;
  OffsetPtr<Index> index;
  // v2
  int32_t reserved_1;
  int32_t reserved_2;
  OffsetPtr<char> string_table;
  uint32_t string_table_size;
};

}  // namespace table

class TableAccessor {
 public:
  TableAccessor() = default;
  TableAccessor(const Code& index_code,
                const List<table::Entry>* entries,
                double credibility = 0.0,
                double quality_len = 0.0);
  TableAccessor(const Code& index_code,
                const Array<table::Entry>* entries,
                double credibility = 0.0,
                double quality_len = 0.0);
  TableAccessor(const Code& index_code,
                const table::TailIndex* code_map,
                double credibility = 0.0,
                double quality_len = 0.0);

  RIME_DLL bool Next();

  RIME_DLL bool exhausted() const;
  RIME_DLL size_t remaining() const;
  RIME_DLL const table::Entry* entry() const;
  RIME_DLL const table::Code* extra_code() const;
  const Code& index_code() const { return index_code_; }
  // CyIME: the code built in place (the walk's path, and one more syllable when `last` is not negative), and
  // given away to whoever keeps the entries: a walk made, copied and freed the same three numbers several times
  // for every bucket it found.
  void AssignIndexCode(const SyllableId* path, size_t depth, SyllableId last);
  Code TakeIndexCode() { return std::move(index_code_); }
  Code code() const;
  double credibility() const { return credibility_; }
  double quality_len() const { return quality_len_; }
  size_t matching_code_size() const { return matching_code_size_ ? matching_code_size_ : index_code_.size(); }
  void set_matching_code_size(size_t size) { matching_code_size_ = size; }
  // CyIME: corrected syllables the indexed code reads (Table::QueryMulti), so the syllables past the index read no
  // more than SyllableGraph::cyime_max_word_corrections in all.
  int corrections() const { return corrections_; }
  void set_corrections(int corrections) { corrections_ = corrections; }

 private:
  Code index_code_;
  size_t matching_code_size_ = 0;
  const table::Entry* entries_ = nullptr;
  const table::LongEntry* long_entries_ = nullptr;
  size_t size_ = 0;
  size_t cursor_ = 0;
  double credibility_ = 0.0;
  double quality_len_ = 0.0;
  int corrections_ = 0;
};

using TableQueryResult = map<int, vector<TableAccessor>>;

struct SyllableGraph;

class TableQuery {
 public:
  TableQuery(table::Index* index) : lv1_index_(index) { Reset(); }

  TableAccessor Access(SyllableId syllable_id,
                       double credibility = 0.0,
                       double quality_len = 0.0) const;

  vector<TableAccessor> PredictNextSyllable(size_t limit) const;

  // Intersect the spelling graph with existing dictionary children; -1 means
  // there is no child at or above this id. Does not change the query position.
  SyllableId LowerBoundSyllable(SyllableId id) const;

  // CyIME: the child LowerBoundSyllable stopped at. The walk asked for the same syllable three times in a row
  // (is it there, its entries, step into it), each a search of the level in the table file: a twelfth of the
  // time of a key on a tablet (2026-11-27). Access and Advance below read the child found the first time; they
  // are for the level the child was found at, before the query moves.
  // `from` is where the last search of this level ended: the walk asks for syllables in rising order, so the
  // next one is looked for from there on, in steps that double (the neighbours are in memory already; a search
  // of the whole level from its middle read a new part of the table file each time, the dearest line of a key).
  struct Child {
    table::HeadIndexNode* head = nullptr;
    table::TrunkIndexNode* trunk = nullptr;
    const table::TrunkIndex* from_index = nullptr;
    table::TrunkIndexNode* from = nullptr;
  };
  SyllableId LowerBoundSyllable(SyllableId id, Child* child) const;
  TableAccessor Access(const Child& child, SyllableId syllable_id,
                       double credibility, double quality_len) const;
  bool Advance(const Child& child, SyllableId syllable_id,
               double credibility, double quality_len, size_t last_pos);

  // down to next level
  bool Advance(SyllableId syllable_id,
               double credibility = 0.0,
               double quality_len = 0.0,
               size_t last_pos = 0);

  // up one level
  bool Backdate();

  // back to root
  void Reset();

  size_t level() const { return level_; }

  double credibility_sum() const {
    return level_ == 0 ? 0 : credibility_[level_ - 1];
  }
  double quality_len_sum() const {
    return level_ == 0 ? 0 : quality_len_[level_ - 1];
  }
  size_t last_pos() const { return level_ == 0 ? 0 : last_pos_[level_ - 1]; }

 protected:
  size_t level_ = 0;
  // The on-disk trie has exactly three indexed levels. A BFS node must not
  // allocate four growable vectors just to remember this fixed-size path.
  std::array<SyllableId, Code::kIndexCodeMaxLength> index_code_{};
  std::array<double, Code::kIndexCodeMaxLength> credibility_{};
  std::array<double, Code::kIndexCodeMaxLength> quality_len_{};
  std::array<size_t, Code::kIndexCodeMaxLength> last_pos_{};

 private:
  bool Walk(SyllableId syllable_id);

  table::HeadIndex* lv1_index_ = nullptr;
  table::TrunkIndex* lv2_index_ = nullptr;
  table::TrunkIndex* lv3_index_ = nullptr;
  table::TailIndex* lv4_index_ = nullptr;
};

class Table : public MappedFile {
 public:
  RIME_DLL Table(const path& file_path);
  virtual ~Table();

  RIME_DLL bool Load();
  RIME_DLL bool Save();
  RIME_DLL bool Build(const Syllabary& syllabary,
                      const Vocabulary& vocabulary,
                      size_t num_entries,
                      uint32_t dict_file_checksum = 0);

  bool GetSyllabary(Syllabary* syllabary);
  RIME_DLL string GetSyllableById(int syllable_id);
  RIME_DLL TableAccessor QueryWords(int syllable_id);
  RIME_DLL TableAccessor QueryPhrases(const Code& code);
  RIME_DLL bool Query(const SyllableGraph& syll_graph,
                      size_t start_pos,
                      TableQueryResult* result,
                      size_t min_end_pos = 0,
                      bool complete_short_prefix = false);
  // 多起点查询：一次 BFS 覆盖多个 start（共享音节树遍历），
  // 结果按 start 分组。T9 增量 compose 用它把每键 O(N²) 的
  // 逐 start 查询降为 O(N)。min_start_pos > 0 时（T9 增量）：
  // 跳过其下的 start，且 advance 不进入其下的位置——离新桶区域
  // 超过索引深度可达范围的分支不可能产生待收集的桶。
  // 不清理 result（调用方负责），可跨表累加。
  RIME_DLL bool QueryMulti(const SyllableGraph& syll_graph,
                           const vector<size_t>& start_positions,
                           map<int, TableQueryResult>* result,
                           size_t min_end_pos = 0,
                           size_t min_start_pos = 0,
                           bool complete_short_prefix = false,
                           size_t sentence_beam_width = 0,
                           // CyIME: entries ending at or before this position are not collected (0 = all).
                           // Unlike min_end_pos this changes nothing else: the walk, its beam and the
                           // positions it reports stay as they are, and longer words are still found.
                           size_t skip_end = 0);
  RIME_DLL string GetEntryText(const table::Entry& entry);

  uint32_t dict_file_checksum() const;
  table::Metadata* metadata() const { return metadata_; }

 private:
  table::Index* BuildIndex(const Vocabulary& vocabulary, size_t num_syllables);
  table::HeadIndex* BuildHeadIndex(const Vocabulary& vocabulary,
                                   size_t num_syllables);
  table::TrunkIndex* BuildTrunkIndex(const Code& prefix,
                                     const Vocabulary& vocabulary);
  table::TailIndex* BuildTailIndex(const Code& prefix,
                                   const Vocabulary& vocabulary);
  bool BuildPhraseIndex(Code code,
                        const Vocabulary& vocabulary,
                        map<string, int>* index_data);
  Array<table::Entry>* BuildEntryArray(const ShortDictEntryList& entries);
  bool BuildEntryList(const ShortDictEntryList& src, List<table::Entry>* dest);
  bool BuildEntry(const ShortDictEntry& dict_entry, table::Entry* entry);

  string GetString(const table::StringType& x);
  bool AddString(const string& src, table::StringType* dest, double weight);
  bool OnBuildStart();
  bool OnBuildFinish();
  bool OnLoad();

 protected:
  table::Metadata* metadata_ = nullptr;
  table::Syllabary* syllabary_ = nullptr;
  table::Index* index_ = nullptr;

  the<StringTable> string_table_;
  the<StringTableBuilder> string_table_builder_;
};

}  // namespace rime

#endif  // RIME_TABLE_H_
