//
// Copyright RIME Developers
// Distributed under the BSD License
//
// Script translator
//
// 2011-07-10 GONG Chen <chen.sst@gmail.com>
//
#include <algorithm>
#include <functional>
#include <cstring>
#include <set>
#include <stack>
#include <cmath>
#include <boost/algorithm/string/join.hpp>
#include <boost/range/adaptor/reversed.hpp>
#include <utf8.h>
#include <rime/common.h>
#include <rime/composition.h>
#include <rime/candidate.h>
#include <rime/config.h>
#include <rime/context.h>
#include <rime/engine.h>
#include <rime/language.h>
#include <rime/schema.h>
#include <rime/translation.h>
#include <rime/algo/syllabifier.h>
#include <rime/dict/corrector.h>
#include <rime/dict/dictionary.h>
#include <rime/dict/user_dictionary.h>
#include <rime/gear/poet.h>
// CyIME: decoder code in app/src/main/jni/cyime_rime; pinyin syllable choice in librime-t9.
#include <pinyin_syllable_selection.h>
#include <t9_cylm_sentence.h>
#include <t9_joint_decoder.h>
#include <t9_script_options.h>
#include <t9_sentence_rescore.h>
#include <t9_sentence_scorer.h>
#include <full_pinyin_tail.h>
#include <rime/gear/script_translator.h>
#include <rime/gear/translator_commons.h>

// static const char* quote_left = "\xef\xbc\x88";
// static const char* quote_right = "\xef\xbc\x89";

namespace rime {

// 增量命中/回退诊断日志直出 logcat（glog 未桥接 android log）
#if defined(__ANDROID__) && defined(CYIME_ENABLE_DIAGNOSTICS)
#include <android/log.h>
#include <chrono>
#define T9_INC_LOG(fmt, ...)                                         \
  __android_log_print(ANDROID_LOG_INFO, "RimePerf", "[T9Inc] " fmt,   \
                      ##__VA_ARGS__)
// 作用域分解计时：析构时输出耗时，用于增量路径的瓶颈归因（只测不控）
struct T9IncTimer {
  const char* name;
  std::chrono::steady_clock::time_point start;
  explicit T9IncTimer(const char* n)
      : name(n), start(std::chrono::steady_clock::now()) {}
  ~T9IncTimer() {
    auto us = std::chrono::duration_cast<std::chrono::microseconds>(
                  std::chrono::steady_clock::now() - start)
                  .count();
    __android_log_print(ANDROID_LOG_INFO, "RimePerf", "[T9Inc] %s: %lld us",
                        name, static_cast<long long>(us));
  }
};
#else
#define T9_INC_LOG(fmt, ...) do { } while (0)
struct T9IncTimer { explicit T9IncTimer(const char*) {} };
#endif

namespace {

struct SyllabifyTask {
  const Code& code;
  const SyllableGraph& graph;
  size_t target_pos;
  function<void(SyllabifyTask* task,
                size_t depth,
                size_t current_pos,
                size_t next_pos)>
      push;
  function<void(SyllabifyTask* task, size_t depth)> pop;
};

static bool syllabify_dfs(SyllabifyTask* task,
                          size_t depth,
                          size_t current_pos) {
  if (depth == task->code.size()) {
    return current_pos == task->target_pos;
  }
  SyllableId syllable_id = task->code.at(depth);
  auto z = task->graph.edges.find(current_pos);
  if (z == task->graph.edges.end())
    return false;
  // CyIME: the typed reading first, corrections after. A syllable can be spelled both by the typed
  // letters and, one letter longer, through an extra-letter correction; preferring the longer spelling
  // would read typed words as corrections and segment them wrongly.
  for (bool corrections : {false, true}) {
    // favor longer spellings
    for (const auto& y : boost::adaptors::reverse(z->second)) {
      size_t end_vertex_pos = y.first;
      if (end_vertex_pos > task->target_pos)
        continue;
      auto x = y.second.find(syllable_id);
      if (x != y.second.end() && x->second.is_correction == corrections) {
        task->push(task, depth, current_pos, end_vertex_pos);
        if (syllabify_dfs(task, depth + 1, end_vertex_pos))
          return true;
        task->pop(task, depth);
      }
    }
  }
  return false;
}

}  // anonymous namespace

class ScriptSyllabifier : public PhraseSyllabifier {
 public:
  ScriptSyllabifier(ScriptTranslator* translator,
                    Corrector* corrector,
                    const string& input,
                    size_t start, Context* context, Schema* schema)
      : translator_(translator),
        input_(input),
        start_(start),
        pinyin_context_(context),
        pinyin_schema_(schema),
        syllabifier_(translator->delimiters(),
                     translator->enable_completion(),
                     translator->strict_spelling()) {
    if (translator->preserve_final_ne() && !translator->strict_spelling())
      syllabifier_.PreserveFinalNe();
    if (corrector) {
      syllabifier_.EnableCorrection(corrector);
    }
  }

  virtual Spans Syllabify(const Phrase* phrase);
  virtual string CorrectionMarks(const Phrase* phrase);
  virtual bool UsesFuzzySpelling(const Phrase* phrase);
  virtual bool SpeltInFull(const Phrase* phrase);
  size_t BuildSyllableGraph(Prism& prism);
  bool pinyin_constrained() const { return pinyin_constrained_; }
  string GetPreeditString(const Phrase& cand) const;
  string GetOriginalSpelling(const Phrase& cand) const;
  // CyIME 辅助码: where each syllable of the code ends when it is read from `from` to `to` (positions in this
  // segment's input); empty when the code does not read that span.
  vector<size_t> SyllableEnds(const Code& code, size_t from, size_t to) const;
  bool IsCorrection(const Code& code, size_t code_length, size_t start = 0,
                    bool ignore_selected = false) const;
  // CyIME: whether the word's syllables pass a doubled-letter correction edge.
  // extra_too false: edges made by leaving out the second press of a doubled key (cyime_extra) do not count.
  bool UsesDoubledLetter(const Code& code, size_t code_length, size_t start = 0, bool extra_too = true) const;
  // Whether a doubled-letter correction edge lies inside [start, end); spares the per-word search.
  bool HasDoubledLetterIn(size_t start, size_t end) const;

  const SyllableGraph& syllable_graph() const { return syllable_graph_; }
  const string& input() const { return input_; }

 protected:
  ScriptTranslator* translator_;
  string input_;
  size_t start_;
  Context* pinyin_context_;
  Schema* pinyin_schema_;
  bool pinyin_constrained_ = false;
  Syllabifier syllabifier_;
  SyllableGraph syllable_graph_;
  mutable bool doubled_scanned_ = false;
  mutable vector<std::pair<size_t, size_t>> doubled_edges_;
};

class ScriptTranslation : public Translation, public T9ScriptOptions {
 public:
  ScriptTranslation(ScriptTranslator* translator,
                    Corrector* corrector,
                    Poet* poet,
                    const string& input,
                    size_t start,
                    size_t end_of_input,
                    int max_sentences,
                    double sentence_cutoff_threshold, Config* config, Context* context, Schema* schema)
      : translator_(translator),
        poet_(poet),
        start_(start),
        end_of_input_(end_of_input),
        syllabifier_(
            New<ScriptSyllabifier>(translator, corrector, input, start, context, schema)),
        enable_correction_(corrector),
        max_sentences_(max_sentences),
        sentence_cutoff_threshold_(sentence_cutoff_threshold) {
    LoadT9Options(config, context);
    // CyIME: t9/correction_lead_bias (the keyboard's correction strength, ln units) is added to how much more likely
    // a corrected sentence must be before it leads the sentence of the typed letters (t9/tail_correction_margin,
    // t9/slip_correction_margin). Only on the scheme's own translator: a helper prism (cyime_omission, read after a
    // pause) keeps the scheme's margins, or its first sentence turns into the typed reading and hides the slip.
    if (const double bias = translator->correction_lead_bias()) {
      if (t9_tail_correction_margin_ > 0) t9_tail_correction_margin_ = std::max(0.01, t9_tail_correction_margin_ + bias);
      if (t9_slip_correction_margin_ > 0) t9_slip_correction_margin_ = std::max(0.01, t9_slip_correction_margin_ + bias);
    }
    if (context && config && !config->GetBool("full_pinyin/offer_homophone_tails", &offer_homophone_tails_))
      config->GetBool("cyime_particle_shortcuts/double_pinyin_tails", &double_pinyin_tails_);
    set_exhausted(true);
  }
  bool Evaluate(Dictionary* dict, UserDictionary* user_dict);
  virtual bool Next();
  virtual an<Candidate> Peek();
  // CyIME 辅助码 (see CyimeAuxQuery): the conditions the keyboard set, kept only when one falls inside this segment.
  void SetAux(const an<CyimeAuxQuery>& aux);

 protected:
  an<CyimeAuxQuery> aux_;
  // Whether the word [from, to) (positions in this segment) meets every 辅助码 condition that falls on it.
  bool AuxAllows(size_t from, size_t to, const DictEntry& entry) const;
  bool AuxAllowsSentence(const Sentence& sentence) const;
  // Phrase lists keep only the words that meet the conditions; a length left without a word goes.
  void ApplyAuxToPhrases();
  // Sentences made from the word graph with only the words that meet the conditions, so a condition on any
  // character inside a sentence still gives a whole sentence. No incremental cache: it was made without them.
  deque<an<Sentence>> MakeAuxSentences(Dictionary* dict, UserDictionary* user_dict, int count);
  void DropAuxViolations();
  // The word graph the last MakeSentences used (the incremental cache or a kept copy), so the
  // sentence rescoring can make a second n-best without corrected words.
  const WordGraph* t9_sentence_graph_ = nullptr;
  bool offer_homophone_tails_ = false;
  bool double_pinyin_tails_ = false;
  WordGraph t9_own_sentence_graph_;
  static bool T9IsCorrection(const void* syllabifier, const Code& code, size_t length, size_t start) {
    return static_cast<const ScriptSyllabifier*>(syllabifier)->IsCorrection(code, length, start);
  }
  T9ScriptQuery T9Query(const an<PhraseSyllabifier>& phrase_syllabifier) const {
    return {translator_, phrase_syllabifier, syllabifier_->input(), syllabifier_->syllable_graph(), start_,
            end_of_input_, enable_correction_, syllabifier_.get(), &T9IsCorrection};
  }
  // CyLM's best sentence takes the place of Rime's sentence (cyime_rime/t9_cylm_sentence.cc).
  void ApplyCylmSentence(Dictionary* dict) {
    // Under 辅助码 conditions CyLM's sentence is not made with them; keep it only when it meets every condition.
    if (!t9_cylm_ || sentences_.empty()) return;
    const an<Sentence> aux_kept = aux_ ? sentences_.front() : nullptr;
    T9ApplyCylmSentence(t9_cylm_.get(), cylm_long_alternative_, syllabifier_->input(), t9_left_context_, dict,
                        translator_->language(), start_, syllabifier_, &sentences_);
    if (aux_ && (sentences_.empty() || !AuxAllowsSentence(*sentences_.front()))) {
      if (aux_kept) sentences_.push_front(aux_kept);
    }
  }
  bool CheckEmpty();
  bool IsNormalSpelling() const;
  bool PrepareCandidate();
  template <class QueryResult>
  void EnrollEntries(map<int, DictEntryList>& entries_by_end_pos,
                     const an<QueryResult>& query_result, size_t start = 0);
  WordGraph PrepareForMakingSentence(Dictionary* dict,
                                     UserDictionary* user_dict);
  // 增量：只查新桶（end > old_interpreted）追加进缓存的 inc->graph，
  // 供 MakeSentence 与 MakeSentences 共用（max_sentences > 1 时
  // 上游 1.17.0 走多句路径，桶缓存机制必须同样生效，否则增量被绕开）
  void EnrollIncrementalBuckets(Dictionary* dict,
                                UserDictionary* user_dict,
                                size_t old_interpreted);
  an<Sentence> MakeExactSentence(const WordGraph& graph);
  bool NeedsExactSentence(const an<Sentence>& best) const;
  bool HasFuzzySpelling() const;
  bool HasCorrectionSpelling() const;
  bool TypedGraph(const WordGraph& graph, WordGraph* typed) const;
  an<Sentence> MakeTypedSentence(const WordGraph& graph, size_t interpreted, const string& preceding);
  deque<an<Sentence>> WithTypedSentences(const WordGraph& graph, deque<an<Sentence>> sentences, size_t interpreted,
                                         const string& preceding);
  an<Sentence> MakeSentence(Dictionary* dict, UserDictionary* user_dict);
  deque<an<Sentence>> MakeSentences(Dictionary* dict,
                                    UserDictionary* user_dict);

  ScriptTranslator* translator_;
  Poet* poet_;
  size_t start_;
  size_t end_of_input_;
  int input_vowel_groups_ = -1;  // counted on first use (ShortInput)
  // CyIME: input of at most translator/sentence_word_max_syllables syllables (vowel groups of the typed letters;
  // double pinyin keys carry no vowels, there a syllable is t9/rescore_keys_per_syllable letters).
  bool ShortInput() {
    if (input_vowel_groups_ < 0) {
      input_vowel_groups_ = 0;
      bool vowel = false;
      int letters = 0;
      for (char ch : syllabifier_->input()) {
        const bool v = ch && std::strchr("aeiouv", ch);
        if (v && !vowel) ++input_vowel_groups_;
        vowel = v;
        letters += ch >= 'a' && ch <= 'z';
      }
      if (t9_rescore_keys_per_syllable_ > 0) {
        const int keys = static_cast<int>(t9_rescore_keys_per_syllable_);
        input_vowel_groups_ = (letters + keys - 1) / keys;
      }
    }
    const int most = translator_->sentence_word_max_syllables();
    return most <= 0 || input_vowel_groups_ <= most;
  }
  // Sentences to make: translator/max_sentences, or sentence_short_max_sentences for short input; long input
  // also goes without the other-prefix sentences (Poet::EnableOtherPrefixes).
  int SentencesToMake() {
    const int more = translator_->sentence_short_max_sentences();
    poet_->EnableOtherPrefixes(ShortInput());
    return more > max_sentences_ && ShortInput() ? more : max_sentences_;
  }
  an<ScriptSyllabifier> syllabifier_;

  an<DictEntryCollector> phrase_;
  an<UserDictEntryCollector> user_phrase_;
  deque<an<Sentence>> sentences_;
  vector<std::pair<double, an<Sentence>>> menu_runners_up_;
  an<Sentence> exact_sentence_;
  // CyIME: whether the letters have a fuzzy spelling (模糊音) anywhere; -1 until HasFuzzySpelling looks.
  mutable int fuzzy_spelling_ = -1;
  mutable int correction_spelling_ = -1;
  // CyIME (2026-12-02): the best sentence of the graph without corrected words, made by MakeTypedSentence /
  // WithTypedSentences; reused for exact_sentence_ when no fuzzy spelling is involved (no second search).
  an<Sentence> typed_best_;
  an<Sentence> prefix_sentence_;
  bool prefer_selected_merged_word_ = false;
  // CyIME: the learned phrase of the whole input goes first, the first sentence follows it (Evaluate).
  bool learned_first_ = false;
  bool initials_ranked_ = false;
  string initials_first_;

  an<Phrase> candidate_ = nullptr;
  size_t candidate_index_ = 0;
  enum CandidateSource {
    kUninitialized,
    kUserPhrase,
    kSysPhrase,
    kSentence,
  };
  CandidateSource candidate_source_ = kUninitialized;

  DictEntryCollector::reverse_iterator phrase_iter_;
  UserDictEntryCollector::reverse_iterator user_phrase_iter_;

  const size_t max_corrections_ = 4;
  size_t correction_count_ = 0;
  int max_sentences_ = 1;
  double sentence_cutoff_threshold_ = 0.1;

  bool enable_correction_;
};

static bool IsT9NumericInput(const string& s);

bool ScriptTranslator::doubled_letter_correction() const {
  return corrector_ && corrector_->CorrectsDoubledLetters();
}

// ScriptTranslator implementation

ScriptTranslator::ScriptTranslator(const Ticket& ticket)
    : Translator(ticket), Memory(ticket), TranslatorOptions(ticket) {
  if (!engine_)
    return;
  if (Config* config = engine_->schema()->config()) {
    config->GetInt(name_space_ + "/spelling_hints", &spelling_hints_);
    config->GetInt(name_space_ + "/max_word_length", &max_word_length_);
    config->GetInt(name_space_ + "/core_word_length", &core_word_length_);
    config->GetBool(name_space_ + "/always_show_comments",
                    &always_show_comments_);
    config->GetBool(name_space_ + "/enable_correction", &enable_correction_);
    if (!config->GetBool(name_space_ + "/enable_word_completion",
                         &enable_word_completion_)) {
      enable_word_completion_ = enable_completion_;
    }
    config->GetBool(name_space_ + "/complete_short_prefix", &complete_short_prefix_);
    config->GetBool(name_space_ + "/preserve_final_ne", &preserve_final_ne_);
    config->GetBool(name_space_ + "/prefer_sentence_prefix", &prefer_sentence_prefix_);
    config->GetInt(name_space_ + "/max_homophones", &max_homophones_);
    config->GetInt(name_space_ + "/sentence_char_homophones", &sentence_char_homophones_);
    config->GetInt(name_space_ + "/sentence_word_homophones", &sentence_word_homophones_);
    if (ticket.schema == engine_->schema()) config->GetDouble(name_space_ + "/sentence_near_homophone_margin", &sentence_near_homophone_margin_);  // not on a helper prism (cyime_omission): the reading as typed would join its sentences and hide the slip
    if (ticket.schema == engine_->schema()) {
      config->GetDouble("t9/correction_lead_bias", &correction_lead_bias_);
      config->GetBool("t9/extra_corrections_pay_margin", &extra_corrections_pay_margin_);
      config->GetDouble("t9/stray_correction_margin", &stray_correction_margin_);
      scheme_translator_ = true;
    }
    config->GetBool(name_space_ + "/cyime_extra_letter_sentences", &extra_letter_sentences_);
    config->GetInt(name_space_ + "/sentence_word_max_syllables", &sentence_word_max_syllables_);
    config->GetInt(name_space_ + "/sentence_short_max_sentences", &sentence_short_max_sentences_);
    config->GetBool(name_space_ + "/incremental_compose",
                    &incremental_enabled_);
    poet_.reset(new Poet(language(), config));
  }
  if (incremental_enabled_) {
    incremental_.reset(new ScriptIncrementalState);
    // 纠错与 strict_spelling 会引入跨轮不稳的音节图/边属性，禁用增量
    incremental_->enabled = !enable_correction_ && !strict_spelling_;
  }
  if (enable_correction_) {
    if (auto* corrector = Corrector::Require("corrector")) {
      corrector_.reset(corrector->Create(ticket));
    }
  }
}

an<Translation> ScriptTranslator::Query(const string& input,
                                        const Segment& segment) {
  if (!dict_ || !dict_->loaded())
    return nullptr;
  if (!segment.HasAnyTagIn(tags_))
    return nullptr;
  DLOG(INFO) << "input = '" << input << "', [" << segment.start << ", "
             << segment.end << ")";

  FinishSession();

  bool enable_user_dict =
      user_dict_ && user_dict_->loaded() && !IsUserDictDisabledFor(input);

  size_t end_of_input = engine_->context()->input().length();
  // the translator should survive translations it creates
  auto result = New<ScriptTranslation>(
      this, corrector_.get(), poet_.get(), input, segment.start, end_of_input,
      max_sentences_, sentence_cutoff_threshold_, engine_->schema()->config(),
      name_space_ == "translator" ? engine_->context() : nullptr, engine_->schema());
  // CyIME 辅助码: the keyboard writes its conditions to the context property cyime_aux (CyimeAuxQuery).
  an<CyimeAuxQuery> active_aux;
  if (result) {
    const string& spec = engine_->context()->get_property("cyime_aux");
    if (spec != aux_spec_) {
      aux_spec_ = spec;
      aux_query_ = spec.empty() ? nullptr : CyimeAuxQuery::Parse(spec);
    }
    if (aux_query_) {
      active_aux = aux_query_->For(engine_->context()->input());
      result->SetAux(active_aux);
    }
  }
  an<Translation> deduped;
  if (result && result->Evaluate(dict_.get(), enable_user_dict ? user_dict_.get() : NULL)) {
    deduped = New<DistinctTranslation>(result);
    if (contextual_suggestions_)
      deduped = poet_->ContextualWeighted(deduped, input, segment.start, this);
  }
  // A shape letter need not itself be a valid initial. Try the auxiliary reading even
  // when the untrimmed input has no ordinary spelling (including sub-segments from mixed_input),
  // and even when an earlier syllable in the same sentence carries an explicit cyime_aux condition.
  if (name_space_ == "translator" && segment.end == segment.start + input.size()) {
    const string& table = engine_->context()->get_property("cyime_aux_auto");
    if (table.size() != auto_aux_spec_.size() || table != auto_aux_spec_) {
      auto_aux_spec_ = table;
      auto_aux_.clear();
      ParseAutoAuxTable(table, &auto_aux_);
    }
    if (!auto_aux_.empty())
      deduped = WithAutoAux(deduped, input, segment, enable_user_dict, active_aux);
  }
  return deduped;
}

double ScriptTranslator::AutoAuxTableMaxWeight() {
  Table* table = dict_ ? dict_->primary_table().get() : nullptr;
  if (!table || !table->metadata()) return 0.0;
  const uint32_t checksum = table->dict_file_checksum();
  if (auto_aux_max_table_ == table && auto_aux_max_checksum_ == checksum) {
    return auto_aux_table_max_weight_;
  }
  double max_w = -1e100;
  const int num_syl = static_cast<int>(table->metadata()->num_syllables);
  for (int s = 0; s < num_syl; ++s) {
    auto words = table->QueryWords(s);
    if (!words.exhausted() && words.entry()) {
      max_w = (std::max)(max_w, static_cast<double>(words.entry()->weight));
    }
  }
  if (max_w <= -1e99) {
    max_w = 0.0;
  } else {
    // DictEntryIterator::Peek subtracts kS = log(1e8) from table::Entry::weight.
    max_w -= std::log(1e8);
  }
  auto_aux_max_table_ = table;
  auto_aux_max_checksum_ = checksum;
  auto_aux_table_max_weight_ = max_w;
  return max_w;
}

// cyime_aux_auto (双拼辅助码自动识别): the keyboard's shape table, one line per code, "<code>\t<characters>" with codes
// of one or two keys (a one-key code lists every character whose shape code starts with it). Set
// only for double pinyin with the switch on; empty otherwise, and then nothing here runs.
void ScriptTranslator::ParseAutoAuxTable(const string& table, hash_map<string, hash_set<uint32_t>>* out) {
  size_t at = 0;
  while (at < table.size()) {
    size_t line_end = table.find('\n', at);
    if (line_end == string::npos) line_end = table.size();
    const size_t tab = table.find('\t', at);
    if (tab != string::npos && tab > at && tab < line_end && tab - at <= 2) {
      auto& chars = (*out)[table.substr(at, tab - at)];
      const char* p = table.c_str() + tab + 1;
      const char* end = table.c_str() + line_end;
      while (p < end) {
        const uint32_t c = utf8::unchecked::next(p);
        if (c) chars.insert(c);
      }
    }
    at = line_end + 1;
  }
}

// Inserts each stripped direct-auxiliary suffix right after its syllable token (1-based token index = trimmed_offset / 2)
// in Rime's formatted preedit (tokens separated by ' ' or '\'').
static string InsertAuxIntoPreedit(const string& preedit,
                                   const vector<std::pair<size_t, string>>& insertions) {
  if (insertions.empty() || preedit.empty()) return preedit;
  vector<size_t> token_ends;
  bool in_token = false;
  for (size_t i = 0; i < preedit.size(); ++i) {
    const bool sep = preedit[i] == ' ' || preedit[i] == '\'';
    if (sep && in_token) {
      token_ends.push_back(i);
      in_token = false;
    } else if (!sep) {
      in_token = true;
    }
  }
  if (in_token) token_ends.push_back(preedit.size());
  string out;
  out.reserve(preedit.size() + 8);
  size_t cursor = 0;
  for (const auto& ins : insertions) {
    const size_t syl_index = ins.first / 2;
    if (syl_index == 0 || syl_index > token_ends.size()) continue;
    const size_t at = token_ends[syl_index - 1];
    if (at >= cursor) {
      out.append(preedit, cursor, at - cursor);
      out.append(ins.second);
      cursor = at;
    }
  }
  out.append(preedit, cursor, string::npos);
  return out;
}

// Direct shape codes never rewrite Context::input(). Backspace and ordinary double-pinyin
// words therefore keep working even when the third key happens to match a shape code.
// Supports both trailing and mid-sentence 1- or 2-key shape codes (e.g. ni'fa'xn'le'fu'vu'ma'dep he'vh...).
an<Translation> ScriptTranslator::WithAutoAux(an<Translation> plain, const string& input,
                                              const Segment& segment, bool enable_user_dict,
                                              an<CyimeAuxQuery> active_aux) {
  constexpr int kAutoAuxCandidates = 3;
  constexpr int kMaxAuxPerSentence = 8;
  constexpr size_t kMaxPlans = 6;
  const size_t n = input.size();
  if (n < 3 || !dict_ || !dict_->prism()) return plain;
  const bool fourteen = auto_aux_spec_.compare(0, 4, "#14\n") == 0;
  if (input.find_first_not_of(fourteen ? "abcdefghijklmnopqrstuvwxyzQETUOADGJZCB;'"
                                       : "abcdefghijklmnopqrstuvwxyz;'") != string::npos)
    return plain;
  hash_set<size_t> explicit_ends;
  if (active_aux) {
    for (const auto& er : active_aux->rules) {
      if (er.first && segment.start == 0) {
        explicit_ends.insert(2);
      } else if (!er.first && er.offset > segment.start && er.offset <= segment.start + n) {
        explicit_ends.insert(er.offset - segment.start);
      }
    }
  }
  string exact;
  if (!fourteen && engine_ && engine_->context()) {
    // A custom pair tap and an explicit left swipe have the same raw letter. The
    // latter has an exact-letter mask, and uses a separate table row.
    const auto* ctx = engine_->context();
    exact = cyime::exact_letter::Segment(ctx->get_property(cyime::exact_letter::kProperty),
                                         ctx->input(), segment.start, input);
  }
  auto code_at = [&](size_t pos, size_t len) {
    string code = input.substr(pos, len);
    if (!exact.empty() && pos + len <= exact.size()) {
      for (size_t i = 0; i < len; ++i)
        if (exact[pos + i] != code[i] && code[i] >= 'a' && code[i] <= 'z')
          code[i] = static_cast<char>(code[i] - 'a' + 'A');
    }
    return code;
  };
  Prism& prism = *dict_->prism();
  Table* table = dict_->primary_table().get();
  vector<char> syl_checked(n, 0);
  vector<vector<SyllableId>> syl_at(n);
  auto valid_syl = [&](size_t pos) -> const vector<SyllableId>& {
    if (syl_checked[pos]) return syl_at[pos];
    syl_checked[pos] = 1;
    if (pos + 2 > n || input[pos] == '\'' || input[pos + 1] == '\'') return syl_at[pos];
    int val = 0;
    if (!prism.GetValue(input.substr(pos, 2), &val)) return syl_at[pos];
    for (auto a = prism.QuerySpelling(val); !a.exhausted(); a.Next()) {
      if (!a.properties().is_correction) syl_at[pos].push_back(a.syllable_id());
    }
    return syl_at[pos];
  };
  auto aux_fits = [&](const vector<SyllableId>& syls, const hash_set<uint32_t>& chars) -> bool {
    if (!table) return true;
    for (SyllableId id : syls) {
      for (auto words = table->QueryWords(id); !words.exhausted(); words.Next()) {
        const auto* entry = words.entry();
        if (!entry) continue;
        const string text = table->GetEntryText(*entry);
        const char* p = text.c_str();
        const uint32_t cp = utf8::unchecked::next(p);
        if (cp && *p == '\0' && chars.count(cp)) return true;
      }
    }
    return false;
  };

  struct AuxRuleSpec {
    size_t trimmed_offset;
    string raw_aux;
    const hash_set<uint32_t>* chars;
  };
  struct AuxPlan {
    string trimmed;
    size_t raw_end = 0;
    vector<size_t> raw_to_trimmed;
    vector<AuxRuleSpec> rules;
  };

  const bool has_sep = input.find('\'') != string::npos;
  bool pure_reaches_n = !has_sep && (n % 2 == 0);
  if (pure_reaches_n) {
    for (size_t pos = 0; pos < n; pos += 2) {
      if (valid_syl(pos).empty()) {
        pure_reaches_n = false;
        break;
      }
    }
  }

  vector<AuxPlan> plans;
  bool has_all_four_key_plan = false;
  if (pure_reaches_n) {
    if (n >= 8 && (n % 4 == 0) && n <= 4 * static_cast<size_t>(kMaxAuxPerSentence)) {
      AuxPlan all4;
      all4.raw_end = n;
      all4.raw_to_trimmed.assign(n + 1, string::npos);
      all4.raw_to_trimmed[0] = 0;
      bool all_ok = true;
      for (size_t pos = 0; pos < n; pos += 4) {
        if (explicit_ends.count(pos + 2) || explicit_ends.count(pos + 3) || explicit_ends.count(pos + 4)) {
          all_ok = false;
          break;
        }
        const auto it2 = auto_aux_.find(code_at(pos + 2, 2));
        if (it2 == auto_aux_.end() || it2->second.empty() || !aux_fits(valid_syl(pos), it2->second)) {
          all_ok = false;
          break;
        }
        all4.trimmed.append(input, pos, 2);
        all4.raw_to_trimmed[pos + 2] = all4.trimmed.size();
        all4.raw_to_trimmed[pos + 4] = all4.trimmed.size();
        all4.rules.push_back({all4.trimmed.size(), input.substr(pos + 2, 2), &it2->second});
      }
      if (all_ok && !all4.rules.empty()) {
        has_all_four_key_plan = true;
        plans.push_back(std::move(all4));
      }
    }
    if (n >= 4 && !explicit_ends.count(n) && !explicit_ends.count(n - 2)) {
      const auto found = auto_aux_.find(code_at(n - 2, 2));
      if (found != auto_aux_.end() && !found->second.empty() && aux_fits(valid_syl(n - 4), found->second)) {
        AuxPlan plan;
        plan.trimmed = input.substr(0, n - 2);
        plan.raw_end = n;
        plan.raw_to_trimmed.assign(n + 1, string::npos);
        for (size_t p = 0; p <= n - 2; ++p) plan.raw_to_trimmed[p] = p;
        plan.rules.push_back({n - 2, input.substr(n - 2, 2), &found->second});
        plans.push_back(std::move(plan));
      }
    }
  } else {
    auto build_plans = [&](size_t target_len) {
      constexpr int kInf = 999;
      vector<int> min_aux(target_len + 1, kInf);
      min_aux[target_len] = 0;
      for (size_t pos = target_len; pos-- > 0;) {
        if (input[pos] == '\'') {
          if (pos > 0 && pos + 1 < target_len && input[pos - 1] != '\'')
            min_aux[pos] = min_aux[pos + 1];
          continue;
        }
        const auto& syls = valid_syl(pos);
        if (syls.empty()) continue;
        if (pos + 2 <= target_len && min_aux[pos + 2] < kInf)
          min_aux[pos] = std::min(min_aux[pos], min_aux[pos + 2]);
        const bool locked_by_explicit = explicit_ends.count(pos + 2) != 0;
        if (!locked_by_explicit && pos + 3 <= target_len && input[pos + 2] != '\'' &&
            !explicit_ends.count(pos + 3) && min_aux[pos + 3] < kInf) {
          const auto it1 = auto_aux_.find(code_at(pos + 2, 1));
          if (it1 != auto_aux_.end() && !it1->second.empty() && aux_fits(syls, it1->second))
            min_aux[pos] = std::min(min_aux[pos], 1 + min_aux[pos + 3]);
        }
        if (!locked_by_explicit && pos + 4 <= target_len && input[pos + 2] != '\'' && input[pos + 3] != '\'' &&
            !explicit_ends.count(pos + 3) && !explicit_ends.count(pos + 4) && min_aux[pos + 4] < kInf) {
          const auto it2 = auto_aux_.find(code_at(pos + 2, 2));
          if (it2 != auto_aux_.end() && !it2->second.empty() && aux_fits(syls, it2->second))
            min_aux[pos] = std::min(min_aux[pos], 1 + min_aux[pos + 4]);
        }
      }
      if (min_aux[0] <= 0 || min_aux[0] > kMaxAuxPerSentence) return;
      AuxPlan cur;
      cur.raw_end = target_len;
      cur.raw_to_trimmed.assign(n + 1, string::npos);
      cur.raw_to_trimmed[0] = 0;
      std::function<void(size_t, int)> dfs = [&](size_t pos, int rem_aux) {
        if (plans.size() >= kMaxPlans) return;
        if (pos == target_len) {
          if (rem_aux == 0 && !cur.trimmed.empty() && !cur.rules.empty())
            plans.push_back(cur);
          return;
        }
        if (input[pos] == '\'') {
          if (pos > 0 && pos + 1 < target_len && min_aux[pos + 1] <= rem_aux) {
            const size_t prev = cur.raw_to_trimmed[pos + 1];
            cur.raw_to_trimmed[pos + 1] = cur.trimmed.size();
            dfs(pos + 1, rem_aux);
            cur.raw_to_trimmed[pos + 1] = prev;
          }
          return;
        }
        const auto& syls = valid_syl(pos);
        if (syls.empty()) return;
        // Explore plain 2-key steps first so plans naturally order latest-auxiliary-position first.
        if (pos + 2 <= target_len && min_aux[pos + 2] == rem_aux) {
          const size_t prev2 = cur.raw_to_trimmed[pos + 2];
          cur.trimmed.append(input, pos, 2);
          cur.raw_to_trimmed[pos + 2] = cur.trimmed.size();
          dfs(pos + 2, rem_aux);
          cur.trimmed.resize(cur.trimmed.size() - 2);
          cur.raw_to_trimmed[pos + 2] = prev2;
        }
        const bool locked_by_explicit = explicit_ends.count(pos + 2) != 0;
        if (!locked_by_explicit && rem_aux > 0 && pos + 3 <= target_len && input[pos + 2] != '\'' &&
            !explicit_ends.count(pos + 3) && min_aux[pos + 3] == rem_aux - 1) {
          const auto it1 = auto_aux_.find(code_at(pos + 2, 1));
          if (it1 != auto_aux_.end() && !it1->second.empty() && aux_fits(syls, it1->second)) {
            const size_t prev2 = cur.raw_to_trimmed[pos + 2];
            const size_t prev3 = cur.raw_to_trimmed[pos + 3];
            cur.trimmed.append(input, pos, 2);
            cur.raw_to_trimmed[pos + 2] = cur.trimmed.size();
            cur.raw_to_trimmed[pos + 3] = cur.trimmed.size();
            cur.rules.push_back({cur.trimmed.size(), input.substr(pos + 2, 1), &it1->second});
            dfs(pos + 3, rem_aux - 1);
            cur.rules.pop_back();
            cur.trimmed.resize(cur.trimmed.size() - 2);
            cur.raw_to_trimmed[pos + 2] = prev2;
            cur.raw_to_trimmed[pos + 3] = prev3;
          }
        }
        if (!locked_by_explicit && rem_aux > 0 && pos + 4 <= target_len && input[pos + 2] != '\'' &&
            input[pos + 3] != '\'' && !explicit_ends.count(pos + 3) && !explicit_ends.count(pos + 4) &&
            min_aux[pos + 4] == rem_aux - 1) {
          const auto it2 = auto_aux_.find(code_at(pos + 2, 2));
          if (it2 != auto_aux_.end() && !it2->second.empty() && aux_fits(syls, it2->second)) {
            const size_t prev2 = cur.raw_to_trimmed[pos + 2];
            const size_t prev4 = cur.raw_to_trimmed[pos + 4];
            cur.trimmed.append(input, pos, 2);
            cur.raw_to_trimmed[pos + 2] = cur.trimmed.size();
            cur.raw_to_trimmed[pos + 4] = cur.trimmed.size();
            cur.rules.push_back({cur.trimmed.size(), input.substr(pos + 2, 2), &it2->second});
            dfs(pos + 4, rem_aux - 1);
            cur.rules.pop_back();
            cur.trimmed.resize(cur.trimmed.size() - 2);
            cur.raw_to_trimmed[pos + 2] = prev2;
            cur.raw_to_trimmed[pos + 4] = prev4;
          }
        }
      };
      dfs(0, min_aux[0]);
    };
    build_plans(n);
    if (plans.empty() && n >= 4 && input[n - 1] != '\'') {
      // Mid-typing right after a mid-sentence 1-key aux code (e.g. dep + h before e is typed): keep the
      // resolved prefix stable so the constrained word does not flicker back to unconstrained for one key.
      build_plans(n - 1);
    }
  }
  if (plans.empty()) return plain;

  const double dict_max_weight = AutoAuxTableMaxWeight();
  const double full_aux_weight_floor = dict_max_weight + std::log(0.0005);
  const double common_two_char_keep_first = dict_max_weight + std::log(0.0005);

  struct PlanResult {
    double best_weight = -1e100;
    size_t order = 0;
    vector<an<Candidate>> cands;
  };
  vector<PlanResult> evaluated;
  static const double kFullAuxWeightBoost = std::log(500.0);
  static const double kHalfAuxWeightBoost = std::log(20.0);
  for (size_t idx = 0; idx < plans.size(); ++idx) {
    const auto& plan = plans[idx];
    const size_t trimmed_end = segment.start + plan.trimmed.size();
    const double extra_len = plan.raw_end > plan.trimmed.size()
                                 ? static_cast<double>(plan.raw_end - plan.trimmed.size())
                                 : 0.0;
    auto query = New<CyimeAuxQuery>();
    if (active_aux) {
      for (const auto& er : active_aux->rules) {
        if (er.first && segment.start == 0) {
          query->rules.push_back(er);
        } else if (!er.first && er.offset > segment.start && er.offset <= segment.start + plan.raw_end) {
          const size_t loc = er.offset - segment.start;
          if (loc < plan.raw_to_trimmed.size() && plan.raw_to_trimmed[loc] != string::npos) {
            CyimeAuxQuery::Rule mapped;
            mapped.offset = segment.start + plan.raw_to_trimmed[loc];
            mapped.chars = er.chars;
            query->rules.push_back(std::move(mapped));
          }
        }
      }
    }
    vector<std::pair<size_t, string>> preedit_ins;
    preedit_ins.reserve(plan.rules.size());
    double weight_boost = 0.0;
    bool has_full_two_key_aux = false;
    for (const auto& r : plan.rules) {
      CyimeAuxQuery::Rule rule;
      rule.offset = segment.start + r.trimmed_offset;
      rule.chars = *r.chars;
      query->rules.push_back(std::move(rule));
      preedit_ins.emplace_back(r.trimmed_offset, r.raw_aux);
      if (r.raw_aux.size() >= 2) {
        weight_boost += kFullAuxWeightBoost;
        has_full_two_key_aux = true;
      } else if (r.raw_aux.size() == 1) {
        weight_boost += kHalfAuxWeightBoost;
      }
    }
    // Pass nullptr for corrector so direct sound+shape never matches neighbor-key-corrected syllables
    // that happen to share the same shape code (e.g. gxfk → 括, never corrected 搞).
    auto alt = New<ScriptTranslation>(
        this, nullptr, poet_.get(), plan.trimmed, segment.start, trimmed_end,
        max_sentences_, sentence_cutoff_threshold_, engine_->schema()->config(),
        name_space_ == "translator" ? engine_->context() : nullptr, engine_->schema());
    alt->SetAux(query);
    if (!alt->Evaluate(dict_.get(), enable_user_dict ? user_dict_.get() : NULL)) continue;
    PlanResult res;
    res.order = idx;
    vector<an<Candidate>> fuzzy_cands;
    for (int scanned = 0; static_cast<int>(res.cands.size()) < kAutoAuxCandidates && scanned < 32 && !alt->exhausted();
         ++scanned) {
      auto cand = alt->Peek();
      alt->Next();
      if (!cand || cand->end() != trimmed_end) continue;
      auto phrase = As<Phrase>(cand);
      if (!phrase || phrase->is_predicitve_match() || phrase->code().size() != plan.trimmed.size() / 2) continue;
      if (phrase->correction_marks().find('=') != string::npos) continue;
      const bool is_fuzzy = phrase->fuzzy_spelling();
      double boosted_weight = phrase->weight() + weight_boost;
      if (has_full_two_key_aux && !is_fuzzy && boosted_weight < full_aux_weight_floor) {
        boosted_weight = full_aux_weight_floor + 0.1 * (boosted_weight - full_aux_weight_floor);
      }
      const double boosted_quality = (std::max)(cand->quality(), std::exp(boosted_weight) + initial_quality_ + 1.0);
      const string formatted_preedit = InsertAuxIntoPreedit(phrase->preedit(), preedit_ins);
      phrase->ApplyAutoAux(segment.start + plan.raw_end, is_fuzzy ? 0.0 : extra_len,
                           boosted_weight, boosted_quality, formatted_preedit);
      if (is_fuzzy) {
        if (static_cast<int>(fuzzy_cands.size()) < kAutoAuxCandidates) fuzzy_cands.push_back(cand);
      } else {
        if (res.cands.empty()) res.best_weight = boosted_weight;
        res.cands.push_back(cand);
      }
    }
    for (const auto& fc : fuzzy_cands) {
      if (static_cast<int>(res.cands.size()) >= kAutoAuxCandidates) break;
      if (res.cands.empty()) {
        if (const auto fp = As<Phrase>(fc)) res.best_weight = fp->weight();
      }
      res.cands.push_back(fc);
    }
    if (!res.cands.empty()) evaluated.push_back(std::move(res));
  }
  if (evaluated.empty()) return plain;
  std::stable_sort(evaluated.begin(), evaluated.end(), [](const PlanResult& a, const PlanResult& b) {
    if (std::abs(a.best_weight - b.best_weight) > 1e-6) return a.best_weight > b.best_weight;
    return a.order < b.order;
  });

  auto extra = New<FifoTranslation>();
  int total_taken = 0;
  for (const auto& cand : evaluated.front().cands) {
    if (total_taken >= kAutoAuxCandidates) break;
    extra->Append(cand);
    ++total_taken;
  }
  for (size_t i = 1; i < evaluated.size() && total_taken < kAutoAuxCandidates; ++i) {
    extra->Append(evaluated[i].cands.front());
    ++total_taken;
  }
  if (extra->exhausted()) return plain;
  // When all keys already spell complete ordinary double-pinyin syllables, never let a corrected
  // or fuzzy reading precede an exact sound+shape match; on 4-key single-char 音形 input (n == 4,
  // e.g. hedn → 鹤 vs 喝掉, xnld → 小, dvyc → 对), only a learned or genuinely common 2-char
  // dictionary phrase (measured on the active dictionary's raw entry.weight scale, never a stitched
  // Sentence or low-frequency entry) stays in front.
  auto head = New<FifoTranslation>();
  if (pure_reaches_n && plain && !plain->exhausted()) {
    const auto first = plain->Peek();
    // Consuming all keys through initials (z'da'r → 长大人) is not complete double-pinyin syllables.
    auto word = first ? As<Phrase>(Candidate::GetGenuineCandidate(first)) : nullptr;
    if (word && first->end() == segment.end && !word->is_predicitve_match() &&
        word->type() != "completion" && word->code().size() == n / 2 &&
        word->correction_marks().find('=') == string::npos && !word->fuzzy_spelling()) {
      const auto sent = As<Sentence>(word);
      const bool is_stitched_sentence = sent && sent->size() > 1;
      const double raw_dict_weight =
          (sent && !sent->components().empty()) ? sent->components().front().weight : word->entry().weight;
      const bool learned = word->type() == "user_phrase" || word->entry().commit_count > 0;
      const bool keep_first =
          n > 4 ? (!has_all_four_key_plan || !is_stitched_sentence || learned)
                : (!is_stitched_sentence && (learned || raw_dict_weight >= common_two_char_keep_first));
      if (keep_first) {
        head->Append(first);
        plain->Next();
      }
    }
  }
  auto merged = New<UnionTranslation>();
  *merged += head;
  *merged += extra;
  *merged += plain;
  return New<DistinctTranslation>(merged);
}

int ScriptTranslator::core_word_length() const {
  if (max_word_length_ <= 0) {
    return core_word_length_;
  }
  return (std::min)(core_word_length_, max_word_length_);
}

static bool exceed_upperlimit(int length, int upper_limit) {
  return upper_limit > 0 && length > upper_limit;
}

bool ScriptTranslator::SaveCommitEntry(CommitEntry& commit_entry) {
  if (exceed_upperlimit(commit_entry.Length(), max_word_length())) {
    UpdateElements(commit_entry);
  } else {
    commit_entry.Save();
  }
  return true;
}

bool ScriptTranslator::ConcatenatePhrases(CommitEntry& commit_entry,
                                          const vector<an<Phrase>>& phrases) {
  const int kCoreWordLength = core_word_length();
  const int n = phrases.size();
  for (int i = 0; i < n; ++i) {
    int cur_len = 0;
    int j = i;
    for (; j < n; ++j) {
      commit_entry.AppendPhrase(phrases.at(j));
      cur_len += phrases.at(j)->code().size();
      if (kCoreWordLength <= 0 || cur_len > kCoreWordLength) {
        break;
      }
      SaveCommitEntry(commit_entry);
    }
    if (kCoreWordLength > 0) {
      if (j == i) {
        SaveCommitEntry(commit_entry);
      }
      commit_entry.Clear();
    }
  }
  SaveCommitEntry(commit_entry);
  commit_entry.Clear();

  return true;
}

bool ScriptTranslator::ProcessSegmentOnCommit(CommitEntry& commit_entry,
                                              const Segment& seg) {
  auto phrase =
      As<Phrase>(Candidate::GetGenuineCandidate(seg.GetSelectedCandidate()));
  bool recognized = Language::intelligible(phrase, this);
  if (recognized) {
    queue_.push_back(phrase);
    // CyIME: a candidate picked by hand (not the first one) wins next time (UserDictionary::PreferEntry).
    if (seg.selected_index > 0)
      picked_.push_back(phrase);
  }

  if (!recognized || seg.status >= Segment::kConfirmed) {
    ConcatenatePhrases(commit_entry, queue_);
    queue_.clear();
    if (user_dict_)
      for (const auto& one : picked_)
        user_dict_->PreferEntry(one->entry());
    picked_.clear();
  }

  return true;
}

string ScriptTranslator::FormatPreedit(const string& preedit) {
  constexpr size_t kMemoSize = 4096;
  {
    std::lock_guard<std::mutex> lock(format_memo_mutex_);
    const auto known = preedit_memo_.find(preedit);
    if (known != preedit_memo_.end()) return known->second;
  }
  string result = preedit;
  preedit_formatter_.Apply(&result);
  std::lock_guard<std::mutex> lock(format_memo_mutex_);
  if (preedit_memo_.size() >= kMemoSize) preedit_memo_.clear();
  preedit_memo_.emplace(preedit, result);
  return result;
}

string ScriptTranslator::Spell(const Code& code) {
  constexpr size_t kMemoSize = 4096;
  {
    std::lock_guard<std::mutex> lock(format_memo_mutex_);
    const auto known = spelling_memo_.find(code);
    if (known != spelling_memo_.end()) return known->second;
  }
  string result;
  vector<string> syllables;
  if (!dict_ || !dict_->Decode(code, &syllables) || syllables.empty())
    return result;
  result = boost::algorithm::join(syllables, string(1, delimiters_.at(0)));
  comment_formatter_.Apply(&result);
  std::lock_guard<std::mutex> lock(format_memo_mutex_);
  if (spelling_memo_.size() >= kMemoSize) spelling_memo_.clear();
  spelling_memo_.emplace(code, result);
  return result;
}

string ScriptTranslator::GetPrecedingText(size_t start) const {
  return !contextual_suggestions_ ? string()
         : start > 0 ? engine_->context()->composition().GetTextBefore(start)
                     : engine_->context()->commit_history().latest_text();
}

bool ScriptTranslator::UpdateElements(const CommitEntry& commit_entry) {
  bool update_elements = false;
  // avoid updating single character entries within a phrase which is
  // composed with single characters only
  if (commit_entry.elements.size() > 1) {
    for (const DictEntry* e : commit_entry.elements) {
      if (e->code.size() > 1) {
        update_elements = true;
        break;
      }
    }
  }
  if (update_elements) {
    for (const DictEntry* e : commit_entry.elements) {
      user_dict_->UpdateEntry(*e, 0);
    }
  }
  return true;
}

bool ScriptTranslator::Memorize(const CommitEntry& commit_entry) {
  UpdateElements(commit_entry);
  user_dict_->UpdateEntry(commit_entry, 1);
  return true;
}

// ScriptSyllabifier implementation

Spans ScriptSyllabifier::Syllabify(const Phrase* phrase) {
  Spans result;
  vector<size_t> vertices;
  vertices.push_back(start_);
  const size_t target = std::min(phrase->end() - start_, input_.size());
  SyllabifyTask task{
      phrase->code(), syllable_graph_, target,
      [&](SyllabifyTask* task, size_t depth, size_t current_pos,
          size_t next_pos) { vertices.push_back(start_ + next_pos); },
      [&](SyllabifyTask* task, size_t depth) { vertices.pop_back(); }};
  if (syllabify_dfs(&task, 0, phrase->start() - start_)) {
    if (!vertices.empty() && phrase->end() > start_ + target)
      vertices.back() = phrase->end();
    result.set_vertices(std::move(vertices));
  }
  return result;
}

size_t ScriptSyllabifier::BuildSyllableGraph(Prism& prism) {
  T9IncTimer timer("stage-syllable-graph");
  // 音节图缓存由 translator（每 session 一份）持有；增量准入在
  // Syllabifier 内部判定（纯数字 + 无纠错 + 环境指纹），miss 自动全量。
  SyllableGraphCache* cache = nullptr;
  if (auto* inc = translator_->incremental_state()) {
    if (inc->enabled)
      cache = &inc->syllable_cache;
  }
  const auto consumed = cyime::pinyin_selection::BuildGraph(
      syllabifier_, input_, prism, pinyin_context_, pinyin_schema_, start_,
      &syllable_graph_, cache, &pinyin_constrained_);
  if (pinyin_constrained_) {
    // This must precede Lookup/MakeSentence: old unconstrained buckets must not
    // leak into this selection, or constrained buckets into a later suffix.
    if (auto* inc = translator_->incremental_state()) {
      inc->has_graph = false;
      inc->graph.clear();
      inc->lattice.reset();
    }
  }
  return consumed;
}

bool ScriptSyllabifier::IsCorrection(const Code& code,
                                     size_t code_length, size_t start,
                                     bool ignore_selected) const {
  cyime::pinyin_selection::Lock selected;
  const size_t active = ignore_selected && pinyin_constrained_ && pinyin_context_ &&
      cyime::pinyin_selection::Decode(pinyin_context_->get_property(cyime::pinyin_selection::kProperty), &selected)
      ? cyime::pinyin_selection::ActiveSpans(selected, pinyin_context_->caret_pos()) : 0;
  vector<bool> path_attributes;
  path_attributes.reserve(8);

  SyllabifyTask task{
      code, syllable_graph_, code_length,
      // push
      [&](SyllabifyTask* task, size_t depth, size_t current_pos,
          size_t next_pos) {
        auto id = task->code[depth];

        auto start_iter = syllable_graph_.edges.find(current_pos);
        if (start_iter != syllable_graph_.edges.end()) {
          auto end_iter = start_iter->second.find(next_pos);
          if (end_iter != start_iter->second.end()) {
            auto prop_iter = end_iter->second.find(id);
            if (prop_iter != end_iter->second.end()) {
              bool corrected = prop_iter->second.is_correction;
              if (corrected && active) {
                for (size_t i = 0; i < active; ++i) {
                  const auto& span = selected.spans[i];
                  if (span.start == start_ + current_pos && span.end <= start_ + next_pos &&
                      span.syllable == id) { corrected = false; break; }
                }
              }
              path_attributes.push_back(corrected);
              return;
            }
          }
        }
        // edge not found
        path_attributes.push_back(false);
      },
      // pop
      [&](SyllabifyTask* task, size_t depth) { path_attributes.pop_back(); }};

  if (syllabify_dfs(&task, 0, start)) {
    for (bool is_correction : path_attributes) {
      if (is_correction)
        return true;
    }
  }
  return false;
}

bool ScriptSyllabifier::HasDoubledLetterIn(size_t start, size_t end) const {
  if (!doubled_scanned_) {
    doubled_scanned_ = true;
    for (const auto& from : syllable_graph_.edges)
      for (const auto& to : from.second)
        for (const auto& spelling : to.second)
          if (spelling.second.cyime_doubled || spelling.second.cyime_merged_tail) {
            doubled_edges_.emplace_back(from.first, to.first);
            break;
          }
  }
  return std::any_of(doubled_edges_.begin(), doubled_edges_.end(),
                     [&](const auto& edge) { return edge.first >= start && edge.second <= end; });
}

string ScriptSyllabifier::CorrectionMarks(const Phrase* phrase) {
  struct Step { size_t from, to; SyllableId id; bool corrected; };
  vector<Step> path;
  const Code code = phrase->matching_code();
  SyllabifyTask task{
      code, syllable_graph_, std::min(phrase->end() - start_, input_.size()),
      [&](SyllabifyTask* task, size_t depth, size_t current_pos, size_t next_pos) {
        bool corrected = false;
        auto from = syllable_graph_.edges.find(current_pos);
        if (from != syllable_graph_.edges.end()) {
          auto to = from->second.find(next_pos);
          if (to != from->second.end()) {
            auto spelling = to->second.find(task->code[depth]);
            corrected = spelling != to->second.end() && spelling->second.is_correction;
          }
        }
        path.push_back({current_pos, next_pos, task->code[depth], corrected});
      },
      [&](SyllabifyTask* task, size_t depth) { path.pop_back(); }};
  if (!syllabify_dfs(&task, 0, phrase->start() - start_) ||
      std::none_of(path.begin(), path.end(), [](const Step& s) { return s.corrected; }))
    return string();
  Dictionary* dict = translator_->dict();
  string marks;
  for (const auto& step : path) {
    string typed = input_.substr(step.from, step.to - step.from);
    while (!typed.empty() && translator_->delimiters().find(typed.back()) != string::npos)
      typed.pop_back();
    if (!marks.empty()) marks += ' ';
    marks += typed;
    if (!step.corrected || !dict) continue;
    Code syllable;
    syllable.push_back(step.id);
    vector<string> correct;
    if (dict->Decode(syllable, &correct) && !correct.empty())
      marks += '=' + correct.front();
  }
  return marks;
}

// Whether code[depth..] reads over the graph from pos to target without a corrected spelling and, unless
// [fuzzy_ok], without a fuzzy spelling. [plain] says which spellings count as typed even through a fuzzy rule.
// CyIME (2026-11-29): a corrected edge never counts as typed: tudouzi read 土豆汁 as tu + do + uzi (zhi through a
// correction) and so not as fuzzy, and it led 土豆子 with z/zh on.
static bool reads_without_fuzzy(const Code& code, size_t depth, const SyllableGraph& graph,
                                size_t pos, size_t target, const function<bool(SyllableId, size_t, size_t)>& plain,
                                bool fuzzy_ok = false) {
  if (depth == code.size())
    return pos == target;
  auto from = graph.edges.find(pos);
  if (from == graph.edges.end())
    return false;
  for (const auto& to : from->second) {
    if (to.first > target)
      continue;
    auto spelling = to.second.find(code[depth]);
    if (spelling != to.second.end() && !spelling->second.is_correction &&
        (fuzzy_ok || spelling->second.type != kFuzzySpelling || plain(code[depth], pos, to.first)) &&
        reads_without_fuzzy(code, depth + 1, graph, to.first, target, plain, fuzzy_ok))
      return true;
  }
  return false;
}

bool ScriptSyllabifier::UsesFuzzySpelling(const Phrase* phrase) {
  const Code code = phrase->matching_code();
  if (code.empty() || phrase->start() < start_)
    return false;
  const size_t from = phrase->start() - start_, to = std::min(phrase->end() - start_, input_.size());
  // The scheme's own nu for nv (女) is how ü is typed, not a fuzzy sound: it stays as typed.
  Dictionary* dict = translator_->dict();
  auto plain = [&](SyllableId id, size_t begin, size_t end) {
    Code syllable;
    syllable.push_back(id);
    vector<string> spelling;
    if (!dict || !dict->Decode(syllable, &spelling) || spelling.empty() ||
        spelling.front().find('v') == string::npos)
      return false;
    string typed = input_.substr(begin, end - begin), u = spelling.front();
    while (!typed.empty() && translator_->delimiters().find(typed.back()) != string::npos)
      typed.pop_back();
    std::replace(u.begin(), u.end(), 'v', 'u');
    return typed == u;
  };
  // Read as typed: not fuzzy. Read only through a correction: a corrected word, not a fuzzy one.
  return !reads_without_fuzzy(code, 0, syllable_graph_, from, to, plain) &&
         reads_without_fuzzy(code, 0, syllable_graph_, from, to, plain, true);
}

// CyIME (2026-11-29): DictEntry::quality_len credits only the first three syllables of a word typed in letters, so
// a four-syllable word spelt out key by key (卫戊部队 for weiwubudui) did not count as typed in full and a corrected
// or fuzzy reading (为数不多) kept first place over it.
bool ScriptSyllabifier::SpeltInFull(const Phrase* phrase) {
  if (!phrase->is_exact_match() || phrase->start() < start_)
    return false;
  const Code code = phrase->matching_code();
  if (code.empty())
    return false;
  const size_t target = std::min(phrase->end() - start_, input_.size());
  std::function<bool(size_t, size_t)> walk = [&](size_t depth, size_t pos) -> bool {
    if (depth == code.size())
      return pos == target;
    auto from = syllable_graph_.edges.find(pos);
    if (from == syllable_graph_.edges.end())
      return false;
    for (const auto& to : from->second) {
      if (to.first > target)
        continue;
      auto spelling = to.second.find(code[depth]);
      if (spelling != to.second.end() && !spelling->second.is_correction &&
          spelling->second.type == kNormalSpelling && walk(depth + 1, to.first))
        return true;
    }
    return false;
  };
  return walk(0, phrase->start() - start_);
}

bool ScriptSyllabifier::UsesDoubledLetter(const Code& code, size_t code_length, size_t start, bool extra_too) const {
  vector<bool> path;
  SyllabifyTask task{
      code, syllable_graph_, code_length,
      [&](SyllabifyTask* task, size_t depth, size_t current_pos, size_t next_pos) {
        bool doubled = false;
        auto from = syllable_graph_.edges.find(current_pos);
        if (from != syllable_graph_.edges.end()) {
          auto to = from->second.find(next_pos);
          if (to != from->second.end()) {
            auto spelling = to->second.find(task->code[depth]);
            // Also the initial reading of a final merged 14-key key: kept out of sentences the same way.
            doubled = spelling != to->second.end() &&
                      ((spelling->second.cyime_doubled && (extra_too || !spelling->second.cyime_extra)) ||
                       spelling->second.cyime_merged_tail);
          }
        }
        path.push_back(doubled);
      },
      [&](SyllabifyTask* task, size_t depth) { path.pop_back(); }};
  return syllabify_dfs(&task, 0, start) && std::find(path.begin(), path.end(), true) != path.end();
}

string ScriptSyllabifier::GetPreeditString(const Phrase& cand) const {
  const auto& delimiters = translator_->delimiters();
  std::stack<size_t> lengths;
  string output;
  SyllabifyTask task{cand.matching_code(), syllable_graph_, cand.end() - start_,
                     [&](SyllabifyTask* task, size_t depth, size_t current_pos,
                         size_t next_pos) {
                       size_t len = output.length();
                       if (depth > 0 && len > 0 &&
                           delimiters.find(output[len - 1]) == string::npos) {
                         output += delimiters.at(0);
                       }
                       output +=
                           input_.substr(current_pos, next_pos - current_pos);
                       lengths.push(len);
                     },
                     [&](SyllabifyTask* task, size_t depth) {
                       output.resize(lengths.top());
                       lengths.pop();
                     }};
  if (syllabify_dfs(&task, 0, cand.start() - start_)) {
    return translator_->FormatPreedit(output);
  } else {
    return string();
  }
}

string ScriptSyllabifier::GetOriginalSpelling(const Phrase& cand) const {
  if (translator_ &&
      static_cast<int>(cand.code().size()) <= translator_->spelling_hints()) {
    return translator_->Spell(cand.code());
  }
  return string();
}

template <class Ptr, class Iter>
static bool has_exact_match_phrase(Ptr ptr, Iter iter, size_t consumed) {
  return ptr && iter != ptr->rend() && iter->first == consumed && !iter->second.exhausted() &&
         iter->second.Peek()->IsExactMatch();
}

// ScriptTranslation implementation

bool ScriptTranslation::Evaluate(Dictionary* dict, UserDictionary* user_dict) {
  size_t consumed = syllabifier_->BuildSyllableGraph(*dict->prism());
  const auto& syllable_graph = syllabifier_->syllable_graph();
  bool predict_word = translator_->enable_word_completion() &&
                      start_ + consumed == end_of_input_;

  {
    T9IncTimer pos0_timer("stage-eval-pos0");
    phrase_ =
        dict->Lookup(syllable_graph, 0, &translator_->blacklist(),
                     predict_word, 0.0, 0, translator_->complete_short_prefix(),
                     IsT9NumericInput(syllabifier_->input()));
    if (user_dict) {
      const size_t kUnlimitedDepth = 0;
      const size_t kNumSyllablesToPredictWord = 4;
      user_phrase_ =
          user_dict->Lookup(syllable_graph, 0, kUnlimitedDepth,
                            predict_word ? kNumSyllablesToPredictWord : 0);
    }
  }
  if (!phrase_ && !user_phrase_)
    return false;

  if (phrase_)
    phrase_iter_ = phrase_->rbegin();
  if (user_phrase_)
    user_phrase_iter_ = user_phrase_->rbegin();
  if (aux_)
    ApplyAuxToPhrases();

  // The typed letters already spell a whole phrase (zdky: 这都可以): list it
  // before corrected spellings of the same length, which may weigh more, so
  // neither they nor a sentence of frequent single characters displace it. Kept
  // ahead of the corrector lambda so the joint decoder (inserted there) lists them likewise.
  if (enable_correction_ && phrase_ && phrase_iter_ != phrase_->rend() &&
      phrase_iter_->first == consumed && !phrase_iter_->second.exhausted() &&
      syllabifier_->IsCorrection(phrase_iter_->second.Peek()->code, consumed)) {
    phrase_iter_->second.PreferCodes([this, consumed](const Code& code) {
      return !syllabifier_->IsCorrection(code, consumed);
    });
  }
  // CyIME: whether the code reads the whole input with the final g added (Corrector::CorrectsFinalG; yianzhuan:
  // yi an zhuang) and without any other correction.
  auto reads_final_g = [this, dict, consumed](const Code& code) {
    const string& typed = syllabifier_->input();
    vector<string> syllables;
    if (code.empty() || !dict->Decode(code, &syllables) || syllables.size() != code.size())
      return false;
    const string& last = syllables.back();
    if (last.size() < 3 || last.back() != 'g')
      return false;
    const size_t tail = last.size() - 1;  // letters typed for the last syllable
    return consumed >= tail && consumed <= typed.size() &&
           typed.compare(consumed - tail, tail, last, 0, tail) == 0 &&
           (code.size() == 1 ? consumed == tail
                             : !syllabifier_->IsCorrection(Code(code.begin(), code.end() - 1), consumed - tail));
  };
  // With doubled-letter correction on, a corrected whole-input phrase is listed only when it is at
  // least 20 times as common as the typed letters' own best phrase (chengong: 成功 is 9600 times
  // 陈宫); next to a common typed phrase (jinian: 几年, only 2.9 times rarer than 今年) it would be
  // wrong too often. Entry weights carry the correction credibility (0.01), hence 20 * 0.01.
  // A word read with the final g added is always listed (yijin: 已经 is 16 times 一斤, wanshan: 晚上 12 times
  // 完善): the candidate policy places it among the typed words by weight, never first.
  if (enable_correction_ && translator_->doubled_letter_correction() && phrase_ &&
      phrase_iter_ != phrase_->rend() && phrase_iter_->first == consumed &&
      !phrase_iter_->second.exhausted() &&
      !syllabifier_->IsCorrection(phrase_iter_->second.Peek()->code, consumed)) {
    const double typed_best = phrase_iter_->second.Peek()->weight;
    phrase_iter_->second.AddFilter([this, typed_best, consumed, reads_final_g](an<DictEntry> entry) {
      return !syllabifier_->IsCorrection(entry->code, consumed) ||
             entry->weight >= typed_best + std::log(20.0 * 0.01) || reads_final_g(entry->code);
    });
  }
  // The same gate for shorter phrases where a doubled or extra letter can be read: while typing on, a
  // corrected word of that length stays only when the typed letters' best word leads and is 20 times
  // rarer (zhegezenmeyong does not offer 赭褐色, ninabian not 几把剑); without a typed word it is dropped.
  if (enable_correction_ && phrase_) {
    for (auto& bucket : *phrase_) {
      const size_t len = bucket.first;
      if (len >= consumed || bucket.second.exhausted() || !syllabifier_->HasDoubledLetterIn(0, len))
        continue;
      const auto first = bucket.second.Peek();
      const bool typed_first = !syllabifier_->IsCorrection(first->code, len);
      const double typed_best = first->weight;
      bucket.second.AddFilter([this, len, typed_first, typed_best](an<DictEntry> entry) {
        return !syllabifier_->IsCorrection(entry->code, len) ||
               (typed_first && entry->weight >= typed_best + std::log(20.0 * 0.01));
      });
    }
    // A length left with no word goes: the candidate loop expects every bucket it reaches to hold one
    // (an empty one next to a learned phrase of that length crashed on its missing first entry).
    for (auto it = phrase_->begin(); it != phrase_->end();)
      it = it->second.exhausted() ? phrase_->erase(it) : std::next(it);
    phrase_iter_ = phrase_->rbegin();
  }

  // 辅助码 conditions: the joint decoder (and its cache) knows nothing of them; the script sentences below use the
  // filtered word graph (MakeAuxSentences).
  if (t9_joint_ && !aux_) {
    {
      // cyime_rime/t9_joint_decoder.cc
      const an<PhraseSyllabifier> phrase_syllabifier = syllabifier_;
      T9DecodeJoint(T9Query(phrase_syllabifier), *this, &IsT9NumericInput, dict, user_dict, &sentences_);
    }
    ApplyCylmSentence(dict);
    return !CheckEmpty();
  }

  // CyIME: a whole-input phrase read through the initial of a final merged 14-key key (ZGUAGABGA: 猪上树)
  // goes behind phrases of the typed syllables and does not stop sentence making (智商啊 stays first),
  // as a corrected one does.
  // With the word model such a word still goes first when far more likely (t9/merged_tail_word_margin: 都是, not 都啊).
  an<DictEntry> merged_tail_word;
  if (phrase_ && phrase_iter_ != phrase_->rend() && phrase_iter_->first == consumed &&
      !phrase_iter_->second.exhausted() && syllabifier_->HasDoubledLetterIn(0, consumed) &&
      syllabifier_->UsesDoubledLetter(phrase_iter_->second.Peek()->code, consumed)) {
    // A corrected word (14-key neighbour correction, translator/cyime_merged_key_neighbors) never leads this way:
    // the tail-word margin is small, and TUBGGAUBAOCUB read 永远都不能 through four corrected keys before 应该保存.
    const auto tail_word = phrase_iter_->second.Peek();
    if (!enable_correction_ || !syllabifier_->IsCorrection(tail_word->code, consumed))
      merged_tail_word = tail_word;
    phrase_iter_->second.PreferCodes([this, consumed](const Code& code) {
      return !syllabifier_->UsesDoubledLetter(code, consumed);
    });
  }
  auto is_correction_match = [&](auto& iter_pair, size_t len) {
    if (iter_pair.first != len || iter_pair.second.exhausted())
      return false;
    const Code& code = iter_pair.second.Peek()->code;
    return syllabifier_->IsCorrection(code, len) ||
           (syllabifier_->HasDoubledLetterIn(0, len) && syllabifier_->UsesDoubledLetter(code, len));
  };

  bool has_reliable_phrase =
      has_exact_match_phrase(phrase_, phrase_iter_, consumed) &&
      !is_correction_match(*phrase_iter_, consumed);
  // CyIME (2026-11-29): a whole-input word read only through a fuzzy spelling (模糊音: 不出京 for buchujin) does not
  // stop sentence making when no word reads the letters as typed: the sentence of the typed letters (不出金) comes
  // first and the fuzzy word follows it, as a fuzzy word follows a typed one (candidate_policy). Only on the scheme's
  // own translator: on a helper prism (cyime_omission, read after a pause) every reading is a correction that does not
  // count as one, so the whole word (haihi: 还是) lost to sentences of the typed letters and left the menu.
  if (has_reliable_phrase && translator_->scheme_translator()) {
    auto fuzzy = [&](const an<DictEntry>& entry) {
      Phrase probe(translator_->language(), "phrase", start_, start_ + consumed, entry);
      return syllabifier_->UsesFuzzySpelling(&probe);
    };
    DictEntryIterator& words = phrase_iter_->second;
    if (fuzzy(words.Peek())) {
      has_reliable_phrase = static_cast<bool>(words.PeekCode([&](const Code& code) {
        if (syllabifier_->IsCorrection(code, consumed)) return false;
        auto entry = New<DictEntry>();
        entry->code = code;
        return !fuzzy(entry);
      }));
    }
  }
  // CyIME: the best dictionary word that reads the whole input with the final g added (yianzhuan: 已安装, see
  // Corrector::CorrectsFinalG) and no other correction. It follows the sentence of the typed letters (一按转) unless
  // the word model finds it far more likely (t9/final_g_word_margin, see below). Words through other corrections
  // are not compared: with neighbour-key readings 1753 of 68843 correctly typed phrases lost first place at
  // margin 3 (buxuyuan 不许愿 to 不喜欢, zaipushang 再铺上 to 在路上).
  an<DictEntry> final_g_word;
  if (t9_final_g_word_margin_ > 0 && !merged_tail_word && !has_reliable_phrase &&
      has_exact_match_phrase(phrase_, phrase_iter_, consumed) &&
      syllabifier_->IsCorrection(phrase_iter_->second.Peek()->code, consumed)) {
    // A word through another correction may come before it (ninen: 你们 by a neighbour key, then 你能).
    final_g_word = phrase_iter_->second.PeekCode(reads_final_g);
  }

  const bool has_full_user_phrase = has_exact_match_phrase(user_phrase_, user_phrase_iter_, consumed);
  bool has_reliable_user_phrase =
      has_full_user_phrase && !is_correction_match(*user_phrase_iter_, consumed);

  bool has_at_least_two_syllables = syllable_graph.edges.size() >= 2;
  DLOG(INFO) << "consumed: " << consumed
             << ", has_reliable_phrase: " << has_reliable_phrase
             << ", has_reliable_user_phrase: " << has_reliable_user_phrase
             << ", has_at_least_two_syllables: " << has_at_least_two_syllables;
  // make sentences when there is no exact-matching phrase candidate
  // CyIME: input typed as initials only (wmjs) nearly always has a dictionary word with those initials, so no sentence
  // was made and a combination the dictionary lacks (我们就是) could not appear. With t9/initials_choices the n-best
  // is made there too; whole words are part of it, and T9RescoreSentences orders it by the computed score.
  initials_ranked_ = false;
  initials_first_.clear();
  const bool initials_choice = t9_sentence_rescore_ && t9_initials_choices_ > 0 && t9_ngram_ &&
      !t9_rescore_keys_per_syllable_ && !has_reliable_user_phrase && T9InitialsOnly(syllabifier_->input());
  // CyIME (2026-11-26): a learned phrase that reads the whole input stopped sentence making, so once any sentence had
  // been committed for these letters, even by a slip, the sentence the word model prefers was not offered at all
  // (shimianfeidema after one commit of 石棉肺的吗: 是免费的吗 was gone, and fresh-dictionary replays never see it).
  // The sentences are made as without the learned phrase; the learned phrase keeps the first place and the first
  // sentence follows it when it reads otherwise (below). Letters typed as initials only keep their learned words alone.
  learned_first_ = false;
  const bool behind_learned = has_at_least_two_syllables && !has_reliable_phrase && has_reliable_user_phrase &&
      !initials_choice && (t9_rescore_keys_per_syllable_ || !T9InitialsOnly(syllabifier_->input()));
  if (has_at_least_two_syllables && ((!has_reliable_phrase &&
      !has_reliable_user_phrase) || initials_choice || behind_learned)) {
    if (max_sentences_ > 1)
      sentences_ = MakeSentences(dict, user_dict);
    else if (max_sentences_) {
      auto sentence = MakeSentence(dict, user_dict);
      if (sentence)
        sentences_ = {sentence};
      else
        sentences_.clear();
    }
  }

  const an<Sentence> rime_best = sentences_.empty() ? nullptr : sentences_.front();
  // CyIME: the sentences beyond translator/max_sentences (sentence_short_max_sentences, sentence_other_prefixes) are
  // there for the choice among typed readings. A corrected one among them is dropped, so the rules that let a
  // correction lead see the same sentences as before (mianfe: 没看的, two neighbour keys, came in with the eight
  // and led 免费而; 免费 fell from 6th place to 26th).
  if (enable_correction_ && max_sentences_ > 1 && sentences_.size() > static_cast<size_t>(max_sentences_)) {
    sentences_.erase(std::remove_if(sentences_.begin() + max_sentences_, sentences_.end(),
        [&](const an<Sentence>& sentence) {
          return syllabifier_->IsCorrection(sentence->code(), sentence->end() - start_);
        }), sentences_.end());
  }
  // A corrected learned phrase can win the general sentence beam even when
  // every typed syllable is valid. Reserve the original-spelling sentence;
  // keep corrected alternatives, so correction remains available for typos.
  if (exact_sentence_) {
    sentences_.erase(std::remove_if(sentences_.begin(), sentences_.end(),
        [&](const auto& sentence) { return sentence->text() == exact_sentence_->text(); }),
        sentences_.end());
    sentences_.push_front(exact_sentence_);
  }
  // With doubled-letter correction on, a lone corrected sentence is checked too: the typed reading keeps
  // the first place (aniu: 阿牛, not the corrected 按钮).
  const bool lone_correction = translator_->doubled_letter_correction() && sentences_.size() == 1 &&
      enable_correction_ && syllabifier_->IsCorrection(sentences_.front()->code(), sentences_.front()->end() - start_);
  if (initials_choice && !sentences_.empty()) {
    // CyIME (t9/initials_choices): MakeSentences leaves whole-input words to the phrase list. The leading ones join
    // the sentences as one-word sentences, weighed as the poet would, so both are ordered by one score.
    constexpr size_t kWholeWords = 24;
    const auto whole = dict->Lookup(syllable_graph, 0, &translator_->blacklist(), false, 0.0, 0,
                                    translator_->complete_short_prefix(), false);
    if (whole && whole->find(consumed) != whole->end()) {
      const string preceding = translator_->GetPrecedingText(start_);
      DictEntryIterator& words = whole->find(consumed)->second;
      for (size_t taken = 0; taken < kWholeWords && !words.exhausted(); words.Next()) {
        const auto entry = words.Peek();
        if (enable_correction_ && syllabifier_->IsCorrection(entry->code, consumed)) continue;
        if (++taken == 1) initials_first_ = entry->text;  // the dictionary's first word with these initials
        auto word = New<Sentence>(translator_->language());
        word->Extend(*entry, consumed, poet_->WordWeight(*entry, preceding));
        word->Offset(start_);
        word->set_syllabifier(syllabifier_);
        // The same text made of shorter words (就 + 是) gives way to the dictionary word (就是).
        const auto same = std::find_if(sentences_.begin(), sentences_.end(),
                                       [&](const auto& sentence) { return sentence->text() == entry->text; });
        if (same == sentences_.end()) sentences_.push_back(word);
        else if ((*same)->size() > 1 || (*same)->weight() < word->weight()) *same = word;
      }
    }
  }
  // CyIME (t9/slip_whole_words, 14 keys): a key covers two letters, so a slip onto the next key still reads as a
  // sentence of the typed letters (TAUDAJE: 太大可) and the word meant is a corrected dictionary word (太大了) that
  // never enters the n-best, which holds typed sentences only. The best corrected word for all the keys joins the
  // sentences as a one-word sentence, and the slip rule (t9/slip_correction_margin) weighs it against the typed
  // choice with the word model. When the keys spell a word as typed no sentence is made and nothing changes.
  if (t9_slip_whole_words_ && t9_sentence_rescore_ && t9_ngram_ && enable_correction_ && !sentences_.empty() &&
      t9_slip_correction_margin_ > 0) {
    const auto whole = dict->Lookup(syllable_graph, 0, &translator_->blacklist(), false, 0.0, 0,
                                    translator_->complete_short_prefix(), false);
    if (whole && whole->find(consumed) != whole->end()) {
      DictEntryIterator& words = whole->find(consumed)->second;
      for (size_t looked = 0; looked < 8 && !words.exhausted(); ++looked, words.Next()) {
        const auto entry = words.Peek();
        if (!syllabifier_->IsCorrection(entry->code, consumed)) continue;
        const bool listed = std::any_of(sentences_.begin(), sentences_.end(),
                                        [&](const auto& sentence) { return sentence->text() == entry->text; });
        if (!listed) {
          auto word = New<Sentence>(translator_->language());
          word->Extend(*entry, consumed, poet_->WordWeight(*entry, translator_->GetPrecedingText(start_)));
          word->Offset(start_);
          word->set_syllabifier(syllabifier_);
          sentences_.push_back(word);
        }
        break;
      }
    }
    // The same for a sentence of several words (TAUDUJE: 太低了 against 态度可): Rime's n-best drops corrected
    // sentences, each corrected word paying the corrector's credibility (t9/correction_penalty, ln 0.01). The words
    // of the sentence graph are made into sentences once more with that paid back, and the best two corrected ones
    // join the comparison; the slip rule still charges t9/slip_correction_margin for every corrected syllable.
    if (t9_sentence_graph_ && poet_) {
      WordGraph lifted;
      bool any = false;
      for (const auto& from : *t9_sentence_graph_)
        for (const auto& to : from.second) {
          auto& bucket = lifted[from.first][to.first];
          bucket.reserve(to.second.size());
          for (const auto& entry : to.second) {
            if (!syllabifier_->IsCorrection(entry->code, to.first, from.first)) {
              bucket.push_back(entry);
              continue;
            }
            auto paid = New<DictEntry>(*entry);
            paid->weight -= t9_correction_penalty_;
            bucket.push_back(paid);
            any = true;
          }
        }
      if (any) {
        auto made = poet_->MakeSentences(lifted, syllable_graph.interpreted_length,
                                         translator_->GetPrecedingText(start_), 4, sentence_cutoff_threshold_);
        size_t added = 0;
        for (auto& sentence : made) {
          sentence->Offset(start_);
          sentence->set_syllabifier(syllabifier_);
          if (!syllabifier_->IsCorrection(sentence->code(), sentence->end() - start_)) continue;
          if (std::any_of(sentences_.begin(), sentences_.end(),
                          [&](const auto& listed) { return listed->text() == sentence->text(); })) continue;
          sentences_.push_back(sentence);
          if (++added == 2) break;
        }
      }
    }
  }
  // CyIME (t9/model_sentences): Rime's n-best above is made from the first dictionary word of every span
  // (EnrollEntries) and ordered by dictionary weights alone, so the sentence the word model would choose is often not
  // in it (14 keys, JUABOABDEGAODUJETUZUJUTUAO: 键盘的高度课题组几条, never 键盘的高度可以自己调). The joint decoder
  // builds sentences with the word model; those typed out in full join the comparison as a list of their own, weighed
  // as the poet weighs a sentence of those words, and T9RescoreSentences puts the best of them first only when it
  // beats the typed choice by the one score it already uses; the typed choice then follows it. With
  // t9/model_sentences_on_pause this is done only in the refresh after a pause (RefineOmission), never while keys
  // arrive, and never on a helper prism. Input typed as initials only keeps its own path (t9/initials_choices), and
  // where no sentence was made (a dictionary word reads the whole input) nothing is added.
  deque<an<Sentence>> model_built;
  vector<int> built_fuzzy;   // beside model_built: how many of each one's syllables are fuzzy (paid in the comparison)
  if (t9_model_sentences_ > 0 && t9_sentence_rescore_ && t9_ngram_ && !initials_choice && !sentences_.empty() &&
      translator_->scheme_translator() && (!t9_model_sentences_on_pause_ || T9RefiningSentences())) {
    const size_t whole_end = sentences_.front()->end();
    // t9/model_sentences_fuzzy_penalty: sentences through fuzzy syllables (模糊音) join too, paying for them (below).
    const bool fuzzy = t9_model_sentences_fuzzy_penalty_ >= 0;
    // Only sentences typed out in full join (below). Where the letters cannot be read through from the first to the
    // last by normal spellings at all (a slip, a key left out), no sentence can be, so the decoder is not run: the
    // same result without its cost, which is highest on exactly those inputs (many corrected readings to weigh).
    // With fuzzy sentences joining, fuzzy spellings count as reading through as well.
    bool readable = false;
    {
      const size_t target = whole_end - start_;
      std::set<size_t> reached{0};
      for (const auto& index : syllable_graph.indices) {
        if (!reached.count(index.first)) continue;
        for (const auto& spellings : index.second)
          for (const SpellingProperties* props : spellings.second)
            if ((props->type == kNormalSpelling || (fuzzy && props->type == kFuzzySpelling)) && !props->is_correction &&
                props->end_pos <= target)
              reached.insert(props->end_pos);
      }
      readable = reached.count(target) > 0;
    }
    deque<an<Sentence>> built;
    if (readable) {
      const an<PhraseSyllabifier> phrase_syllabifier = syllabifier_;
      T9DecodeJoint(T9Query(phrase_syllabifier), *this, &IsT9NumericInput, dict, user_dict, &built);
    }
    const string preceding = translator_->GetPrecedingText(start_);
    // A word the sentence graph does not hold for its letters is a lower dictionary word of them (EnrollEntries keeps
    // the first one): like the second word let in by translator/sentence_near_homophone_margin (which counts as one
    // here too), the sentence pays t9/near_homophone_penalty for it and, when it leads, the typed choice follows it
    // (T9RescoreSentences).
    auto first_choice = [&](size_t from, size_t to, const string& text) {
      if (!t9_sentence_graph_) return true;
      const auto row = t9_sentence_graph_->find(from);
      if (row == t9_sentence_graph_->end()) return false;
      const auto bucket = row->second.find(to);
      return bucket != row->second.end() &&
             std::any_of(bucket->second.begin(), bucket->second.end(),
                         [&](const auto& entry) { return entry->text == text && !entry->near_homophone; });
    };
    // How many of a word's syllables the letters from `at` to `to` spell only through a fuzzy spelling: 0 when they
    // are all normal spellings of them, -1 when they cannot be spelt (fuzzy spellings counting only with `fuzzy`).
    // (DictEntry::quality_len counts only the first three syllables of a word typed in letters, so it cannot tell.)
    std::function<int(const Code&, size_t, size_t, size_t)> spelt = [&](const Code& code, size_t depth, size_t at,
                                                                        size_t to) -> int {
      if (depth == code.size()) return at == to ? 0 : -1;
      const auto index = syllable_graph.indices.find(at);
      if (index == syllable_graph.indices.end()) return -1;
      const auto spellings = index->second.find(code[depth]);
      if (spellings == index->second.end()) return -1;
      int fewest = -1;
      for (const SpellingProperties* props : spellings->second) {
        const int near = props->type == kFuzzySpelling ? 1 : 0;
        if ((props->type != kNormalSpelling && !(fuzzy && near)) || props->is_correction || props->end_pos > to)
          continue;
        const int rest = spelt(code, depth + 1, props->end_pos, to);
        if (rest >= 0 && (fewest < 0 || rest + near < fewest)) fewest = rest + near;
        if (fewest == 0) break;
      }
      return fewest;
    };
    int added = 0, fuzzy_added = 0;
    for (const auto& made : built) {
      if (added >= t9_model_sentences_ && (!fuzzy || fuzzy_added >= t9_model_sentences_)) break;
      const auto& words = made->components();
      const auto& lengths = made->word_lengths();
      // One word for the whole input belongs to the phrase list, as in MakeSentences.
      if (words.size() < 2 || lengths.size() != words.size() || made->end() != whole_end) continue;
      // Only sentences typed out in full join: a syllable read by its initial, a completed or corrected one keeps its
      // own paths and margins (14 keys: 智商啊 stays before 智商是, t9/merged_tail_word_margin). One read through a
      // fuzzy spelling joins only with t9/model_sentences_fuzzy_penalty, on places of its own (sharing them, a fuzzy
      // sentence ahead in the decoder's order would push a typed one out), paying that for each such syllable; when
      // one leads, the sentence that leads without them follows it (T9RescoreSentences). 2026-11-24: before, with
      // fuzzy pinyin on, 14 keys rebuilt no accent typo after a pause and kept 77-79% of such sentences right, the
      // other layouts 95-98%.
      int near = 0;
      for (size_t i = 0, from = 0; near >= 0 && i < words.size(); from += lengths[i], ++i) {
        const int fuzzy_syllables = spelt(words[i].code, 0, from, from + lengths[i]);
        near = fuzzy_syllables < 0 ? -1 : near + fuzzy_syllables;
      }
      if (near < 0 || (near == 0 ? added >= t9_model_sentences_ : fuzzy_added >= t9_model_sentences_)) continue;
      auto same = [&](const auto& listed) { return listed->text() == made->text(); };
      if (std::any_of(sentences_.begin(), sentences_.end(), same) ||
          std::any_of(model_built.begin(), model_built.end(), same)) continue;
      auto sentence = New<Sentence>(translator_->language());
      size_t stop = 0;
      double weight = 0;
      string context = preceding;
      for (size_t i = 0; i < words.size(); ++i) {
        const size_t from = stop;
        stop += lengths[i];
        const bool rear = i + 1 == words.size();
        DictEntry word = words[i];
        word.near_homophone = !first_choice(from, stop, word.text);
        weight += poet_->WordWeight(word, context) - poet_->PositionAdjust(word.text, true, true) +
                  poet_->PositionAdjust(word.text, i == 0, rear);
        sentence->Extend(word, stop, weight);
        context = word.text;
      }
      sentence->Offset(start_);
      sentence->set_syllabifier(syllabifier_);
      model_built.push_back(sentence);
      built_fuzzy.push_back(near);
      ++(near ? fuzzy_added : added);
    }
  }
  bool stray_decided = false;
  T9KvRescoreOptions kv_opts;
  const T9KvRescoreOptions* kv_ptr = nullptr;
  if (!t9_sentence_model_.empty() && T9UsesKvScorer(t9_sentence_model_)) {
    kv_opts.model = t9_sentence_model_;
    kv_opts.weight = t9_sentence_weight_;
    kv_opts.margin = t9_sentence_margin_;
    kv_opts.min_syllables = t9_sentence_min_syllables_;
    kv_opts.max_candidates = t9_sentence_max_candidates_;
    kv_opts.use_context = t9_sentence_use_context_;
    kv_ptr = &kv_opts;
  }
  if (t9_sentence_rescore_ && (sentences_.size() > 1 || lone_correction || (initials_choice && !sentences_.empty()) ||
                              !model_built.empty())) {
    // cyime_rime/t9_sentence_rescore.cc
    const an<PhraseSyllabifier> phrase_syllabifier = syllabifier_;
    T9RescoreSentences(T9Query(phrase_syllabifier), t9_ngram_.get(), t9_ngram_sentence_start_, t9_rescore_keys_per_syllable_, t9_rescore_rime_weight_, t9_tail_correction_margin_, t9_slip_correction_margin_, t9_initials_choices_,
                       initials_choice ? t9_initials_lead_margin_ : 0.0, initials_first_, t9_near_homophone_penalty_, poet_,
                       t9_sentence_graph_, SentencesToMake(), sentence_cutoff_threshold_, exact_sentence_, rime_best,
                       &sentences_, t9_slip_whole_words_, t9_menu_sentences_ > 1 ? &menu_runners_up_ : nullptr,
                       model_built.empty() ? nullptr : &model_built, t9_model_sentences_rime_weight_,
                       &stray_decided, &built_fuzzy, std::max(0.0, t9_model_sentences_fuzzy_penalty_), t9_left_context_, t9_context_weight_, kv_ptr);
    initials_ranked_ = initials_choice;
  }
  // With stray initials (Syllabifier::MarkStrayInitials) the typed reading only stands through initials weighed as
  // slips: Rime's best sentence leads when it is a correction (zhe'b'zhe'b'g: 真正, not 这般这般供), the typed one follows.
  auto corrected = [&](const an<Sentence>& sentence) {
    return syllabifier_->IsCorrection(sentence->code(), sentence->end() - start_);
  };
  // Input typed as initials only has its order from the computed score (t9/initials_choices).
  // Not with t9/slip_whole_words (14 keys), where a corrected sentence leads only by t9/slip_correction_margin, nor
  // where the rescoring already weighed the corrected sentence against the typed one (t9/stray_correction_margin).
  if (!initials_ranked_ && !t9_slip_whole_words_ && !stray_decided && syllable_graph.cyime_stray_initials && rime_best &&
      enable_correction_ && !sentences_.empty() &&
      !corrected(sentences_.front()) && corrected(rime_best)) {
    sentences_.erase(std::remove(sentences_.begin(), sentences_.end(), rime_best), sentences_.end());
    sentences_.push_front(rime_best);
  }
  if (merged_tail_word && t9_merged_tail_word_margin_ > 0) {
    // cyime_rime/t9_sentence_rescore.cc
    const an<PhraseSyllabifier> phrase_syllabifier = syllabifier_;
    T9PreferMergedTailWord(T9Query(phrase_syllabifier), t9_ngram_.get(), t9_merged_tail_word_margin_,
                           merged_tail_word, &sentences_);
  }
  // The final-g word against the sentence of the typed letters, by the word model alone: 已安装 (ln P -14.8) leads
  // 一按转 (-22.2) at any margin up to 7.4. Dictionary weights are not compared: on 2026-11-08 that put corrections
  // over 35 of 3158 correctly typed clauses. Where the first sentence is itself a correction (kendin: 可能心 through
  // a neighbour key, the letters do not read in full) the two are equals and the more likely one leads (肯定).
  if (final_g_word && !sentences_.empty()) {
    const an<PhraseSyllabifier> phrase_syllabifier = syllabifier_;
    T9PreferMergedTailWord(T9Query(phrase_syllabifier), t9_ngram_.get(),
                           corrected(sentences_.front()) ? 1e-6 : t9_final_g_word_margin_, final_g_word, &sentences_);
  }
  ApplyCylmSentence(dict);
  // Homophones of a final single character (见了你吗 / 你妈) as further whole sentences, see cyime_rime/full_pinyin_tail.cc.
  // A dictionary word that reads the whole input, typed or through a correction (xiaozuou: 小周 behind 小组偶),
  // stays next to the first sentence; the tails are alternates of a sentence that stands alone.
  const size_t whole_sentences = sentences_.size();
  if ((offer_homophone_tails_ || double_pinyin_tails_) && !has_full_user_phrase &&
      !has_exact_match_phrase(phrase_, phrase_iter_, consumed))
    OfferFullPinyinTails(dict, syllabifier_->input(), syllabifier_, &sentences_, double_pinyin_tails_);
  // CyIME (t9/menu_sentences, t9/menu_prefixes; 2026-11-23). The menu held one whole sentence and then the dictionary
  // words of the first letters, so with one character wrong the person picked the sentence word by word (你上课了嘛
  // for 你上课了吗: 你上, 课, 了吗). The typed sentences that lost follow the first one in the order of the computed
  // score (before the final-character homophones above), and the first sentence is also offered cut at its word
  // boundaries, longest first: the part that was right is one pick, and the rest is made again after it.
  if (!initials_ranked_ && !sentences_.empty()) {
    auto listed = [&](const string& text) {
      return std::any_of(sentences_.begin(), sentences_.end(), [&](const auto& s) { return s->text() == text; });
    };
    size_t at = std::min(whole_sentences, sentences_.size());
    for (const auto& item : menu_runners_up_) {
      const auto& sentence = item.second;
      if (static_cast<int>(at) >= t9_menu_sentences_) break;
      if (t9_menu_sentence_margin_ > 0 && item.first > t9_menu_sentence_margin_) break;
      if (listed(sentence->text())) continue;
      sentences_.insert(sentences_.begin() + at, sentence);
      ++at;
    }
    const an<Sentence> lead = sentences_.front();
    if (t9_menu_prefixes_ > 0 && lead->size() >= 3 && lead->word_lengths().size() == lead->size()) {
      const auto& words = lead->components();
      int added = 0;
      for (size_t count = words.size() - 1; count >= 2 && added < t9_menu_prefixes_; --count) {
        auto prefix = New<Sentence>(translator_->language());
        size_t stop = 0;
        for (size_t i = 0; i < count; ++i) {
          stop += lead->word_lengths()[i];
          prefix->Extend(words[i], stop, lead->weight());
        }
        if (listed(prefix->text())) continue;
        prefix->Offset(lead->start());
        prefix->set_syllabifier(syllabifier_);
        sentences_.push_back(prefix);
        ++added;
      }
    }
  }
  menu_runners_up_.clear();
  if (behind_learned) {
    // One sentence only, the first: the menu after a learned phrase stays as it was but for this place.
    if (!sentences_.empty()) {
      const an<Sentence> first = sentences_.front();
      sentences_.clear();
      if (first->text() != user_phrase_iter_->second.Peek()->text) sentences_.push_back(first);
    }
    learned_first_ = !sentences_.empty();
  }
  // A final merged key can mean a whole syllable or an initial (A = a/s).
  // Both readings remain valid. An explicitly selected whole word may precede
  // the literal sentence; a genuinely corrected spelling retains its penalty.
  const auto& input = syllabifier_->input();
  if (!sentences_.empty() && has_full_user_phrase && !has_reliable_user_phrase &&
      consumed == input.size() && consumed && input.back() >= 'A' && input.back() <= 'Z') {
    const auto entry = user_phrase_iter_->second.Peek();
    prefer_selected_merged_word_ = entry->commit_count > 0 && !syllabifier_->IsCorrection(entry->code, consumed);
  }
  if (aux_)
    DropAuxViolations();
  return !CheckEmpty();
}

bool ScriptTranslation::Next() {
  do {
    if (exhausted())
      return false;
    if (candidate_source_ == kUninitialized) {
      PrepareCandidate();  // to determine candidate_source_
    }
    switch (candidate_source_) {
      case kUninitialized:
        break;
      case kSentence:
        if (!sentences_.empty())
          sentences_.pop_front();
        break;
      case kUserPhrase: {
        UserDictEntryIterator& uter(user_phrase_iter_->second);
        if (!uter.Next()) {
          ++user_phrase_iter_;
        }
      } break;
      case kSysPhrase: {
        DictEntryIterator& iter(phrase_iter_->second);
        if (!iter.Next()) {
          ++phrase_iter_;
        }
      } break;
    }
    candidate_.reset();
    candidate_source_ = kUninitialized;
    if (enable_correction_) {
      // populate next candidate and skip it if it's a correction beyond max
      // numbers.
      if (!PrepareCandidate()) {
        break;
      }
    }
  } while (enable_correction_ &&
           syllabifier_->IsCorrection(candidate_->code(),
                                      candidate_->end() - start_, 0, true) &&
           // Explicitly selected syllables no longer count as guesses; other
           // automatic corrections keep their existing limit.
           ++correction_count_ > max_corrections_);
  if (!CheckEmpty()) {
    ++candidate_index_;
    return true;
  }
  return false;
}

an<Candidate> ScriptTranslation::Peek() {
  if (candidate_source_ == kUninitialized && !PrepareCandidate()) {
    return nullptr;
  }
  if (candidate_->preedit().empty()) {
    candidate_->set_preedit(syllabifier_->GetPreeditString(*candidate_));
  }
  if (candidate_->comment().empty()) {
    auto spelling = syllabifier_->GetOriginalSpelling(*candidate_);
    if (!spelling.empty() && (translator_->always_show_comments() ||
                              spelling != candidate_->preedit())) {
      candidate_->set_comment(/*quote_left + */ spelling /* + quote_right*/);
    }
  }
  candidate_->set_syllabifier(syllabifier_);
  return candidate_;
}

static bool always_true() {
  return true;
}

template <typename T>
inline static bool prefer_user_phrase(
    T user_phrase_weight,
    T sys_phrase_weight,
    function<bool()> compare_on_tie = always_true) {
  return user_phrase_weight > sys_phrase_weight ||
         (user_phrase_weight == sys_phrase_weight && compare_on_tie());
}

bool ScriptTranslation::PrepareCandidate() {
iter_incremented:
  if (exhausted()) {
    candidate_source_ = kUninitialized;
    candidate_ = nullptr;
    return false;
  }
  if (!sentences_.empty() && !prefer_selected_merged_word_ && !learned_first_) {
    candidate_source_ = kSentence;
    candidate_ = sentences_[0];
    if (initials_ranked_) {
      // CyIME (t9/initials_choices): these stand where the whole-input dictionary words stood, so they carry a whole
      // word's quality (a sentence has none, and English abbreviations led: ws WSL); a whole word is the same
      // "phrase" candidate the dictionary list gives.
      if (sentences_[0]->size() == 1)
        candidate_ = New<Phrase>(translator_->language(), "phrase", sentences_[0]->start(), sentences_[0]->end(),
                                 New<DictEntry>(sentences_[0]->components().front()));
      candidate_->set_quality(std::exp(candidate_->weight()) + translator_->initial_quality() + 1.0);
    }
    if (candidate_index_ == 0 && translator_->prefer_sentence_prefix() &&
        sentences_[0]->size() > 1 &&
        syllabifier_->input().find_first_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ") != string::npos)
      prefix_sentence_ = sentences_[0];
    return true;
  }
  prefer_selected_merged_word_ = false;
  learned_first_ = false;
  const size_t full_code_length = end_of_input_ - start_;
  size_t user_phrase_code_length = 0;
  if (user_phrase_ && user_phrase_iter_ != user_phrase_->rend()) {
    user_phrase_code_length = user_phrase_iter_->first;
  }
  size_t phrase_code_length = 0;
  if (phrase_ && phrase_iter_ != phrase_->rend()) {
    phrase_code_length = phrase_iter_->first;
  }
  if (user_phrase_code_length > 0 &&
      prefer_user_phrase(
          user_phrase_code_length, phrase_code_length,
          // 編碼長度相同時, 用戶詞優先
          [this, full_code_length, phrase_code_length]() {
            UserDictEntryIterator& uter = user_phrase_iter_->second;
            DictEntryIterator& iter = phrase_iter_->second;
            // UpdateElements also records individual syllables of a sentence
            // with zero commits. They are context evidence, not a user's pick.
            if (candidate_index_ == 0 && phrase_code_length == full_code_length &&
                uter.Peek()->commit_count == 0 && uter.Peek()->code.size() == 1 &&
                uter.Peek()->code == iter.Peek()->code &&
                !iter.Peek()->IsPredictiveMatch())
              return false;
            // 但若用戶詞爲糾錯結果, 則免去優先權, 回歸權重比較
            bool user_is_correction = syllabifier_->IsCorrection(
                uter.Peek()->code, phrase_code_length);
            if (user_is_correction) {
              // CyIME: a learned correction never takes the first place from the typed letters' own
              // phrase (chengong after picking 成功 once: 陈宫 stays first, 成功 second).
              if (candidate_index_ == 0 &&
                  !syllabifier_->IsCorrection(iter.Peek()->code, phrase_code_length))
                return false;
              // 因對糾錯候選施加了較大懲罰, 通常結果爲 系統原文 > 用戶糾錯
              // 兩者皆糾錯時, 用戶詞的動態權重有助達成 用戶糾錯 > 系統糾錯
              return uter.Peek()->weight >= iter.Peek()->weight;
            }
            // 長詞聯想之前須至少出一個嚴格匹配的候選
            // 故確定首選之際, 系統嚴格匹配 > 用戶長詞聯想
            const int kNumExactMatchOnTop = 1;
            return candidate_index_ >= kNumExactMatchOnTop ||
                   prefer_user_phrase(
                       has_exact_match_phrase(user_phrase_, user_phrase_iter_,
                                              full_code_length),
                       has_exact_match_phrase(phrase_, phrase_iter_,
                                              full_code_length));
          })) {
    UserDictEntryIterator& uter = user_phrase_iter_->second;
    const auto& entry = uter.Peek();
    DLOG(INFO) << "user phrase '" << entry->text
               << "', code length: " << user_phrase_code_length;
    candidate_source_ = kUserPhrase;
    candidate_ =
        New<Phrase>(translator_->language(),
                    entry->IsPredictiveMatch() ? "completion" : "user_phrase",
                    start_, start_ + user_phrase_code_length, entry);
    candidate_->set_quality(std::exp(entry->weight) +
                            translator_->initial_quality() +
                            (entry->quality_len / full_code_length));
    return true;
  } else if (phrase_code_length > 0) {
    DictEntryIterator& iter = phrase_iter_->second;
    if (iter.exhausted()) {
      ++phrase_iter_;
      goto iter_incremented;
    }
    auto entry = iter.Peek();
    // A merged key may belong to the following syllable. If the same prefix
    // text comes up with a longer reading (嗯 eng vs en in 嗯还有), use the
    // dictionary entry and boundary of the first word the sentence displayed.
    if (prefix_sentence_ && phrase_code_length < full_code_length &&
        phrase_code_length > prefix_sentence_->word_lengths().front() &&
        entry->text == prefix_sentence_->components().front().text &&
        !entry->IsPredictiveMatch()) {
      entry = New<DictEntry>(prefix_sentence_->components().front());
      phrase_code_length = prefix_sentence_->word_lengths().front();
    }
    DLOG(INFO) << "phrase '" << entry->text
               << "', code length: " << phrase_code_length;
    candidate_source_ = kSysPhrase;
    candidate_ =
        New<Phrase>(translator_->language(),
                    entry->IsPredictiveMatch() ? "completion" : "phrase",
                    start_, start_ + phrase_code_length, entry);
    candidate_->set_quality(std::exp(entry->weight) +
                            translator_->initial_quality() +
                            (entry->quality_len / full_code_length));
    return true;
  } else {
    candidate_source_ = kUninitialized;
    candidate_ = nullptr;
    return false;
  }
}

bool ScriptTranslation::CheckEmpty() {
  set_exhausted(sentences_.empty() && (!phrase_ || phrase_iter_ == phrase_->rend()) &&
                (!user_phrase_ || user_phrase_iter_ == user_phrase_->rend()));
  return exhausted();
}

template <class QueryResult>
void ScriptTranslation::EnrollEntries(
    map<int, DictEntryList>& entries_by_end_pos,
    const an<QueryResult>& query_result, size_t start) {
  if (query_result) {
    for (auto& y : *query_result) {
      DictEntryList& homophones = entries_by_end_pos[y.first];
      size_t limit = translator_->max_homophones();
      // More words per span for sentences of short input (see ScriptTranslator::sentence_word_homophones_).
      if (translator_->sentence_word_homophones() > static_cast<int>(limit) && ShortInput())
        limit = static_cast<size_t>(translator_->sentence_word_homophones());
      // CyIME: words read through a doubled letter typed once stay out of the sentence graph, so sentences
      // are made exactly as with that correction off: taking homophone places they pushed out 县 for xian
      // and xianguande became 先管的. They remain phrase candidates (chengong: 成功 second).
      const bool skip_doubled_words = syllabifier_->HasDoubledLetterIn(start, y.first);
      // 辅助码：不合条件的词在占名额之前就跳过，合条件的字（异、须）才轮得到句子里的位置。
      auto skip_doubled = [&]() {
        while (!y.second.exhausted() &&
               ((skip_doubled_words &&
                 syllabifier_->UsesDoubledLetter(y.second.Peek()->code, y.first, start,
                                                 !translator_->extra_letter_sentences())) ||
                (aux_ && !AuxAllows(start, y.first, *y.second.Peek())))) {
          if (!y.second.Next()) break;
        }
      };
      skip_doubled();
      // User entries may describe corrected spellings, not homophones of the
      // original input. Do not let their early insertion consume the only slot
      // before the system dictionary can offer an exact spelling at this span.
      size_t enrolled = 0;
      double first_weight = 0.0;
      // CyIME (2026-12-02): 打对的不被纠错挤掉。With correction on, corrected words came in the same order by weight
      // and took places of the span: a common corrected word (看 for lan) pushed out the typed one (懒), and 你懒没办法
      // could not be made at all (1.15.110 gate: nine sentences typed right came out as homophones). The typed words
      // now get their places exactly as with correction off, and corrected words have up to as many places of their
      // own beside them (taken in the order they come, while the typed ones are looked for).
      size_t corrected_words = 0;
      auto take_corrected = [&]() {
        // Corrected words before the next typed one: kept while they have room, passed over otherwise. When the span
        // has no typed word at all (a typo), the search stops once the corrected places are full and a few more were
        // looked at.
        constexpr size_t kScanAfterFull = 64;
        size_t passed = 0;
        while (enable_correction_ && !y.second.exhausted() &&
               syllabifier_->IsCorrection(y.second.Peek()->code, y.first, start)) {
          if (corrected_words < limit) {
            homophones.push_back(y.second.Peek());
            ++corrected_words;
          } else if (++passed > kScanAfterFull) {
            return false;
          }
          if (!y.second.Next()) return false;
          skip_doubled();
        }
        return !y.second.exhausted();
      };
      // Words already in the span (the user dictionary is enrolled first) count as before, without the corrected ones.
      size_t corrected_before = 0;
      if (enable_correction_)
        for (const auto& entry : homophones)
          corrected_before += syllabifier_->IsCorrection(entry->code, y.first, start) ? 1 : 0;
      const auto typed_count = [&]() { return homophones.size() - corrected_before - corrected_words; };
      while ((enable_correction_ ? enrolled < limit : homophones.size() < limit) &&
             !y.second.exhausted()) {
        if (!take_corrected()) break;
        if (enrolled == 0) first_weight = y.second.Peek()->weight;
        homophones.push_back(y.second.Peek());
        ++enrolled;
        if (!y.second.Next())
          break;
        skip_doubled();
      }
      const auto is_char = [](const string& text) {
        size_t points = 0;
        for (unsigned char ch : text)
          points += (ch & 0xC0) != 0x80;
        return points == 1;
      };
      const auto has_latin = [](const string& text) {
        return std::any_of(text.begin(), text.end(),
                           [](char ch) { return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z'); });
      };
      // One more word when its dictionary weight is close to the first's (see sentence_near_homophone_margin_).
      size_t near_words = 0;
      const double near_margin = translator_->sentence_near_homophone_margin();
      if (near_margin > 0 && enrolled > 0 && enrolled == limit && take_corrected() &&
          !is_char(y.second.Peek()->text) && y.second.Peek()->weight >= first_weight - near_margin &&
          !has_latin(y.second.Peek()->text) &&  // a mixed word (B站) has its own place below
          !(enable_correction_ && syllabifier_->IsCorrection(y.second.Peek()->code, y.first, start))) {
        auto second = New<DictEntry>(*y.second.Peek());
        second->near_homophone = true;
        homophones.push_back(second);
        ++near_words;
        if (y.second.Next()) skip_doubled();
      }
      // Extra single-character homophones for sentence making (see sentence_char_homophones_).
      const size_t chars = static_cast<size_t>(std::max(0, translator_->sentence_char_homophones()));
      while (typed_count() < chars && take_corrected() &&
             is_char(y.second.Peek()->text)) {
        homophones.push_back(y.second.Peek());
        if (!y.second.Next())
          break;
        skip_doubled();
      }
      if (enable_correction_) {
        std::stable_partition(homophones.begin(), homophones.end(),
            [&](const auto& entry) {
              return !syllabifier_->IsCorrection(entry->code, y.first, start);
            });
        const size_t keep = std::max(limit + near_words, chars) + corrected_words;
        if (homophones.size() > keep) homophones.resize(keep);
      }
      // CyIME (2026-11-29): with fuzzy sounds on (模糊音), words read through them can take every place of a span, so
      // the sentence of the letters as typed could never be made (risini: 你 力 理 里 for ri, no 日, and 你是你 led).
      // The most common word read as typed joins them (looking at most 64 words further).
      if (HasFuzzySpelling()) {
        auto typed = [&](const an<DictEntry>& entry) {
          if (enable_correction_ && syllabifier_->IsCorrection(entry->code, y.first, start)) return false;
          Phrase probe(translator_->language(), "phrase", start_ + start, start_ + y.first, entry);
          return !syllabifier_->UsesFuzzySpelling(&probe);
        };
        if (!homophones.empty() && std::none_of(homophones.begin(), homophones.end(), typed)) {
          for (int look = 0; look < 64 && !y.second.exhausted(); ++look) {
            if (typed(y.second.Peek())) {
              homophones.push_back(y.second.Peek());
              y.second.Next();
              break;
            }
            if (!y.second.Next()) break;
          }
        }
      }
      // CyIME: a mixed word typed whole (B站 for bzhan, C盘 for cpan) also gets a place in the sentence graph: with
      // max_homophones places per span, 裁判 always took cpan and 我C盘红了 was never made. The most common mixed
      // word of the span is added; which sentence leads stays the weights' and the word model's choice.
      if (syllabifier_->syllable_graph().cyime_mixed_starts.count(start)) {
        const auto latin = [](const string& text) {
          return std::any_of(text.begin(), text.end(),
                             [](char ch) { return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z'); });
        };
        const bool has_one = std::any_of(homophones.begin(), homophones.end(),
                                         [&](const an<DictEntry>& entry) { return latin(entry->text); });
        // Entries come by weight; a mixed word is among the first few of its span (C盘 5th for cpan).
        constexpr int kMixedScan = 64;
        for (int scanned = 0; !has_one && scanned < kMixedScan && !y.second.exhausted(); ++scanned) {
          const auto entry = y.second.Peek();
          if (latin(entry->text) && !(enable_correction_ && syllabifier_->IsCorrection(entry->code, y.first, start))) {
            homophones.push_back(entry);
            break;
          }
          if (!y.second.Next()) break;
        }
      }
    }
  }
}

// 补全边（kCompletion）随输入尾部变化，其桶不可入跨键缓存
static bool has_completion_edge(const SyllableGraph& graph) {
  for (const auto& x : graph.edges) {
    for (const auto& y : x.second) {
      for (const auto& s : y.second) {
        if (s.second.type == kCompletion)
          return true;
      }
    }
  }
  return false;
}

// 九键输入特征：纯数字串（用于限定增量回退诊断日志的输出范围）
static bool IsT9NumericInput(const string& s) {
  if (s.empty())
    return false;
  for (char c : s) {
    if ((c < '2' || c > '9') && c != '\'' && c != ' ')
      return false;
  }
  return true;
}

bool ScriptTranslator::PreparePrefixGraphCache(const string& input) {
  auto* inc = incremental_.get();
  if (!inc || !inc->enabled || !IsT9NumericInput(input)) return false;
  // Syllabification is a pure function of the numeric input and this immutable
  // translator/prism configuration. System word graphs also depend on the
  // blacklist. Editor/composition epochs are NOT system word
  // graph dependencies: deleting a digit must be able to reuse its exact prefix.
  const auto dict_checksum = dict_->prism()->dict_file_checksum();
  const auto schema_checksum = dict_->prism()->schema_file_checksum();
  if (inc->prefix_dict_checksum != dict_checksum ||
      inc->prefix_schema_checksum != schema_checksum ||
      inc->prefix_blacklist != blacklist()) {
    inc->prefix_graphs.clear();
    inc->prefix_graph_units = 0;
    inc->prefix_dict_checksum = dict_checksum;
    inc->prefix_schema_checksum = schema_checksum;
    inc->prefix_blacklist = blacklist();
  }
  return true;
}

const WordGraph* ScriptTranslator::FindPrefixGraph(const string& input) {
  if (!PreparePrefixGraphCache(input)) return nullptr;
  for (const auto& prefix : incremental_->prefix_graphs)
    if (prefix.input == input) return &prefix.graph;
  return nullptr;
}

void ScriptTranslator::RememberPrefixGraph(const string& input,
                                           const WordGraph& graph) {
  if (!PreparePrefixGraphCache(input)) return;
  auto* inc = incremental_.get();
  for (const auto& prefix : inc->prefix_graphs)
    if (prefix.input == input) return;
  size_t units = graph.size();
  for (const auto& start : graph)
    for (const auto& end : start.second) units += 1 + end.second.size();
  constexpr size_t kMaxUnits = 16384;
  constexpr size_t kMaxPrefixes = 32;
  if (units > kMaxUnits) return;
  while (!inc->prefix_graphs.empty() &&
         (inc->prefix_graphs.size() >= kMaxPrefixes ||
          inc->prefix_graph_units + units > kMaxUnits)) {
    inc->prefix_graph_units -= inc->prefix_graphs.front().units;
    inc->prefix_graphs.pop_front();
  }
  inc->prefix_graphs.push_back({input, graph, units});
  inc->prefix_graph_units += units;
}

bool ScriptTranslator::TryBeginIncremental(const string& input,
                                           UserDictionary* user_dict,
                                           size_t* old_interpreted) {
  auto* inc = incremental_.get();
  const char* miss = nullptr;
  if (!inc || !inc->enabled) {
    miss = "disabled";
  } else if (!inc->has_graph) {
    miss = "no-cache";
  } else if (inc->interpreted_length != inc->input.size()) {
    // 上轮尾部未解释完（存在补全边）时桶缓存含随输入变化的条目
    miss = "prev-incomplete";
  } else if (input.size() <= inc->input.size() ||
             input.compare(0, inc->input.size(), inc->input) != 0) {
    // 仅接受严格追加（九键逐位输入）；缩短/替换一律全量
    miss = "not-append";
  } else {
    auto* ctx = engine_ ? engine_->context() : nullptr;
    if (!ctx || ctx->composition_epoch() != inc->composition_epoch) {
      miss = "epoch";
    } else if (!dict_ || !dict_->prism() ||
               inc->dict_checksum != dict_->prism()->dict_file_checksum() ||
               inc->schema_checksum !=
                   dict_->prism()->schema_file_checksum()) {
      miss = "prism";
    } else if (user_dict &&
               (uint64_t)user_dict->tick() != inc->user_dict_tick) {
      miss = "user-dict";
    } else if (GetPrecedingText(0) != inc->preceding_text) {
      miss = "preceding";
    }
  }
  if (miss) {
    // 仅诊断九键场景的回退（字母输入每键都会 miss，不打扰）；
    // glog 不进 logcat，用 android log 直出（tag 与 [TIMING] 一致）
    if (IsT9NumericInput(input))
      T9_INC_LOG("T9 incremental MISS (%s): '%s'", miss, input.c_str());
    return false;
  }
  *old_interpreted = inc->interpreted_length;
  T9_INC_LOG("T9 incremental HIT: '%s' -> '%s'", inc->input.c_str(),
             input.c_str());
  return true;
}

void ScriptTranslator::CommitIncremental(const string& input,
                                         size_t interpreted_length,
                                         UserDictionary* user_dict,
                                         const string& preceding_text,
                                         bool cacheable) {
  auto* inc = incremental_.get();
  if (!inc)
    return;
  inc->input = input;
  inc->interpreted_length = interpreted_length;
  inc->composition_epoch =
      engine_ ? engine_->context()->composition_epoch() : 0;
  inc->user_dict_tick = user_dict ? (uint64_t)user_dict->tick() : 0;
  inc->dict_checksum = dict_ && dict_->prism()
                           ? dict_->prism()->dict_file_checksum()
                           : 0;
  inc->schema_checksum = dict_ && dict_->prism()
                             ? dict_->prism()->schema_file_checksum()
                             : 0;
  inc->preceding_text = preceding_text;
  inc->has_graph = cacheable;
  if (!cacheable)
    inc->lattice.reset();
}

bool ScriptTranslation::HasFuzzySpelling() const {
  if (fuzzy_spelling_ < 0) {
    fuzzy_spelling_ = 0;
    for (const auto& vertex : syllabifier_->syllable_graph().edges)
      for (const auto& edge : vertex.second)
        for (const auto& spelling : edge.second)
          if (spelling.second.type == kFuzzySpelling && !spelling.second.is_correction) fuzzy_spelling_ = 1;
  }
  return fuzzy_spelling_ > 0;
}

bool ScriptTranslation::HasCorrectionSpelling() const {
  if (correction_spelling_ < 0) {
    correction_spelling_ = 0;
    for (const auto& vertex : syllabifier_->syllable_graph().edges)
      for (const auto& edge : vertex.second)
        for (const auto& spelling : edge.second)
          if (spelling.second.is_correction) correction_spelling_ = 1;
  }
  return correction_spelling_ > 0;
}

// CyIME (2026-12-02): 打对的不被纠错挤掉。The sentence search is a beam (Poet: a few lines per position), and with
// neighbour-key correction on, corrected words compete for the same places. A typed sentence could then lose its
// place to a corrected one at some position, and the sentence that led was another typed reading, a homophone the
// search would not have chosen without correction (帮我跑个图 -> 帮我泡个图, 你懒没办法 -> 你蓝没办法: 1.15.110 gate,
// the same sentences on 26-key full pinyin since correction came on). NeedsExactSentence only looked again when the
// best sentence itself read a word through a correction. Now, whenever the letters have corrected spellings, the typed
// readings are searched in the graph without corrected words, exactly as with correction off; corrected sentences
// keep their own places beside them, and the margins decide as before whether one leads.
bool ScriptTranslation::TypedGraph(const WordGraph& graph, WordGraph* typed) const {
  if (!enable_correction_ || !translator_->scheme_translator() || !HasCorrectionSpelling()) return false;
  bool dropped = false;
  for (const auto& start : graph) {
    for (const auto& end : start.second) {
      for (const auto& entry : end.second) {
        if (syllabifier_->IsCorrection(entry->code, end.first, start.first)) {
          dropped = true;
          continue;
        }
        (*typed)[start.first][end.first].push_back(entry);
      }
    }
  }
  return dropped;
}

an<Sentence> ScriptTranslation::MakeTypedSentence(const WordGraph& graph, size_t interpreted,
                                                  const string& preceding) {
  WordGraph typed_graph;
  if (!TypedGraph(graph, &typed_graph)) return nullptr;
  auto sentence = poet_->MakeSentence(typed_graph, interpreted, preceding);
  if (sentence) {
    sentence->Offset(start_);
    sentence->set_syllabifier(syllabifier_);
  }
  typed_best_ = sentence;
  return sentence;
}

deque<an<Sentence>> ScriptTranslation::WithTypedSentences(const WordGraph& graph, deque<an<Sentence>> sentences,
                                                          size_t interpreted, const string& preceding) {
  WordGraph typed_graph;
  if (!TypedGraph(graph, &typed_graph)) return sentences;
  auto typed = poet_->MakeSentences(typed_graph, interpreted, preceding, SentencesToMake(), sentence_cutoff_threshold_);
  for (auto& sentence : typed) {
    sentence->Offset(start_);
    sentence->set_syllabifier(syllabifier_);
  }
  typed_best_ = typed.empty() ? nullptr : typed.front();
  auto corrected = [&](const an<Sentence>& sentence) {
    return syllabifier_->IsCorrection(sentence->code(), sentence->end() - start_);
  };
  // Corrected sentences keep their places in the list (the rules after this, and the word model, weigh them as
  // before; the ones past translator/max_sentences are dropped there, so they must not be pushed back). The places of
  // typed sentences take the typed readings in the order of the search without corrections; the rest follow.
  deque<an<Sentence>> merged;
  size_t next = 0;
  for (auto& sentence : sentences) {
    if (corrected(sentence)) merged.push_back(sentence);
    else if (next < typed.size()) merged.push_back(typed[next++]);
  }
  while (next < typed.size()) merged.push_back(typed[next++]);
  return merged;
}

// CyIME (2026-11-30): the sentence of the letters as typed is searched for apart only when the best sentence reads
// some word otherwise (a correction, a fuzzy spelling). When every word of the best sentence reads as typed, that
// sentence is in the typed graph and is its best too, so a second search finds it again: the work counters showed it
// cost one sentence search in ten at every refresh (九键/14 键 tolerance spellings make HasFuzzySpelling true often).
bool ScriptTranslation::NeedsExactSentence(const an<Sentence>& best) const {
  // Not on a helper prism (cyime_omission, read after a pause): its readings are the corrections it is asked for, and
  // a sentence of the letters as typed put in front of them hid the corrected sentence (buyonglexixie: 不用了谢谢).
  if (!best || !translator_->scheme_translator()) return false;
  const bool fuzzy_spellings = HasFuzzySpelling();
  if (!enable_correction_ && !fuzzy_spellings) return false;
  size_t from = best->start() - start_;
  const auto& lengths = best->word_lengths();
  const auto& words = best->components();
  for (size_t i = 0; i < words.size() && i < lengths.size(); ++i) {
    const size_t to = from + lengths[i];
    if (enable_correction_ && syllabifier_->IsCorrection(words[i].code, to, from)) return true;
    if (fuzzy_spellings) {
      Phrase probe(translator_->language(), "phrase", start_ + from, start_ + to, New<DictEntry>(words[i]));
      if (syllabifier_->UsesFuzzySpelling(&probe)) return true;
    }
    from = to;
  }
  return false;
}

an<Sentence> ScriptTranslation::MakeExactSentence(const WordGraph& graph) {
  // CyIME (2026-11-29): words read only through a fuzzy spelling (模糊音) are left out of this sentence too. With
  // fuzzy sounds on, each costs only ln 0.5 a syllable, so the sentence search often never made the sentence of the
  // letters as typed (biedianwoha: 别点我发 through h/f, the typed reading nowhere; risini: 你是你 through r/l/n), and
  // the typed reading could not lead. Checked only when the letters have a fuzzy spelling at all.
  const bool fuzzy_spellings = HasFuzzySpelling();
  if (!enable_correction_ && !fuzzy_spellings) return nullptr;
  WordGraph exact_graph;
  bool has_correction = false, has_fuzzy = false;
  for (const auto& start : graph) {
    for (const auto& end : start.second) {
      for (const auto& entry : end.second) {
        if (enable_correction_ && syllabifier_->IsCorrection(entry->code, end.first, start.first)) {
          has_correction = true;
          continue;
        }
        if (fuzzy_spellings) {
          Phrase probe(translator_->language(), "phrase", start_ + start.first, start_ + end.first, entry);
          if (syllabifier_->UsesFuzzySpelling(&probe)) {
            has_fuzzy = true;
            continue;
          }
        }
        exact_graph[start.first][end.first].push_back(entry);
      }
    }
  }
  if (!has_correction && !has_fuzzy) return nullptr;
  // Reuse the dictionary lookups and their normal homophone cap. Only the
  // sentence search is repeated, without corrected edges competing for its beam.
  auto sentence = poet_->MakeSentence(exact_graph,
      syllabifier_->syllable_graph().interpreted_length,
      translator_->GetPrecedingText(start_));
  if (sentence) {
    sentence->Offset(start_);
    sentence->set_syllabifier(syllabifier_);
  }
  return sentence;
}

an<Sentence> ScriptTranslation::MakeSentence(Dictionary* dict,
                                             UserDictionary* user_dict) {
  if (aux_) {
    auto made = MakeAuxSentences(dict, user_dict, 1);
    return made.empty() ? nullptr : made.front();
  }
  const auto& syllable_graph = syllabifier_->syllable_graph();
  const size_t interpreted = syllable_graph.interpreted_length;
  const string preceding = translator_->GetPrecedingText(start_);
  const string& input = syllabifier_->input();

  auto* inc = translator_->incremental_state();
  size_t old_interpreted = 0;
  const bool use_incremental =
      inc && start_ == 0 && !IsT9NumericInput(input) &&
      translator_->TryBeginIncremental(input, user_dict, &old_interpreted);
  // 本轮图含补全边时桶缓存只能作废（下一轮全量）
  const bool cacheable = !has_completion_edge(syllable_graph) &&
      !syllabifier_->pinyin_constrained();

  if (use_incremental) {
    DLOG(INFO) << "T9 incremental MakeSentence: " << old_interpreted
               << " -> " << interpreted;
    // 只查新桶（end > old_interpreted），追加进缓存的 WordGraph；
    // 旧桶（含未满的桶）由缓存复用，其内容与全量重跑一致。
    EnrollIncrementalBuckets(dict, user_dict, old_interpreted);
    an<Sentence> sentence;
    {
      T9IncTimer t("stage-inc-poet");
      sentence = poet_->MakeSentenceIncremental(inc->graph, interpreted,
                                                preceding, inc->lattice);
      if (!sentence) {
        // 增量前置校验失败 → 全量回退（inc->graph 已含全部桶）
        sentence = poet_->MakeSentence(inc->graph, interpreted, preceding,
                                       &inc->lattice);
      }
    }
    if (sentence) {
      sentence->Offset(start_);
      sentence->set_syllabifier(syllabifier_);
    }
    // CyIME (2026-12-02): typed readings as with correction off (MakeTypedSentence).
    if (auto typed = MakeTypedSentence(inc->graph, interpreted, preceding)) {
      if (!sentence || !syllabifier_->IsCorrection(sentence->code(), sentence->end() - start_)) sentence = typed;
    }
    // CyIME (2026-11-29): with fuzzy sounds on, the typed reading is made here too (MakeExactSentence); the
    // incremental search kept only the best sentence, read through 模糊音 (risini: 你是你, not 日死你).
    if (HasFuzzySpelling() && NeedsExactSentence(sentence)) exact_sentence_ = MakeExactSentence(inc->graph);
    else if (typed_best_ && NeedsExactSentence(sentence)) exact_sentence_ = typed_best_;
    translator_->CommitIncremental(input, interpreted, user_dict, preceding,
                                   cacheable);
    return sentence;
  }

  WordGraph graph = PrepareForMakingSentence(dict, user_dict);
  an<Sentence> sentence;
  const WordGraph* made_from = &graph;
  if (inc) {
    if (cacheable) {
      sentence = poet_->MakeSentence(graph, interpreted, preceding,
                                     &inc->lattice);
      inc->graph = std::move(graph);
      made_from = &inc->graph;
    } else {
      sentence = poet_->MakeSentence(graph, interpreted, preceding);
    }
  } else {
    sentence = poet_->MakeSentence(graph, interpreted, preceding);
  }
  if (sentence) {
    sentence->Offset(start_);
    sentence->set_syllabifier(syllabifier_);
  }
  // CyIME (2026-12-02): typed readings as with correction off (MakeTypedSentence).
  if (auto typed = MakeTypedSentence(*made_from, interpreted, preceding)) {
    if (!sentence || !syllabifier_->IsCorrection(sentence->code(), sentence->end() - start_)) sentence = typed;
  }
  if (NeedsExactSentence(sentence))
    exact_sentence_ = typed_best_ && !HasFuzzySpelling() ? typed_best_ : MakeExactSentence(*made_from);
  if (inc)
    translator_->CommitIncremental(input, interpreted, user_dict, preceding,
                                   cacheable);
  return sentence;
}

deque<an<Sentence>> ScriptTranslation::MakeSentences(
    Dictionary* dict,
    UserDictionary* user_dict) {
  if (aux_)
    return MakeAuxSentences(dict, user_dict, SentencesToMake());
  const auto& syllable_graph = syllabifier_->syllable_graph();
  const size_t interpreted = syllable_graph.interpreted_length;
  const string preceding = translator_->GetPrecedingText(start_);
  const string& input = syllabifier_->input();

  auto* inc = translator_->incremental_state();
  size_t old_interpreted = 0;
  const bool use_incremental =
      inc && start_ == 0 && !IsT9NumericInput(input) &&
      translator_->TryBeginIncremental(input, user_dict, &old_interpreted);
  // 本轮图含补全边时桶缓存只能作废（下一轮全量）
  const bool cacheable = !has_completion_edge(syllable_graph) &&
      !syllabifier_->pinyin_constrained();

  if (use_incremental) {
    // 多句 Poet 算法的 states 列表没有增量接口，但它在缓存图上整体
    // 重跑仅数 ms；真正的瓶颈（桶查询）已被 EnrollIncrementalBuckets
    // 的增量 + 窗口剪枝覆盖，与 MakeSentence 共享同一套缓存。
    EnrollIncrementalBuckets(dict, user_dict, old_interpreted);
    T9IncTimer t("stage-inc-poet-multi");
    auto sentences = poet_->MakeSentences(
        inc->graph, interpreted, preceding,
        SentencesToMake(), sentence_cutoff_threshold_);
    t9_sentence_graph_ = &inc->graph;
    for (auto& sentence : sentences) {
      sentence->Offset(start_);
      sentence->set_syllabifier(syllabifier_);
    }
    // CyIME (2026-12-02): typed readings as with correction off (WithTypedSentences).
    sentences = WithTypedSentences(inc->graph, std::move(sentences), interpreted, preceding);
    // CyIME (2026-11-29): as in MakeSentence, the typed reading when fuzzy sounds are on (MakeExactSentence).
    if (HasFuzzySpelling() && !sentences.empty() && NeedsExactSentence(sentences.front()))
      exact_sentence_ = MakeExactSentence(inc->graph);
    else if (typed_best_ && !sentences.empty() && NeedsExactSentence(sentences.front())) exact_sentence_ = typed_best_;
    translator_->CommitIncremental(input, interpreted, user_dict, preceding,
                                   cacheable);
    return sentences;
  }

  WordGraph graph = PrepareForMakingSentence(dict, user_dict);
  if (inc && cacheable)
    inc->graph = std::move(graph);
  if (inc)
    translator_->CommitIncremental(input, interpreted, user_dict, preceding,
                                   cacheable);
  auto sentences = poet_->MakeSentences(
      inc && cacheable ? inc->graph : graph, interpreted, preceding,
      SentencesToMake(), sentence_cutoff_threshold_);
  if (inc && cacheable) {
    t9_sentence_graph_ = &inc->graph;
  } else {
    t9_own_sentence_graph_ = std::move(graph);
    t9_sentence_graph_ = &t9_own_sentence_graph_;
  }
  for (auto& sentence : sentences) {
    sentence->Offset(start_);
    sentence->set_syllabifier(syllabifier_);
  }
  // CyIME (2026-12-02): typed readings as with correction off (WithTypedSentences).
  sentences = WithTypedSentences(*t9_sentence_graph_, std::move(sentences), interpreted, preceding);
  if (!sentences.empty() && NeedsExactSentence(sentences.front()))
    exact_sentence_ = typed_best_ && !HasFuzzySpelling() ? typed_best_ : MakeExactSentence(*t9_sentence_graph_);
  return sentences;
}

// 增量造句/多句共用：只查 end > old_interpreted 的新桶，追加进缓存的
// inc->graph（旧桶由缓存复用，其内容与全量重跑一致）。
// user_dict 逐 start 查询按「词长可达窗口」过滤：深度限
// kMaxSyllablesForUserPhraseQuery 个音节，更远的 start 不可能产生
// end > old_interpreted 的桶；dict 的 LookupAll 同理按
// max_span × kIndexCodeMaxLength 剪枝。
void ScriptTranslation::EnrollIncrementalBuckets(
    Dictionary* dict,
    UserDictionary* user_dict,
    size_t old_interpreted) {
  const int kMaxSyllablesForUserPhraseQuery = 5;
  const auto& syllable_graph = syllabifier_->syllable_graph();
  auto* inc = translator_->incremental_state();
  if (user_dict) {
    T9IncTimer t("stage-inc-userdict");
    size_t max_span = 0;
    for (const auto& x : syllable_graph.edges) {
      for (const auto& y : x.second) {
        if (y.first > x.first && y.first - x.first > max_span)
          max_span = y.first - x.first;
      }
    }
    const size_t kReach =
        max_span * kMaxSyllablesForUserPhraseQuery;
    const size_t min_start =
        old_interpreted > kReach ? old_interpreted - kReach : 0;
    UserDictionary::Batch batch(user_dict);
    for (const auto& x : syllable_graph.edges) {
      if (min_start != 0 && x.first < min_start)
        continue;
      // CyIME (2026-11-29): the span's start goes along, as in the full lookup below: corrections and fuzzy
      // readings are told by where the span begins (it was read from 0 for every span).
      EnrollEntries(inc->graph[x.first],
                    user_dict->Lookup(syllable_graph, x.first,
                                      kMaxSyllablesForUserPhraseQuery, 0,
                                      0.0, old_interpreted + 1), x.first);
    }
  }
  {
    T9IncTimer t("stage-inc-dict-lookupall");
    vector<size_t> starts;
    starts.reserve(syllable_graph.edges.size());
    for (const auto& x : syllable_graph.edges)
      starts.push_back(x.first);
    auto sys_buckets = dict->LookupAll(syllable_graph, starts,
                                       &translator_->blacklist(), false,
                                       old_interpreted + 1);
    for (auto& kv : sys_buckets)
      EnrollEntries(inc->graph[kv.first], kv.second, kv.first);
  }
}

// CyIME 辅助码 (2026-12-01). The keyboard sets the context property cyime_aux, one condition per line:
//   <offset>\t<characters>   the character whose syllable ends at input offset <offset> must be one of <characters>
//   ^\t<characters>          the first character of a word or sentence that starts this segment must be one of them
//   =\t<input>               the whole input when the conditions were set: a condition at <offset> holds only while
//                            the input up to <offset> is unchanged, "^" only while the input is exactly this
//                            (backspace past a condition, or a new composition that happens to start alike, drops it)
// The keyboard turns what was typed after 「辅」 (shape code, strokes, tone) into the set of characters that fit, so
// the engine needs no tables. Conditions are applied to phrase lists, to the word graph sentences are made from,
// and to every sentence before it is listed. Without the property nothing here runs.
an<CyimeAuxQuery> CyimeAuxQuery::Parse(const string& spec) {
  auto query = New<CyimeAuxQuery>();
  size_t at = 0;
  while (at < spec.size()) {
    size_t line_end = spec.find('\n', at);
    if (line_end == string::npos) line_end = spec.size();
    const string line = spec.substr(at, line_end - at);
    at = line_end + 1;
    const size_t tab = line.find('\t');
    if (tab == string::npos || tab == 0) continue;
    Rule rule;
    const string key = line.substr(0, tab);
    if (key == "=") {
      query->input = line.substr(tab + 1);
      query->has_input = true;
      continue;
    }
    if (key == "^") {
      rule.first = true;
    } else {
      if (key.find_first_not_of("0123456789") != string::npos || key.size() > 6) continue;
      rule.offset = static_cast<size_t>(std::stoul(key));
    }
    const char* p = line.c_str() + tab + 1;
    const char* end = line.c_str() + line.size();
    while (p < end) {
      const uint32_t c = utf8::unchecked::next(p);
      if (c) rule.chars.insert(c);
    }
    query->rules.push_back(std::move(rule));
  }
  return query->rules.empty() ? nullptr : query;
}

an<CyimeAuxQuery> CyimeAuxQuery::For(const string& current) {
  if (!has_input) return shared_from_this();
  size_t kept = 0;
  for (const auto& rule : rules) kept += Holds(rule, current);
  if (kept == rules.size()) return shared_from_this();
  if (kept == 0) return nullptr;
  auto query = New<CyimeAuxQuery>();
  for (const auto& rule : rules)
    if (Holds(rule, current)) query->rules.push_back(rule);
  return query;
}

bool CyimeAuxQuery::Holds(const Rule& rule, const string& current) const {
  if (!has_input) return true;
  if (rule.first) return current == input;
  return rule.offset <= input.size() && rule.offset <= current.size() &&
         current.compare(0, rule.offset, input, 0, rule.offset) == 0;
}

vector<size_t> ScriptSyllabifier::SyllableEnds(const Code& code, size_t from, size_t to) const {
  vector<size_t> ends;
  if (code.empty()) return ends;
  SyllabifyTask task{code, syllable_graph_, to,
                     [&](SyllabifyTask*, size_t, size_t, size_t next_pos) { ends.push_back(next_pos); },
                     [&](SyllabifyTask*, size_t) { ends.pop_back(); }};
  if (!syllabify_dfs(&task, 0, from)) ends.clear();
  return ends;
}

void ScriptTranslation::SetAux(const an<CyimeAuxQuery>& aux) {
  aux_.reset();
  if (!aux) return;
  const size_t length = syllabifier_->input().size();
  for (const auto& rule : aux->rules) {
    if (rule.first || (rule.offset > start_ && rule.offset <= start_ + length)) {
      aux_ = aux;
      return;
    }
  }
}

bool ScriptTranslation::AuxAllows(size_t from, size_t to, const DictEntry& entry) const {
  if (!aux_) return true;
  vector<uint32_t> chars;
  bool decoded = false;
  vector<size_t> ends;
  bool walked = false;
  for (const auto& rule : aux_->rules) {
    if (!decoded) {
      for (const char* p = entry.text.c_str(); *p;) chars.push_back(utf8::unchecked::next(p));
      decoded = true;
    }
    size_t index;
    if (rule.first) {
      if (from != 0) continue;
      index = 0;
    } else {
      if (rule.offset <= start_) continue;
      const size_t at = rule.offset - start_;
      if (at <= from || at > to) continue;
      if (!walked) {
        // A word found by completion reads only its first matching_code_size syllables here.
        Code code = entry.code;
        if (entry.IsPredictiveMatch()) code.resize(entry.matching_code_size);
        ends = syllabifier_->SyllableEnds(code, from, to);
        walked = true;
      }
      const auto found = std::find(ends.begin(), ends.end(), at);
      if (found != ends.end() && ends.size() == chars.size())
        index = found - ends.begin();
      else if (at == to && !chars.empty())
        index = chars.size() - 1;  // the word ends there: its last character
      else
        return false;  // the condition falls inside a word whose syllables cannot be told apart
    }
    if (index >= chars.size() || !rule.chars.count(chars[index])) return false;
  }
  return true;
}

bool ScriptTranslation::AuxAllowsSentence(const Sentence& sentence) const {
  if (sentence.start() < start_) return true;
  size_t from = sentence.start() - start_;
  const auto& words = sentence.components();
  const auto& lengths = sentence.word_lengths();
  if (words.size() != lengths.size()) return AuxAllows(from, sentence.end() - start_, sentence.entry());
  for (size_t i = 0; i < words.size(); ++i) {
    const size_t to = from + lengths[i];
    if (!AuxAllows(from, to, words[i])) return false;
    from = to;
  }
  return true;
}

void ScriptTranslation::ApplyAuxToPhrases() {
  if (phrase_) {
    for (auto& bucket : *phrase_) {
      const size_t len = bucket.first;
      bucket.second.AddFilter([this, len](an<DictEntry> entry) { return AuxAllows(0, len, *entry); });
    }
    for (auto it = phrase_->begin(); it != phrase_->end();)
      it = it->second.exhausted() ? phrase_->erase(it) : std::next(it);
    phrase_iter_ = phrase_->rbegin();
  }
  if (user_phrase_) {
    for (auto& bucket : *user_phrase_) {
      const size_t len = bucket.first;
      bucket.second.AddFilter([this, len](an<DictEntry> entry) { return AuxAllows(0, len, *entry); });
    }
    for (auto it = user_phrase_->begin(); it != user_phrase_->end();)
      it = it->second.exhausted() ? user_phrase_->erase(it) : std::next(it);
    user_phrase_iter_ = user_phrase_->rbegin();
  }
}

deque<an<Sentence>> ScriptTranslation::MakeAuxSentences(Dictionary* dict, UserDictionary* user_dict, int count) {
  const WordGraph graph = PrepareForMakingSentence(dict, user_dict);
  t9_own_sentence_graph_.clear();
  for (const auto& start : graph)
    for (const auto& end : start.second)
      for (const auto& entry : end.second)
        if (AuxAllows(start.first, end.first, *entry))
          t9_own_sentence_graph_[start.first][end.first].push_back(entry);
  t9_sentence_graph_ = &t9_own_sentence_graph_;
  const size_t interpreted = syllabifier_->syllable_graph().interpreted_length;
  const string preceding = translator_->GetPrecedingText(start_);
  deque<an<Sentence>> sentences;
  if (count > 1) {
    sentences = poet_->MakeSentences(t9_own_sentence_graph_, interpreted, preceding, count,
                                     sentence_cutoff_threshold_);
  } else if (auto sentence = poet_->MakeSentence(t9_own_sentence_graph_, interpreted, preceding)) {
    sentences.push_back(sentence);
  }
  for (auto& sentence : sentences) {
    sentence->Offset(start_);
    sentence->set_syllabifier(syllabifier_);
  }
  return sentences;
}

void ScriptTranslation::DropAuxViolations() {
  sentences_.erase(std::remove_if(sentences_.begin(), sentences_.end(),
                                  [this](const an<Sentence>& s) { return !s || !AuxAllowsSentence(*s); }),
                   sentences_.end());
  if (sentences_.empty()) learned_first_ = false;
}

// 全量建图（上游 1.17.0 从 MakeSentence 抽出）；这里并入多源查询
// LookupAll（单次遍历收集全部 start 桶），供 MakeSentence 全量回退与
// MakeSentences 共用。
WordGraph ScriptTranslation::PrepareForMakingSentence(
    Dictionary* dict,
    UserDictionary* user_dict) {
  const int kMaxSyllablesForUserPhraseQuery = 5;
  const auto& syllable_graph = syllabifier_->syllable_graph();
  const bool bounded_t9 = translator_->incremental_state() &&
      translator_->incremental_state()->enabled && IsT9NumericInput(syllabifier_->input());
  WordGraph result;
  if (user_dict) {
    UserDictionary::Batch batch(user_dict);
    for (const auto& x : syllable_graph.edges) {
      EnrollEntries(result[x.first],
                    user_dict->Lookup(syllable_graph, x.first,
                                      kMaxSyllablesForUserPhraseQuery), x.first);
    }
  }
  WordGraph system_graph;
  // 辅助码的图按条件筛过，不读也不存前缀缓存。
  if (const auto* cached = aux_ ? nullptr : translator_->FindPrefixGraph(syllabifier_->input())) {
    system_graph = *cached;
  } else {
    vector<size_t> starts;
    starts.reserve(syllable_graph.edges.size());
    for (const auto& x : syllable_graph.edges)
      starts.push_back(x.first);
    // Bound hypothesis expansion, not input length, candidate count or editor
    // commands. Full-cover dictionary/user phrase lookup in Evaluate is unchanged.
    constexpr size_t kT9SentenceBeamWidth = 8;
    auto sys_buckets = dict->LookupAll(syllable_graph, starts,
        &translator_->blacklist(), false, 0, bounded_t9 && !aux_ ? kT9SentenceBeamWidth : 0);
    for (auto& kv : sys_buckets)
      EnrollEntries(bounded_t9 ? system_graph[kv.first] : result[kv.first], kv.second, kv.first);
    if (!aux_) translator_->RememberPrefixGraph(syllabifier_->input(), system_graph);
  }
  if (!bounded_t9) return result;
  for (const auto& start : system_graph) {
    for (const auto& end : start.second) {
      auto& merged = result[start.first][end.first];
      for (const auto& entry : end.second) {
        if (merged.size() >= translator_->max_homophones()) break;
        merged.push_back(entry);
      }
    }
  }
  return result;
}

}  // namespace rime
