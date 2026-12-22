//
// Copyright RIME Developers
// Distributed under the BSD License
//
// 2011-10-30 GONG Chen <chen.sst@gmail.com>
//
#ifndef RIME_USER_DICTIONARY_H_
#define RIME_USER_DICTIONARY_H_

#include <time.h>
#include <rime/common.h>
#include <rime/component.h>
#include <rime/dict/user_db.h>
#include <rime/dict/vocabulary.h>

namespace rime {

class UserDictEntryIterator : public DictEntryFilterBinder {
 public:
  UserDictEntryIterator() = default;

  void Add(an<DictEntry>&& entry);
  void SetEntries(DictEntryList&& entries);
  void SortRange(size_t start, size_t count);

  void AddFilter(DictEntryFilter filter) override;
  an<DictEntry> Peek();
  bool Next();
  bool exhausted() const { return index_ >= cache_.size(); }
  size_t cache_size() const { return cache_.size(); }

 protected:
  bool FindNextEntry();

  DictEntryList cache_;
  size_t index_ = 0;
};

using UserDictEntryCollector = map<size_t, UserDictEntryIterator>;

class Schema;
class Table;
class Prism;
class Db;
struct SyllableGraph;
struct DfsState;
struct Ticket;

class UserDictionary : public Class<UserDictionary, const Ticket&> {
 public:
  UserDictionary(const string& name, an<Db> db);
  virtual ~UserDictionary();

  // CyIME: lookups made one after another with nothing written in between (every start of one sentence graph)
  // share one revision check and one database cursor while a Batch is alive, instead of one of each per start.
  class Batch {
   public:
    explicit Batch(UserDictionary* dict);
    ~Batch();
   private:
    UserDictionary* dict_ = nullptr;
  };

  void Attach(const an<Table>& table, const an<Prism>& prism);
  bool Load();
  bool loaded() const;
  bool readonly() const;

  an<UserDictEntryCollector> Lookup(const SyllableGraph& syllable_graph,
                                    size_t start_pos,
                                    size_t depth_limit = 0,
                                    size_t predict_word_from_depth = 0,
                                    double initial_credibility = 0.0,
                                    size_t min_end_pos = 0);
  size_t LookupWords(UserDictEntryIterator* result,
                     const string& input,
                     bool predictive,
                     size_t limit = 0,
                     string* resume_key = NULL);
  bool UpdateEntry(const DictEntry& entry, int commits);
  bool UpdateEntry(const DictEntry& entry,
                   int commits,
                   const string& new_entry_prefix);
  // CyIME: the entry just picked by hand (not the first candidate) outranks every other learned entry of the same
  // reading from now on; call after its UpdateEntry.
  bool PreferEntry(const DictEntry& entry);
  // CyIME: takes back `commits` learned commits of `text` (any code), newest entries first, as if those commits had
  // not happened; an entry left with none is marked deleted (back to the dictionary's own rank). Returns the number
  // of commits taken back.
  int Unlearn(const string& text, int commits);
  // CyIME: forgets this entry's learning outright (the record is erased), so picking it again learns from the start;
  // Rime's own deletion keeps the count and weight, and a single pick brings all of it back. False without a record.
  bool Forget(const DictEntry& entry);
  // CyIME: writes the whole user dictionary as a text snapshot (Rime's own .userdb.txt format).
  bool Export(const path& file) { return db_ && db_->Backup(file); }
  // CyIME: puts every entry back exactly as an Export snapshot has it (entries added since are erased);
  // returns how many entries changed, -1 when the snapshot can't be read.
  int RestoreExact(const path& file);
  bool UpdateTickCount(TickCount increment);

  bool NewTransaction();
  bool RevertRecentTransaction();
  bool CommitPendingTransaction();

  const string& name() const { return name_; }
  TickCount tick() const { return tick_; }

  RIME_DLL static an<DictEntry> CreateDictEntry(const string& key,
                                                const string& value,
                                                TickCount present_tick,
                                                double credibility = 0.0,
                                                double quality_len = 0.0,
                                                string* full_code = nullptr);

 protected:
  bool Initialize();
  bool FetchTickCount();
  bool TranslateCodeToString(const Code& code, string* result);
  void DfsLookup(const SyllableGraph& syll_graph,
                 size_t current_pos,
                 const string& current_prefix,
                 DfsState* state);
  // The spelling of a syllable, kept after the first time it is asked.
  const string& SyllableSpelling(SyllableId syllable_id);
  // Cache the first two syllables by id. Longer misses use the bounded set below.
  enum : uint8_t { kPrefixUnknown = 0, kPrefixPresent = 1, kPrefixAbsent = 2 };
  int CachedPrefix(const Code& code) const;
  void RememberPrefix(const Code& code, bool present);

 private:
  string name_;
  an<Db> db_;
  an<Table> table_;
  an<Prism> prism_;
  hash_map<string, SyllableId> syllabary_;
  hash_map<SyllableId, string> rev_syllabary_;
  TickCount tick_ = 0;
  time_t transaction_time_ = 0;
  // Learn missing prefixes from ordinary lookups, not a scan of the entire user database.
  hash_set<string> missing_prefixes_;
  TickCount code_prefixes_tick_ = 0;
  bool code_prefixes_ready_ = false;
  bool batch_ = false;
  uint32_t code_prefixes_revision_ = 0;  // shared writes that did not advance tick_
  an<DbAccessor> batch_accessor_;
  vector<uint8_t> first_syllables_;             // by syllable id: kPrefixUnknown, kPrefixPresent, kPrefixAbsent
  vector<uint32_t> two_syllables_;              // the same for two syllables: slots of key and answer, or empty
};

class UserDictionaryComponent : public UserDictionary::Component {
 public:
  UserDictionaryComponent();
  UserDictionary* Create(const Ticket& ticket);
  UserDictionary* Create(const string& dict_name, const string& db_class);

 private:
  hash_map<string, weak<Db>> db_pool_;
};

}  // namespace rime

#endif  // RIME_USER_DICTIONARY_H_
