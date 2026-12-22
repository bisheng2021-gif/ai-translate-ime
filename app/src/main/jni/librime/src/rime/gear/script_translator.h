//
// Copyright RIME Developers
// Distributed under the BSD License
//
// 2011-08-07 GONG Chen <chen.sst@gmail.com>
//
#ifndef RIME_SCRIPT_TRANSLATOR_H_
#define RIME_SCRIPT_TRANSLATOR_H_

#include <limits>
#include <map>
#include <mutex>
#include <unordered_map>
#include <rime/common.h>
#include <rime/translation.h>
#include <rime/translator.h>
#include <rime/algo/algebra.h>
#include <rime/gear/memory.h>
#include <rime/gear/poet.h>
#include <rime/gear/translator_commons.h>

namespace rime {

class Code;
class Corrector;
struct DictEntry;
class Dictionary;
struct SyllableGraph;
class UserDictionary;
struct T9JointCache;

// T9（九键）快速输入的增量 compose 缓存（每个 translator 实例一份）。
// 仅对「单段起点 + 编码串严格追加 + 纪元/词典版本未变」的查询生效，
// 其余情况自动回退全量路径；对全拼等多段输入不产生任何行为差异。
// CyIME 辅助码: conditions the keyboard put on single characters (context property cyime_aux, see
// script_translator.cc). first: the first character of a word or sentence starting the segment; otherwise the
// character whose syllable ends at input offset `offset`.
struct CyimeAuxQuery : std::enable_shared_from_this<CyimeAuxQuery> {
  struct Rule {
    bool first = false;
    size_t offset = 0;
    hash_set<uint32_t> chars;
  };
  vector<Rule> rules;
  string input;  // the "=" line: the input when the conditions were set
  bool has_input = false;
  static an<CyimeAuxQuery> Parse(const string& spec);
  // The conditions that still hold for the current input (nullptr: none).
  an<CyimeAuxQuery> For(const string& current);
  bool Holds(const Rule& rule, const string& current) const;
};

struct ScriptIncrementalState {
  bool enabled = false;            // 配置 translator/incremental_compose
  string input;                    // 上次参与合成的查询输入（段内编码串）
  size_t interpreted_length = 0;   // 上次音节图解释长度
  uint64_t composition_epoch = 0;  // 上次合成时的 Context 纪元
  uint64_t user_dict_tick = 0;     // 上次合成时的用户词典版本
  uint32_t dict_checksum = 0;      // prism 指纹，防词典重部署后误用
  uint32_t schema_checksum = 0;
  string preceding_text;           // 上次 GetPrecedingText(0) 结果
  WordGraph graph;                 // 桶缓存（旧桶复用，新桶追加）
  an<Poet::Lattice> lattice;       // Poet 前向搜索状态
  SyllableGraphCache syllable_cache;  // 音节图增量缓存（syllabifier 持有）
  bool has_graph = false;          // graph/lattice 与上述指纹配套有效

  // Exact system-dictionary numeric-prefix results, also usable on backspace.
  // User entries are always queried afresh; their deletion/decay does not
  // necessarily advance the dictionary's learning tick.
  struct PrefixGraph { string input; WordGraph graph; size_t units; };
  deque<PrefixGraph> prefix_graphs;
  size_t prefix_graph_units = 0;
  uint32_t prefix_dict_checksum = 0;
  uint32_t prefix_schema_checksum = 0;
  hash_set<string> prefix_blacklist;
};

class ScriptTranslator : public Translator,
                         public Memory,
                         public TranslatorOptions {
 public:
  ScriptTranslator(const Ticket& ticket);
  // CyIME: translator/cyime_doubled_letter_correction (off by default).
  bool doubled_letter_correction() const;

  virtual an<Translation> Query(const string& input,
                                const Segment& segment) override;
  virtual bool Memorize(const CommitEntry& commit_entry) override;
  virtual bool ProcessSegmentOnCommit(CommitEntry& commit_entry,
                                      const Segment& seg) override;

  // Lifetime-bound cache of detached T9 paths; defined in the generated TU.
  an<T9JointCache> t9_joint_cache;

  string FormatPreedit(const string& preedit);
  string Spell(const Code& code);
  string GetPrecedingText(size_t start) const;
  bool UpdateElements(const CommitEntry& commit_entry);

  // ── T9 增量 compose（详见 ScriptIncrementalState）──
  ScriptIncrementalState* incremental_state() { return incremental_.get(); }
  // 守卫：单段起点 + 严格追加 + 纪元/词典版本未变；通过时输出旧解释长度
  bool TryBeginIncremental(const string& input,
                           UserDictionary* user_dict,
                           size_t* old_interpreted);
  // 一轮合成结束后更新缓存指纹；cacheable=false 时作废桶/lattice 缓存
  void CommitIncremental(const string& input,
                         size_t interpreted_length,
                         UserDictionary* user_dict,
                         const string& preceding_text,
                         bool cacheable);

  const WordGraph* FindPrefixGraph(const string& input);
  // CyIME 辅助码: the last cyime_aux property read and its parsed conditions.
  string aux_spec_;
  an<CyimeAuxQuery> aux_query_;
  // CyIME 双拼辅助码自动识别: the last cyime_aux_auto property read and its shape table (code -> characters).
  string auto_aux_spec_;
  hash_map<string, hash_set<uint32_t>> auto_aux_;
  const void* auto_aux_max_table_ = nullptr;
  uint32_t auto_aux_max_checksum_ = 0;
  double auto_aux_table_max_weight_ = 0.0;
  double AutoAuxTableMaxWeight();
  static void ParseAutoAuxTable(const string& table, hash_map<string, hash_set<uint32_t>>* out);
  an<Translation> WithAutoAux(an<Translation> plain, const string& input, const Segment& segment,
                              bool enable_user_dict, an<CyimeAuxQuery> active_aux = nullptr);
  void RememberPrefixGraph(const string& input, const WordGraph& graph);

  bool ConcatenatePhrases(CommitEntry& commit_entry,
                          const vector<an<Phrase>>& phrases);
  bool SaveCommitEntry(CommitEntry& commit_entry);

  // options
  int max_homophones() const { return max_homophones_; }
  int sentence_char_homophones() const { return sentence_char_homophones_; }
  int sentence_word_homophones() const { return sentence_word_homophones_; }
  double sentence_near_homophone_margin() const { return sentence_near_homophone_margin_; }
  // CyIME: t9/correction_lead_bias, see ScriptTranslation's constructor. 0 on a helper prism.
  double correction_lead_bias() const { return correction_lead_bias_; }
  // CyIME: translator/cyime_extra_letter_sentences, see EnrollEntries.
  bool extra_letter_sentences() const { return extra_letter_sentences_; }
  // CyIME: t9/extra_corrections_pay_margin, see T9RescoreSentences (the choice among corrected sentences when the
  // typed letters hold stray initials). Off on a helper prism.
  bool extra_corrections_pay_margin() const { return extra_corrections_pay_margin_; }
  // CyIME: t9/stray_correction_margin, see T9RescoreSentences. Unset (and on a helper prism): -infinity.
  double stray_correction_margin() const { return stray_correction_margin_; }
  // CyIME: the scheme's own translator, not a helper prism (cyime_omission, read after a pause, whose readings are
  // corrections): only it adds the sentences built with the word model (t9/model_sentences).
  bool scheme_translator() const { return scheme_translator_; }
  int sentence_word_max_syllables() const { return sentence_word_max_syllables_; }
  int sentence_short_max_sentences() const { return sentence_short_max_sentences_; }
  int spelling_hints() const { return candidate_comments() ? 100 : spelling_hints_; }
  bool always_show_comments() const { return candidate_comments() || always_show_comments_; }
  bool complete_short_prefix() const { return complete_short_prefix_; }
  bool preserve_final_ne() const { return preserve_final_ne_; }
  bool prefer_sentence_prefix() const { return prefer_sentence_prefix_; }
  bool enable_word_completion() const { return enable_word_completion_; }
  int max_word_length() const { return max_word_length_; }
  int core_word_length() const;

 protected:
  int max_homophones_ = 1;
  // CyIME: single characters a composed sentence may choose from per syllable. max_homophones keeps
  // only the top one (吧 for ba), so a later rule could never pick 把 at the start of a sentence; words
  // stay at max_homophones so abbreviations do not gain extra word choices.
  int sentence_char_homophones_ = 0;
  // CyIME: words a composed sentence may choose from per span of letters (sentence_word_homophones; 0 or 1: only
  // the top one, as max_homophones 1 did). With one word, liangkuaile could only be 两块 + 了: 凉快, the second word
  // read liang'kuai, never reached a sentence, whatever the word model thought of 凉快了. Used only for input of at
  // most sentence_word_max_syllables syllables (vowel groups of the typed letters; 0: any length): in long
  // sentences the second words gave the word model more ways to go wrong than right (2026-11-12, cloud engine,
  // 68843 short phrases: 2503 fixed, 227 changed; but 我用纸折成了一个纸船 became 我用指着成了一个只穿).
  int sentence_word_homophones_ = 0;
  // CyIME: a composed sentence may also choose the second dictionary word of a span of letters when its
  // dictionary weight is within this much (natural log) of the first word's (chong le: 冲了 49707, 充了 13049, so the
  // word model can decide between 冲了一百元 and 充了一百元). 0: off.
  double sentence_near_homophone_margin_ = 0.0;
  double correction_lead_bias_ = 0.0;
  // CyIME: words read by leaving out the second press of a key pressed twice (cyime_extra_letter_correction:
  // woomen, wozzheng) may join sentences, weighed like any correction. Off: they are only listed as words of
  // the whole input, and a sentence typed with one key pressed twice is never corrected (2026-11-17, cloud
  // engine, 81 real messages typed with one doubled key: no first choice right, the corrected sentence never
  // made). A neighbour touched with a key (zhpng) stays out of sentences: with it, 打我家 read as 到家 and a
  // sentence with a neighbour-key slip elsewhere lost its right correction (9 of 2000).
  bool extra_letter_sentences_ = false;
  bool extra_corrections_pay_margin_ = false;
  double stray_correction_margin_ = -std::numeric_limits<double>::infinity();
  bool scheme_translator_ = false;
  int sentence_word_max_syllables_ = 0;
  // CyIME: sentences made for input of at most sentence_word_max_syllables syllables, where more than
  // max_sentences (0: the same). The word model chooses among the sentences Rime ranks best by dictionary weight;
  // of the short phrases it still got wrong with four, the right one was not among them 1469 times in 1555
  // (shazhushi: 杀猪是 刹住是 啥注释 啥主食, no 杀猪时). Long input keeps max_sentences: more cost 2 to 5% per key there.
  int sentence_short_max_sentences_ = 0;
  int spelling_hints_ = 0;
  int max_word_length_ = 0;
  int core_word_length_ = 0;
  bool always_show_comments_ = false;
  bool enable_correction_ = false;
  bool enable_word_completion_ = false;
  bool complete_short_prefix_ = false;
  bool preserve_final_ne_ = false;
  bool prefer_sentence_prefix_ = false;
  bool incremental_enabled_ = true;
  // CyIME: FormatPreedit and Spell depend on their argument alone (the formatters are loaded once), and the
  // candidates of a key repeat a few spans and readings many times over: every key formats the first 64
  // candidates, six regular expressions each. What was formatted before is looked up instead (2026-11-17, cloud
  // engine: the two took 9% of the instructions of a key).
  std::mutex format_memo_mutex_;
  std::unordered_map<string, string> preedit_memo_;
  std::map<Code, string> spelling_memo_;
  the<Corrector> corrector_;
  the<Poet> poet_;
  the<ScriptIncrementalState> incremental_;
  vector<an<Phrase>> queue_;
  vector<an<Phrase>> picked_;  // CyIME: picked by hand in this commit, preferred after it is saved

 private:
  bool PreparePrefixGraphCache(const string& input);
};

}  // namespace rime

#endif  // RIME_SCRIPT_TRANSLATOR_H_
