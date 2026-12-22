//
// Copyright RIME Developers
// Distributed under the BSD License
//
// 2011-10-30 GONG Chen <chen.sst@gmail.com>
//
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <fstream>
#include <boost/algorithm/string.hpp>
#include <boost/scope_exit.hpp>
#include <rime/common.h>
#include <t9_lookup_trace.h>
#include <rime/language.h>
#include <rime/schema.h>
#include <rime/service.h>
#include <rime/ticket.h>
#include <rime/algo/dynamics.h>
#include <rime/algo/syllabifier.h>
#include <rime/algo/strings.h>
#include <rime/dict/db.h>
#include <rime/dict/table.h>
#include <rime/dict/user_dictionary.h>
#include <rime/dict/vocabulary.h>
#include <t9_decode_cache.h>

namespace rime {

struct DfsState {
  size_t depth_limit;
  size_t predict_word_from_depth;
  TickCount present_tick;
  // 0 = no lower bound; otherwise only collect entries ending at or beyond
  // it (T9 incremental compose). DFS recursion is unaffected.
  size_t min_end_pos = 0;
  Code code;
  vector<double> credibility;
  vector<double> quality_len;
  hash_map<int, DictEntryList> query_result;
  an<DbAccessor> accessor;
  string key;
  string value;

  size_t depth() const { return code.size(); }

  bool IsExactMatch(const string& prefix) {
    return key.size() > prefix.size() && key[prefix.size()] == '\t' &&
           key.compare(0, prefix.size(), prefix) == 0;
  }
  bool IsPrefixMatch(const string& prefix) {
    return boost::starts_with(key, prefix);
  }
  void RecruitEntry(size_t pos,
                    hash_map<string, SyllableId>* syllabary = nullptr);
  bool NextEntry() {
    if (!accessor->GetNextRecord(&key, &value)) {
      key.clear();
      value.clear();
      return false;  // reached the end
    }
    return true;
  }
  bool ForwardScan(const string& prefix) {
    if (!accessor->Jump(prefix)) {
      return false;
    }
    return NextEntry();
  }
  bool Backdate(const string& prefix) {
    DLOG(INFO) << "backdate; prefix: " << prefix;
    if (!accessor->Reset()) {
      LOG(WARNING) << "backdating failed for '" << prefix << "'.";
      return false;
    }
    return NextEntry();
  }
};

void DfsState::RecruitEntry(size_t pos,
                            hash_map<string, SyllableId>* syllabary) { T9_WORK_COUNT(user_entries);
  string full_code;
  auto e = UserDictionary::CreateDictEntry(
      key, value, present_tick, credibility.back(), quality_len.back(),
      syllabary ? &full_code : nullptr);
  if (e) {
    if (syllabary) {
      vector<string> syllables =
          strings::split(full_code, " ", strings::SplitBehavior::SkipToken);
      Code numeric_code;
      for (auto s = syllables.begin(); s != syllables.end(); ++s) {
        auto found = syllabary->find(*s);
        if (found == syllabary->end()) {
          LOG(ERROR) << "failed to recruit dict entry '" << e->text
                     << "', unrecognized syllable: " << *s;
          return;
        }
        numeric_code.push_back(found->second);
      }
      e->code = numeric_code;
      e->matching_code_size = code.size();
    } else {
      e->code = code;
    }
    DLOG(INFO) << "add entry at pos " << pos;
    query_result[pos].push_back(e);
  }
}

// UserDictEntryIterator members

void UserDictEntryIterator::Add(an<DictEntry>&& entry) {
  cache_.push_back(std::move(entry));
}

void UserDictEntryIterator::SetEntries(DictEntryList&& entries) {
  cache_ = std::move(entries);
}

void UserDictEntryIterator::SortRange(size_t start, size_t count) {
  cache_.SortRange(start, count);
}

void UserDictEntryIterator::AddFilter(DictEntryFilter filter) {
  DictEntryFilterBinder::AddFilter(filter);
  // the introduced filter could invalidate the current or even all the
  // remaining entries
  while (!exhausted() && !filter_(Peek())) {
    FindNextEntry();
  }
}

an<DictEntry> UserDictEntryIterator::Peek() {
  if (exhausted()) {
    return nullptr;
  }
  return cache_[index_];
}

bool UserDictEntryIterator::FindNextEntry() {
  if (exhausted()) {
    return false;
  }
  ++index_;
  return !exhausted();
}

bool UserDictEntryIterator::Next() {
  if (!FindNextEntry()) {
    return false;
  }
  while (filter_ && !filter_(Peek())) {
    if (!FindNextEntry()) {
      return false;
    }
  }
  return true;
}

// UserDictionary members

UserDictionary::UserDictionary(const string& name, an<Db> db)
    : name_(name), db_(db) {}

UserDictionary::~UserDictionary() {
  if (loaded()) {
    CommitPendingTransaction();
  }
}

void UserDictionary::Attach(const an<Table>& table, const an<Prism>& prism) {
  table_ = table;
  prism_ = prism;
}

bool UserDictionary::Load() {
  T9InvalidateUserDictionary();
  if (!db_ || db_->disabled())
    return false;
  if (!db_->loaded() && !db_->Open()) {
    // try to recover managed db in available work thread
    Deployer& deployer(Service::instance().deployer());
    auto task = DeploymentTask::Require("userdb_recovery_task");
    if (task && Is<Recoverable>(db_) && !deployer.IsWorking()) {
      deployer.ScheduleTask(an<DeploymentTask>(task->Create(db_)));
      deployer.StartWork();
    }
    return false;
  }
  code_prefixes_ready_ = false;
  return FetchTickCount() || Initialize();
}

bool UserDictionary::loaded() const {
  return db_ && !db_->disabled() && db_->loaded();
}

bool UserDictionary::readonly() const {
  return db_ && db_->readonly();
}

// this is a one-pass scan for the user db which supports sequential access
// in alphabetical order (of syllables).
// each call to DfsLookup() searches for matching phrases at a given
// start position: current_pos.
// there may be multiple edges that start at current_pos, and ends at different
// positions after current_pos. on each edge, there can be multiple syllables
// the spelling on the edge maps to.
// in order to enable forward scanning and to avoid backdating, our strategy is:
// sort all those syllables from edges that starts at current_pos, so that
// the syllables are in the same alphabetical order as the user db's.
// this having been done by transposing the syllable graph into
// SyllableGraph::index.
// however, in the case of 'shsh' which could be the abbreviation of either
// 'sh(a) sh(i)' or 'sh(a) s(hi) h(ou)',
// we now have to give up the latter path in order to avoid backdating.

// update: 2013-06-25
// to fix the following issue, we have to reintroduce backdating in db scan:
// given aaa=A, b=B, ab=C, derive/^(aa)a$/$1/,
// the input 'aaab' can be either aaa'b=AB or aa'ab=AC.
// note that backdating works only for normal or fuzzy spellings, but not for
// abbreviations such as 'shsh' in the previous example.

void UserDictionary::DfsLookup(const SyllableGraph& syll_graph,
                               size_t current_pos,
                               const string& current_prefix,
                               DfsState* state) {
  T9ObserveExtra(current_pos);
  auto index = syll_graph.indices.find(current_pos); T9_WORK_COUNT(user_dfs_nodes);
  if (index == syll_graph.indices.end()) {
    return;
  }
  DLOG(INFO) << "dfs lookup starts from " << current_pos;
  string prefix;
  for (const auto& spelling : index->second) {
    DLOG(INFO) << "prefix: '" << current_prefix << "'"
               << ", syll_id: " << spelling.first
               << ", num_spellings: " << spelling.second.size();
    state->code.push_back(spelling.first);
    BOOST_SCOPE_EXIT((&state)) {
      state->code.pop_back();
    }
    BOOST_SCOPE_EXIT_END
    // CyIME: this ran for every syllable an initial or a corrected key stands for, at every start, on every key:
    // the code was spelt out again from its first syllable and looked up in the prefix set once per edge, a
    // tenth of the time of a key on a tablet (2026-11-26). The prefix is the parent's plus this syllable, it is
    // checked once for all the edges, and whether any entry starts with one syllable, or with two, is remembered
    // by their ids: the second syllable is where most of the asking is (every syllable an initial stands for,
    // after every first syllable some entry starts with), and nearly all of it finds nothing.
    const int known = CachedPrefix(state->code);
    if (known == kPrefixAbsent)
      continue;
    const string& syllable = SyllableSpelling(spelling.first);
    if (syllable.empty()) {
      LOG(ERROR) << "Error translating syllable_id '" << spelling.first << "'.";
      continue;
    }
    prefix.assign(current_prefix);
    prefix += syllable;
    prefix += ' ';
    // On a cold lookup, reuse the first edge's seek. Loading a scheme must not
    // enumerate the whole user database before it can show the first candidate.
    if (known == kPrefixUnknown) {
      if (missing_prefixes_.count(prefix)) {
        RememberPrefix(state->code, false);
        continue;
      }
      const bool present = state->ForwardScan(prefix) && state->IsPrefixMatch(prefix);
      RememberPrefix(state->code, present);
      if (!present) {
        // Short misses are also kept here so a local write can invalidate just
        // the new word's prefixes even when the syllable-id tables are cleared.
        if (missing_prefixes_.size() >= 65536)
          missing_prefixes_.clear();
        missing_prefixes_.insert(prefix);
        continue;
      }
    }
    bool typed_taken = false;
    for (size_t i = 0; i < spelling.second.size(); ++i) {
      auto props = spelling.second[i];
      // As upstream, later abbreviated spellings are skipped once one edge was looked up, but a
      // neighbour-corrected edge listed first (ending elsewhere) must not hide the typed one:
      // with correction on, zdky never found the learned 这都可以.
      if (i > 0 && props->type >= kAbbreviation && typed_taken)
        continue;
      if (!props->is_correction)
        typed_taken = true;
      state->credibility.push_back(state->credibility.back() +
                                   props->credibility);
      size_t end_pos = props->end_pos;
      // 全碼匹配長度積分
      bool is_normal_spelling = props->type == kNormalSpelling;
      double delta_quality_len =
          (is_normal_spelling ? 1.0 : 0.0) * (end_pos - current_pos);
      state->quality_len.push_back(state->quality_len.back() +
                                   delta_quality_len);
      BOOST_SCOPE_EXIT((&state)) {
        state->credibility.pop_back();
        state->quality_len.pop_back();
      }
      BOOST_SCOPE_EXIT_END
      DLOG(INFO) << "edge: [" << current_pos << ", " << end_pos << ")";
      // CyIME: an abbreviated edge stands for dozens of syllables; seeking the database for each one
      // that no entry starts with made sentence making with a few thousand learned words several
      // times slower. Skipping them finds the same entries (checked above, once for the syllable).
      if ((known != kPrefixUnknown || i != 0) && prefix != state->key) {  // 'a b c |d ' > 'a b c \tabracadabra'
        DLOG(INFO) << "forward scanning for '" << prefix << "'.";
        if (!state->ForwardScan(prefix))  // reached the end of db
          continue;
      }
      while (state->IsExactMatch(prefix)) {  // 'b |e ' vs. 'b e \tBe'
        if (state->min_end_pos == 0 || end_pos >= state->min_end_pos) {
          state->RecruitEntry(end_pos);
        }
        if (!state->NextEntry())  // reached the end of db
          break;
      }
      T9ObserveExtra(end_pos);
      auto next_index = syll_graph.indices.find(end_pos);
      if (next_index == syll_graph.indices.end()) {
        // reached the end of input, predict word if requested
        if (state->predict_word_from_depth != 0 &&
            state->depth() >= state->predict_word_from_depth) {
            while (state->IsPrefixMatch(prefix)) {
              DLOG(INFO) << "prefix match found for '" << prefix << "'.";
              if (syllabary_.empty()) {
                Syllabary syllabary;
                if (!table_->GetSyllabary(&syllabary)) {
                  LOG(ERROR) << "failed to get syllabary for user dict: "
                             << name();
                  break;
                }
                SyllableId syllable_id = 0;
                for (auto s = syllabary.begin(); s != syllabary.end(); ++s) {
                  syllabary_[*s] = syllable_id++;
                }
              }
              if (state->min_end_pos == 0 || end_pos >= state->min_end_pos) {
                state->RecruitEntry(end_pos, &syllabary_);
              }
              if (!state->NextEntry())  // reached the end of db
                break;
            }
        }
      } else {
        // the caller can limit the number of syllables to look up
        if ((!state->depth_limit || state->depth() < state->depth_limit) &&
            state->IsPrefixMatch(prefix)) {  // 'b |e ' vs. 'b e f \tBefore'
          DfsLookup(syll_graph, end_pos, prefix, state);
        }
      }
    }
    if (!state->IsPrefixMatch(current_prefix))  // 'b |' vs. 'g o \tGo'
      return;
    // 'b |e ' vs. 'b y \tBy'
  }
}

const string& UserDictionary::SyllableSpelling(SyllableId syllable_id) {
  auto found = rev_syllabary_.find(syllable_id);
  if (found == rev_syllabary_.end())
    found = rev_syllabary_.emplace(syllable_id, table_->GetSyllableById(syllable_id)).first;
  return found->second;
}

// Both ids in one number below 2^31, or 0 when either is too large (then nothing is remembered). The answers sit
// in a flat table, one slot a pair, a later pair taking the slot of an earlier one: a hash map with a node for
// each pair cost more to look up than the string set it stood in for.
static const size_t kTwoSyllableSlots = size_t(1) << 16;
static const uint32_t kTwoSyllablePresent = uint32_t(1) << 31;
static inline uint32_t TwoSyllableKey(const Code& code) {
  const SyllableId a = code[0], b = code[1];
  if (a < 0 || b < 0 || a >= 0x7FFE || b >= 0xFFFF) return 0;
  return ((static_cast<uint32_t>(a) + 1) << 16) | static_cast<uint32_t>(b);
}
static inline size_t TwoSyllableSlot(uint32_t key) {
  return static_cast<size_t>((key * 2654435761u) >> 16);
}

int UserDictionary::CachedPrefix(const Code& code) const {
  if (code.size() == 1) {
    const SyllableId id = code[0];
    return id >= 0 && static_cast<size_t>(id) < first_syllables_.size() ? first_syllables_[id] : kPrefixUnknown;
  }
  if (code.size() == 2) {
    const uint32_t key = TwoSyllableKey(code);
    if (!key || two_syllables_.empty()) return kPrefixUnknown;
    const uint32_t slot = two_syllables_[TwoSyllableSlot(key)];
    if ((slot & ~kTwoSyllablePresent) != key) return kPrefixUnknown;
    return slot & kTwoSyllablePresent ? kPrefixPresent : kPrefixAbsent;
  }
  return kPrefixUnknown;
}

void UserDictionary::RememberPrefix(const Code& code, bool present) {
  const uint8_t answer = present ? kPrefixPresent : kPrefixAbsent;
  if (code.size() == 1 && code[0] >= 0) {
    const size_t id = static_cast<size_t>(code[0]);
    if (id >= first_syllables_.size())
      first_syllables_.resize(id + 1, kPrefixUnknown);
    first_syllables_[id] = answer;
  } else if (code.size() == 2) {
    const uint32_t key = TwoSyllableKey(code);
    if (!key) return;
    if (two_syllables_.empty())
      two_syllables_.assign(kTwoSyllableSlots, 0);
    two_syllables_[TwoSyllableSlot(key)] = key | (present ? kTwoSyllablePresent : 0);
  }
}

// Sharing a user DB with another translator also permits zero-commit updates
// and restoring a different snapshot with the same tick. Both change the keys.
static uint32_t PrefixRevision() {
  return static_cast<uint32_t>(T9UserDictionaryRevision().load(std::memory_order_relaxed));
}

static an<UserDictEntryCollector> collect(
    hash_map<int, DictEntryList>* source) {
  auto result = New<UserDictEntryCollector>();
  for (auto& x : *source) {
    (*result)[x.first].SetEntries(std::move(x.second));
  }
  return result;
}

UserDictionary::Batch::Batch(UserDictionary* dict) {
  if (!dict || dict->batch_ || !dict->loaded())
    return;
  dict->FetchTickCount();
  dict->batch_ = true;
  dict_ = dict;
}

UserDictionary::Batch::~Batch() {
  if (!dict_)
    return;
  dict_->batch_ = false;
  dict_->batch_accessor_.reset();
}

an<UserDictEntryCollector> UserDictionary::Lookup(
    const SyllableGraph& syll_graph,
    size_t start_pos,
    size_t depth_limit,
    size_t predict_word_from_depth,
    double initial_credibility,
    size_t min_end_pos) {
  if (!table_ || !prism_ || !loaded() ||
      start_pos >= syll_graph.interpreted_length)
    return nullptr;
  DfsState state; T9_WORK_COUNT(user_dict_lookups);
  state.depth_limit = depth_limit;
  state.predict_word_from_depth = predict_word_from_depth;
  state.min_end_pos = min_end_pos;
  if (!batch_)
    FetchTickCount();
  state.present_tick = tick_ + 1;
  state.credibility.push_back(initial_credibility);
  state.quality_len.push_back(0.0);
  if (batch_) {
    // The search jumps to a code before it reads a record, so where the last lookup left the cursor is no matter.
    if (!batch_accessor_)
      batch_accessor_ = db_->Query("");
    state.accessor = batch_accessor_;
  } else {
    state.accessor = db_->Query("");
  }
  if (!code_prefixes_ready_ || code_prefixes_tick_ != tick_ ||
      code_prefixes_revision_ != PrefixRevision()) {
    // A different dictionary can learn through the same database. A freshly
    // populated or restored dictionary must not inherit any previous misses.
    missing_prefixes_.clear();
    first_syllables_.clear();
    two_syllables_.clear();
    if (!state.ForwardScan(" "))  // no non-metadata entries
      return nullptr;
    code_prefixes_tick_ = tick_;
    code_prefixes_revision_ = PrefixRevision();
    code_prefixes_ready_ = true;
  }
  string prefix;
  DfsLookup(syll_graph, start_pos, prefix, &state);
  if (state.query_result.empty())
    return nullptr;
  // sort each group of homophones by weight
  for (auto& v : state.query_result) {
    auto& entries = v.second;
    entries.Sort();
    if (state.predict_word_from_depth) {
      if (!entries.empty() && entries.front()->IsPredictiveMatch()) {
        DLOG(INFO) << "front entry is predictive match: "
                   << entries.front()->text;
        auto found =
            std::find_if(entries.begin(), entries.end(),
                         [](const auto& e) { return e->IsExactMatch(); });
        if (found != entries.end()) {
          DLOG(INFO) << "rotating exact match entry to front: "
                     << (*found)->text;
          std::rotate(entries.begin(), found, found + 1);
        }
      }
    }
  }
  return collect(&state.query_result);
}

size_t UserDictionary::LookupWords(UserDictEntryIterator* result,
                                   const string& input,
                                   bool predictive,
                                   size_t limit,
                                   string* resume_key) {
  // T9 accepts host commits through another UserDictionary sharing this DB.
  // Refresh ranking time without reloading or invalidating decoded caches.
  FetchTickCount();
  TickCount present_tick = tick_ + 1;
  size_t len = input.length();
  size_t start = result->cache_size();
  size_t count = 0;
  size_t exact_match_count = 0;
  const string kEnd = "\xff";
  string key;
  string value;
  string full_code;
  auto accessor = db_->Query(input);
  if (!accessor || accessor->exhausted()) {
    if (resume_key)
      *resume_key = kEnd;
    return 0;
  }
  if (resume_key && !resume_key->empty()) {
    if (!accessor->Jump(*resume_key) ||
        !accessor->GetNextRecord(&key, &value)) {
      *resume_key = kEnd;
      return 0;
    }
    DLOG(INFO) << "resume lookup after: " << key;
  }
  string last_key(key);
  while (accessor->GetNextRecord(&key, &value)) {
    DLOG(INFO) << "key : " << key << ", value: " << value;
    bool is_exact_match = (len < key.length() && key[len] == ' ');
    if (!is_exact_match && !predictive) {
      key = last_key;
      break;
    }
    last_key = key;
    auto e = CreateDictEntry(key, value, present_tick, 1.0, len, &full_code);
    if (!e)
      continue;
    e->custom_code = full_code;
    boost::trim_right(full_code);  // remove trailing space a user dict key has
    if (full_code.length() > len) {
      e->comment = "~" + full_code.substr(len);
      e->remaining_code_length = full_code.length() - len;
    }
    result->Add(std::move(e));
    ++count;
    if (is_exact_match)
      ++exact_match_count;
    else if (limit && count >= limit)
      break;
  }
  if (exact_match_count > 0) {
    result->SortRange(start, exact_match_count);
  }
  if (resume_key) {
    *resume_key = key;
    DLOG(INFO) << "resume key reset to: " << *resume_key;
  }
  return count;
}

bool UserDictionary::UpdateEntry(const DictEntry& entry, int commits) {
  return UpdateEntry(entry, commits, "");
}

int UserDictionary::Unlearn(const string& text, int commits) {
  if (commits <= 0 || text.empty())
    return 0;
  auto accessor = db_->Query("");
  if (!accessor)
    return 0;
  vector<std::pair<string, UserDbValue>> found;
  string key, value;
  while (accessor->GetNextRecord(&key, &value)) {
    const auto tab = key.find('\t');
    if (tab == string::npos || key.compare(tab + 1, string::npos, text) != 0)
      continue;
    UserDbValue v(value);
    if (v.commits > 0)
      found.emplace_back(key, v);
  }
  std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.second.tick > b.second.tick; });
  int taken = 0;
  for (auto& [k, v] : found) {
    if (taken >= commits)
      break;
    const int n = (std::min)(commits - taken, v.commits);
    taken += n;
    v.commits -= n;
    if (v.commits <= 0) {
      v.commits = -1;
      v.dee = 0.0;
    } else {
      v.dee = (std::max)(0.0, v.dee - n);
    }
    db_->Update(k, v.Pack());
  }
  if (taken)
    T9InvalidateUserDictionary();
  return taken;
}

bool UserDictionary::Forget(const DictEntry& entry) {
  if (!db_)
    return false;
  string code_str(entry.custom_code);
  if (code_str.empty() && !TranslateCodeToString(entry.code, &code_str))
    return false;
  const string key = code_str + '\t' + entry.text;
  string value;
  if (!db_->Fetch(key, &value) || UserDbValue(value).commits < 0 || !db_->Erase(key))
    return false;
  T9InvalidateUserDictionary();
  return true;
}

int UserDictionary::RestoreExact(const path& file) {
  std::ifstream in(file.string());
  if (!in || !db_)
    return -1;
  map<string, string> want;
  string line, tick;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    if (line.empty())
      continue;
    if (line[0] == '#') {
      if (boost::starts_with(line, "#@/tick\t"))
        tick = line.substr(8);
      continue;
    }
    const auto tab = line.rfind('\t');
    if (tab != string::npos && line.find('\t') < tab)
      want[line.substr(0, tab)] = line.substr(tab + 1);
  }
  vector<std::pair<string, string>> now;
  if (auto accessor = db_->QueryAll()) {
    string key, value;
    while (accessor->GetNextRecord(&key, &value))
      now.emplace_back(key, value);
  }
  int changed = 0;
  for (const auto& [key, value] : now) {
    auto it = want.find(key);
    if (it == want.end()) {
      db_->Erase(key);
      ++changed;
    } else {
      if (it->second != value) {
        db_->Update(key, it->second);
        ++changed;
      }
      want.erase(it);
    }
  }
  for (const auto& [key, value] : want) {
    db_->Update(key, value);
    ++changed;
  }
  if (!tick.empty()) {
    db_->MetaUpdate("/tick", tick);
    tick_ = std::stoull(tick);
  }
  if (changed) {
    code_prefixes_ready_ = false;  // restoring can replace keys without changing the tick
    T9InvalidateUserDictionary();
  }
  return changed;
}

bool UserDictionary::PreferEntry(const DictEntry& entry) {
  // CyIME (2026-10-27): one pick is enough. A learned rival of the same reading (字母 committed many times, often by
  // taking the first candidate) kept its larger decayed count and stayed first after the user picked 字幕 once.
  // Rivals now drop to half of the picked entry's weight; picking the rival later flips them back.
  string code_str(entry.custom_code);
  if (code_str.empty() && !TranslateCodeToString(entry.code, &code_str))
    return false;
  const string prefix = code_str + '\t';
  string value;
  if (!db_->Fetch(prefix + entry.text, &value))
    return false;
  const UserDbValue picked(value);
  auto accessor = db_->Query(prefix);
  if (!accessor)
    return false;
  vector<std::pair<string, UserDbValue>> rivals;
  string key;
  while (accessor->GetNextRecord(&key, &value)) {
    if (key.compare(0, prefix.size(), prefix) != 0)
      break;
    if (key.compare(prefix.size(), string::npos, entry.text) == 0)
      continue;
    UserDbValue v(value);
    if (v.commits <= 0)
      continue;
    const double now = algo::formula_d(0, (double)tick_, v.dee, (double)v.tick);
    if (now >= picked.dee * 0.5) {
      v.dee = picked.dee * 0.5;
      v.tick = tick_;
      rivals.emplace_back(key, v);
    }
  }
  if (rivals.empty())
    return true;
  T9InvalidateUserDictionary();
  for (auto& rival : rivals)
    db_->Update(rival.first, rival.second.Pack());
  return true;
}

bool UserDictionary::UpdateEntry(const DictEntry& entry,
                                 int commits,
                                 const string& new_entry_prefix) {
  const bool prefixes_in_sync = code_prefixes_ready_ && code_prefixes_tick_ == tick_ &&
                                code_prefixes_revision_ == PrefixRevision();
  T9InvalidateUserDictionary();
  string code_str(entry.custom_code);
  if (code_str.empty() && !TranslateCodeToString(entry.code, &code_str))
    return false;
  string key(code_str + '\t' + entry.text);
  string value;
  UserDbValue v;
  if (db_->Fetch(key, &value)) {
    v.Unpack(value);
    if (v.tick > tick_) {
      v.tick = tick_;  // fix abnormal timestamp
    }
  } else if (!new_entry_prefix.empty()) {
    key.insert(0, new_entry_prefix);
  }
  if (commits > 0) {
    if (v.commits < 0)
      v.commits = -v.commits;  // revive a deleted item
    v.commits += commits;
    UpdateTickCount(1);
    v.dee = algo::formula_d(commits, (double)tick_, v.dee, (double)v.tick);
  } else if (commits == 0) {
    const double k = 0.1;
    v.dee = algo::formula_d(k, (double)tick_, v.dee, (double)v.tick);
  } else if (commits < 0) {  // mark as deleted
    v.commits = (std::min)(-1, -v.commits);
    v.dee = algo::formula_d(0.0, (double)tick_, v.dee, (double)v.tick);
  }
  v.tick = tick_;
  if (!db_->Update(key, v.Pack()))
    return false;
  if (prefixes_in_sync) {
    first_syllables_.clear();
    two_syllables_.clear();
    const size_t tab = key.find('\t');
    for (size_t i = 0; i < tab && i < key.size(); ++i) {
      if (key[i] == ' ')
        missing_prefixes_.erase(key.substr(0, i + 1));
    }
    code_prefixes_tick_ = tick_;
    code_prefixes_revision_ = PrefixRevision();
  }
  return true;
}

bool UserDictionary::UpdateTickCount(TickCount increment) {
  T9InvalidateUserDictionary();
  tick_ += increment;
  try {
    return db_->MetaUpdate("/tick", std::to_string(tick_));
  } catch (...) {
    return false;
  }
}

bool UserDictionary::Initialize() {
  return db_->MetaUpdate("/tick", "0");
}

bool UserDictionary::FetchTickCount() {
  string value;
  try {
    // an earlier version mistakenly wrote tick count into an empty key
    if (!db_->MetaFetch("/tick", &value) && !db_->Fetch("", &value))
      return false;
    tick_ = std::stoul(value);
    return true;
  } catch (...) {
    // tick_ = 0;
    return false;
  }
}

bool UserDictionary::NewTransaction() {
  auto db = As<Transactional>(db_);
  if (!db)
    return false;
  CommitPendingTransaction();
  transaction_time_ = time(NULL);
  return db->BeginTransaction();
}

bool UserDictionary::RevertRecentTransaction() {
  auto db = As<Transactional>(db_);
  if (!db || !db->in_transaction())
    return false;
  if (time(NULL) - transaction_time_ > 3 /*seconds*/)
    return false;
  T9InvalidateUserDictionary();
  code_prefixes_ready_ = false;
  return db->AbortTransaction();
}

bool UserDictionary::CommitPendingTransaction() {
  auto db = As<Transactional>(db_);
  if (db && db->in_transaction()) {
    return db->CommitTransaction();
  }
  return false;
}

bool UserDictionary::TranslateCodeToString(const Code& code, string* result) {
  if (!table_ || !result)
    return false;
  result->clear();
  for (const SyllableId& syllable_id : code) {
    const string& spelling = SyllableSpelling(syllable_id);
    if (spelling.empty()) {
      LOG(ERROR) << "Error translating syllable_id '" << syllable_id << "'.";
      result->clear();
      return false;
    }
    *result += spelling;
    *result += ' ';
  }
  return true;
}

// Corresponds to log2(1/T)*200*ln(2) ticks.
constexpr double kDiscardThreshold = 1e-200;

an<DictEntry> UserDictionary::CreateDictEntry(const string& key,
                                              const string& value,
                                              TickCount present_tick,
                                              double credibility,
                                              double quality_len,
                                              string* full_code) {
  an<DictEntry> e;
  size_t separator_pos = key.find('\t');
  if (separator_pos == string::npos)
    return e;
  UserDbValue v;
  if (!v.Unpack(value))
    return e;
  if (v.commits < 0)  // deleted entry
    return e;
  if (v.tick < present_tick)
    v.dee = algo::formula_d(0, (double)present_tick, v.dee, (double)v.tick);
  // tick==0: table/stabledb phrases (custom_phrase.txt etc.) never entered
  // userdb decay. Discard only aged user-history entries.
  if (v.tick != 0 && v.dee <= kDiscardThreshold)
    return e;
  // create!
  e = New<DictEntry>();
  e->text = key.substr(separator_pos + 1);
  e->commit_count = v.commits;
  // TODO: argument s not defined...
  double weight = algo::formula_p(0, (double)v.commits / present_tick,
                                  (double)present_tick, v.dee);
  e->weight = log(weight > 0 ? weight : DBL_EPSILON) + credibility;
  e->quality_len = quality_len;
  if (full_code) {
    *full_code = key.substr(0, separator_pos);
  }
  DLOG(INFO) << "text = '" << e->text << "', code_len = " << e->code.size()
             << ", weight = " << e->weight
             << ", quality_len = " << e->quality_len
             << ", commit_count = " << e->commit_count
             << ", present_tick = " << present_tick;
  return e;
}

// UserDictionaryComponent members

UserDictionaryComponent::UserDictionaryComponent() {}

UserDictionary* UserDictionaryComponent::Create(const string& dict_name,
                                                const string& db_class) {
  auto db = db_pool_[dict_name].lock();
  if (!db) {
    auto component = Db::Require(db_class);
    if (!component) {
      LOG(ERROR) << "undefined db class '" << db_class << "'.";
      return NULL;
    }
    db.reset(component->Create(dict_name));
    db_pool_[dict_name] = db;
  }
  return new UserDictionary(dict_name, db);
}

UserDictionary* UserDictionaryComponent::Create(const Ticket& ticket) {
  if (!ticket.schema)
    return NULL;
  Config* config = ticket.schema->config();
  bool enable_user_dict = true;
  config->GetBool(ticket.name_space + "/enable_user_dict", &enable_user_dict);
  if (!enable_user_dict)
    return NULL;
  string dict_name;
  if (config->GetString(ticket.name_space + "/user_dict", &dict_name)) {
    // user specified name
  } else if (config->GetString(ticket.name_space + "/dictionary", &dict_name)) {
    // {dictionary: luna_pinyin.extra} implies {user_dict: luna_pinyin}
    dict_name = Language::get_language_component(dict_name);
  } else {
    LOG(ERROR) << ticket.name_space << "/dictionary not specified in schema '"
               << ticket.schema->schema_id() << "'.";
    return NULL;
  }
  string db_class("userdb");
  if (config->GetString(ticket.name_space + "/db_class", &db_class)) {
    // user specified db class
  }
  // obtain userdb object
  return Create(dict_name, db_class);
}

}  // namespace rime
