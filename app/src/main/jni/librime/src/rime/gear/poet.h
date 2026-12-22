//
// Copyright RIME Developers
// Distributed under the BSD License
//
// simplistic sentence-making
//
// 2011-10-06 GONG Chen <chen.sst@gmail.com>
//

#ifndef RIME_POET_H_
#define RIME_POET_H_

#include <rime/common.h>
#include <rime/translation.h>
#include <rime/gear/translator_commons.h>
#include <rime/gear/contextual_translation.h>

namespace rime {

using WordGraph = map<int, map<int, DictEntryList>>;

class Grammar;
class Language;
struct Line;

class Poet {
 public:
  // CyIME: first/last-word penalty, also used by the 26-key sentence rescoring.
  double PositionAdjust(const string& text, bool first, bool rear) const;
  // CyIME: the weight MakeSentences gives a sentence of this one word (t9/initials_choices compares whole words with
  // sentences made of words).
  double WordWeight(const DictEntry& entry, const string& preceding_text) const;
  // Line "less", used to compare composed line of the same input range.
  using Compare = function<bool(const Line&, const Line&)>;

  static bool CompareWeight(const Line& one, const Line& other);
  static bool LeftAssociateCompare(const Line& one, const Line& other);

  // 前向搜索的中间状态（beam states），用于 T9 增量造句。
  // 对调用方不透明：MakeSentence 把状态存入 lattice，
  // MakeSentenceIncremental 复用并就地推进。
  // Lattice 中的 Line 指向传入 WordGraph 的词条与 lattice 内部前驱，
  // 复用时必须传入同一个（由调用方缓存的）WordGraph 对象。
  class Lattice {
   public:
    Lattice() = default;
    virtual ~Lattice() = default;

    // 生成该状态时造句的 total_length（= interpreted_length）
    size_t total_length = 0;
  };

  Poet(const Language* language,
       Config* config,
       Compare compare = CompareWeight);
  ~Poet();

  an<Sentence> MakeSentence(const WordGraph& graph,
                            size_t total_length,
                            const string& preceding_text,
                            an<Lattice>* lattice = nullptr);

  // 上游 1.17.0：多句候选。
  deque<an<Sentence>> MakeSentences(const WordGraph& graph,
                                    size_t total_length,
                                    const string& preceding_text,
                                    size_t count,
                                    double cutoff_threshold);

  // 增量造句：graph 在上一次造句（lattice->total_length 为当时的
  // total_length）的 WordGraph 基础上追加了新桶（end 更大的词条组），
  // 复用上次的前向搜索状态，只计算新增位置，结果与全量重跑完全一致。
  // 失败返回 nullptr，调用方应回退全量 MakeSentence。
  an<Sentence> MakeSentenceIncremental(const WordGraph& graph,
                                       size_t total_length,
                                       const string& preceding_text,
                                       an<Lattice>& lattice);

  template <class TranslatorT>
  an<Translation> ContextualWeighted(an<Translation> translation,
                                     const string& input,
                                     size_t start,
                                     TranslatorT* translator) {
    if (!translator->contextual_suggestions() || !grammar_) {
      return translation;
    }
    auto preceding_text = translator->GetPrecedingText(start);
    if (preceding_text.empty()) {
      return translation;
    }
    return New<ContextualTranslation>(translation, input, preceding_text,
                                      grammar_.get());
  }

 private:
  template <class Strategy>
  struct TypedLattice;

  template <class Strategy>
  using StateMap = map<int, typename Strategy::State>;

  // 把 start_pos 的出边（end_pos >= min_end_pos）展开进 states。
  // rear_end_pos：is_rear 判定的终点位置；exclude_single_word：是否
  // 排除 0→rear_end_pos 的单词边。
  template <class Strategy>
  void ExpandEdges(StateMap<Strategy>& states,
                   size_t start_pos,
                   const map<int, DictEntryList>& edges,
                   size_t min_end_pos,
                   size_t rear_end_pos,
                   bool exclude_single_word,
                   const string& preceding_text);

  template <class Strategy>
  an<Sentence> ExtractBestSentence(const StateMap<Strategy>& states,
                                   size_t total_length) const;

  template <class Strategy>
  an<Sentence> MakeSentenceWithStrategy(const WordGraph& graph,
                                        size_t total_length,
                                        const string& preceding_text,
                                        an<Lattice>* lattice);

  template <class Strategy>
  an<Sentence> MakeSentenceIncrementalWithStrategy(
      TypedLattice<Strategy>& lattice,
      const WordGraph& graph,
      size_t total_length,
      const string& preceding_text);

  const Language* language_;
  the<Grammar> grammar_;
  Compare compare_;
  // CyIME: a sentence-final particle (吧, 呗, 呢…; translator/sentence_position_final_only) is penalised
  // as the first word of a composed sentence. Only first-ness is used: it never changes while the input
  // grows, so the incremental lattice stays valid.
  set<string> final_only_;
  // Words that start a verb phrase (把, 被; translator/sentence_position_initial_only) pay the same
  // penalty as the last word: shuoshuobei is 说说呗, not 说说被. The incremental lattice recomputes the old
  // end as a non-final position before extending it, so this stays consistent with a full rerun.
  set<string> initial_only_;
  double position_penalty_ = 0.0;
  // CyIME: translator/sentence_other_prefixes. After its max_sentences best, MakeSentences adds up to this many
  // sentences whose words before the last differ from all of those: for each such prefix its best ending, heaviest
  // first (0: none, as upstream). The n-best alone is often one frequent word with different last characters
  // (yuyanguo: 语言过 语言国 语言果 语言锅 left 预言过 out of the four the word model chooses from). A limit per
  // prefix inside the n-best was tried and dropped: it removed endings the model needed (biebao: 别抱).
  int sentence_other_prefixes_ = 0;
  // Off for input longer than translator/sentence_word_max_syllables (set by the script translator before it
  // makes sentences): there the added sentences changed no fixture result and cost time on every key.
  bool other_prefixes_enabled_ = true;

 public:
  void EnableOtherPrefixes(bool enabled) { other_prefixes_enabled_ = enabled; }
};

}  // namespace rime

#endif  // RIME_POET_H_
