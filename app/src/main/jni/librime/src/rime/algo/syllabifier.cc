//
// Copyright RIME Developers
// Distributed under the BSD License
//
// 2011-07-12 Zou Xu <zouivex@gmail.com>
// 2012-02-11 GONG Chen <chen.sst@gmail.com>
//
#include <algorithm>
#include <cmath>
#include <queue>
#include <string_view>
#include <boost/range/adaptor/reversed.hpp>
#include <rime/algo/syllabifier.h>
#include <rime/dict/corrector.h>
#include <rime/dict/prism.h>
#include "syllabifier.h"

namespace rime {
using namespace corrector;

using Vertex = pair<size_t, SpellingType>;
using VertexQueue =
    std::priority_queue<Vertex, vector<Vertex>, std::greater<Vertex>>;

// 權重階梯：
// 1. 全拼：用戶完整輸入了所有編碼。Penalty = 0
// 2. 簡拼：用戶輸入了縮寫，明確希望匹配某個字。Penalty ≈ -2.3
// 3. 補全 (Completion)：用戶還沒打完，算法瞎猜的。Penalty ≈ -3.0
const double kCompletionPenalty = -2.995732273553991;      // log(0.05)
const double kCorrectionCredibility = -4.605170185988091;  // log(0.01)

// ── T9 增量音节图缓存：正确性要点（见 syllabifier.h 的 SyllableGraphCache）──
// 1. 图构建分四段，均为确定性的纯函数：BFS → 剪枝 → 补全 → Transpose。
//    缓存保存 BFS 段的输出（剪枝前），追加数字时在缓存图上续跑 BFS，
//    再对整图重跑剪枝与补全 —— 与整串全量重跑逐位一致。
// 2. BFS 逐位复现的归纳基础：输入前缀相同时，旧区域内每个顶点的
//    入边集合与首次弹出类型完全一致（darts CommonPrefixSearch 对更长
//    后缀的匹配是旧匹配的超集，旧区域内的边逐条重现），min-heap 按
//    (位置, 类型) 弹出，旧位置全部先于新位置被处理。因此把缓存顶点
//    按缓存类型重新入队扩展，即得到全量重跑的 BFS 输出。
// 3. 缓存准入：仅无 corrector（纠错边依赖查询时上下文）、非
//    strict_spelling（边属性依赖 input.length()）、输入全为数字
//    （分隔符跳转与输入长度相关，已由数字+无数字分隔符守卫排除）、
//    分隔符不含数字。其余输入（全拼等）走原始全量路径，零影响。
// 4. 缓存快照在补全之前：补全边每轮随输入末尾变化，绝不入缓存；
//    indices 存指针，缓存图中始终为空，每轮由 Transpose 重建。
// 5. prism 以 dict/schema 校验和为指纹：重新部署词典后指纹变化，
//    自动回退全量路径，不会拿旧图配新词典。

// CyIME: nine keys. When the end is reached through an initial alone (the first digit of a syllable, or after a
// slip), nothing removed the initial readings of the digits before it: a long sentence looked every digit up as
// an initial again, that key cost many times an ordinary one, and the whole sentence could jump to another
// reading for that one key (2026-11-26: 最后我搞了俩月 turned into 最后一年了俩月 at each such key).
// Input of up to kT9SettledMinDigits digits is left alone (initials only: 293 不知道, 7674 什么时候). In a longer one
// an initial reading is dropped when the digits read in full to kT9SettledWindow digits or more past its end.
// The window is one digit so that such a key differs from the key before it in the last rows only and the
// decoder reuses the rest: with a wider window some keys did more work than before (2 to 4 digits: 595 to 1673
// of 16589 keys), with one digit none did.
// settled[i]: how far the digits read in full, counted from a position at or before i that the kept readings
// still reach from the start; -1 when nothing does. The graph stays connected: the farthest such point is
// reached through kept readings only (full ones, and initials this rule kept), and no reading that ends after
// it is dropped.
static const int kT9SettledWindow = 1;
static const size_t kT9SettledMinDigits = 8;

static vector<int> T9SettledUntil(const SyllableGraph& graph, const string& input, size_t farthest) {
  vector<int> settled(farthest + 1, -1);
  set<int> connected{static_cast<int>(farthest)};
  map<int, int> full_until;
  for (auto v = graph.vertices.rbegin(); v != graph.vertices.rend(); ++v) {
    const int at = static_cast<int>(v->first);
    if (at >= static_cast<int>(farthest)) continue;
    const auto edges = graph.edges.find(at);
    if (edges == graph.edges.end()) continue;
    int until = -1;
    for (const auto& to : edges->second) {
      const int end = static_cast<int>(to.first);
      if (!connected.count(end)) continue;
      connected.insert(at);
      if (std::any_of(to.second.begin(), to.second.end(), [](const auto& spelling) {
            return spelling.second.type < kAbbreviation && !spelling.second.is_correction; })) {
        const auto next = full_until.find(end);
        until = (std::max)(until, next == full_until.end() ? end : (std::max)(end, next->second));
      }
    }
    if (until >= 0) full_until[at] = until;
  }
  set<int> reached{0};
  int front = -1;
  for (int i = 0; i < static_cast<int>(farthest); ++i) {
    const bool here = reached.count(i) > 0;
    if (here) {
      const auto at = full_until.find(i);
      if (at != full_until.end()) front = (std::max)(front, at->second);
    }
    settled[i] = front;
    const auto edges = graph.edges.find(i);
    if (!here || edges == graph.edges.end()) continue;
    for (const auto& to : edges->second) {
      const int end = static_cast<int>(to.first);
      if (!connected.count(end)) continue;
      const bool tail = to.first == input.size() ||
          (to.first > 0 && to.first <= input.size() && input[to.first - 1] == '\'');
      const bool initials_kept = tail || front < end + kT9SettledWindow;
      if (std::any_of(to.second.begin(), to.second.end(), [&](const auto& spelling) {
            return spelling.second.is_correction || spelling.second.type < kAbbreviation ||
                (spelling.second.type == kAbbreviation && initials_kept); }))
        reached.insert(end);
    }
  }
  return settled;
}

// 判断字符串是否全为数字（九键输入特征；全拼等字母输入不命中）
static bool IsAllDigits(const string& s) {
  if (s.empty())
    return false;
  for (char c : s) {
    if (c < '0' || c > '9')
      return false;
  }
  return true;
}

int Syllabifier::BuildSyllableGraph(const string& input,
                                    Prism& prism,
                                    SyllableGraph* graph) {
  return BuildSyllableGraph(input, prism, graph, nullptr);
}

int Syllabifier::BuildSyllableGraph(const string& input,
                                    Prism& prism,
                                    SyllableGraph* graph,
                                    SyllableGraphCache* cache) {
  if (input.empty())
    return 0;

  // ── T9 增量快速路径 ──
  // 条件：无 corrector + 非 strict_spelling + 输入全数字 + 缓存可扩展；
  // 任一条件不满足自动走全量路径，行为与旧版完全一致。
  if (cache && !corrector_ && !strict_spelling_ && IsAllDigits(input) &&
      TryExtendSyllableGraph(input, prism, graph, cache)) {
    return (int)graph->interpreted_length;
  }

  size_t farthest = 0;
  VertexQueue queue;
  queue.push(Vertex{0, kNormalSpelling});  // start

  while (!queue.empty()) {
    Vertex vertex(queue.top());
    queue.pop();
    size_t current_pos = vertex.first;

    // record a visit to the vertex
    if (graph->vertices.find(current_pos) == graph->vertices.end()) {
      graph->vertices.insert(vertex);  // preferred spelling type comes first
    } else {
      //      graph->vertices[current_pos] =
      //          std::min(vertex.second, graph->vertices[current_pos]);
      continue;  // discard worse spelling types
    }

    if (current_pos > farthest)
      farthest = current_pos;

    // consume leading delimiters
    size_t begin_pos = current_pos;
    while (begin_pos < input.length() &&
           delimiters_.find(input[begin_pos]) != string::npos)
      ++begin_pos;
    DLOG(INFO) << "current_pos: " << current_pos
               << ", begin_pos: " << begin_pos;

    // see where we can go by advancing a syllable
    vector<Prism::Match> matches;
    set<SyllableId> exact_match_syllables;
    std::string_view current_input(input.data() + begin_pos,
                                   input.length() - begin_pos);
    prism.CommonPrefixSearch(current_input, &matches);
    // CyIME: a doubled letter typed once where two syllables meet (chengong for cheng'gong, xianguan,
    // jinian for jin'nian) is a correction ending before the letter the next syllable starts with.
    set<std::pair<SyllableId, size_t>> doubled;
    set<std::pair<SyllableId, size_t>> extra;
    if (corrector_ && corrector_->CorrectsDoubledLetters()) {
      const size_t typed = matches.size();
      for (size_t i = 0; i < typed; ++i) {
        const size_t length = matches[i].length;
        if (length == 0 || length >= current_input.length()) continue;
        const char next = current_input[length];
        if (next != 'n' && !(next == 'g' && current_input[length - 1] == 'n')) continue;
        SyllableId spelled;
        if (prism.GetValue(string{current_input.substr(0, length)} + next, &spelled)) {
          matches.push_back({spelled, length});
          doubled.insert({spelled, length});
        }
      }
    }
    // CyIME: one letter typed too many inside a syllable reads as that syllable spanning the extra
    // letter, when the letter looks like an extra key press (zhonng: a key pressed twice; zhpng: o's
    // neighbour p touched with it). Spans the typed letters already spell are left alone.
    if (corrector_ && corrector_->CorrectsExtraLetters() && current_input.length() >= 3) {
      set<size_t> typed_spans;
      for (const auto& m : matches) typed_spans.insert(m.length);
      const size_t last = (std::min)(current_input.length(), size_t{7}) - 1;
      for (size_t k = 1; k < last; ++k) {
        if (k >= 2 && current_input[k] == current_input[k - 1]) continue;  // same as dropping k - 1
        if (!corrector_->IsExtraKeyPress(current_input[k], current_input[k - 1], current_input[k + 1]))
          continue;
        string shortened{current_input.substr(0, k)};
        shortened.append(current_input.substr(k + 1));
        vector<Prism::Match> found;
        prism.CommonPrefixSearch(shortened, &found);
        for (const auto& f : found) {
          const size_t length = f.length + 1;
          if (f.length <= k || typed_spans.count(length) || doubled.count({f.value, length}))
            continue;
          matches.push_back({f.value, length});
          doubled.insert({f.value, length});
          // The same key pressed twice (woomen, wozzheng), not a neighbour touched with it (dawojia read as
          // daojia): only that reading may join sentences, see ScriptTranslator::extra_letter_sentences_.
          // Not the last two letters of the input when the letter is a syllable of its own (dianhuaa): 电话啊 is
          // typed that way, and a clause ends like that more often than with a key pressed twice (0.59% of 30772
          // real messages against 0.3% in the finger-model typing of them), while the sentence without the
          // particle is a word shorter and led on that alone (给我回个电话啊 -> 给我回个电话).
          if (current_input[k] == current_input[k - 1] || current_input[k] == current_input[k + 1]) {
            bool final_particle = false;
            SyllableId alone;
            if (begin_pos + length == input.length() && k + 2 == length && current_input[k] == current_input[k + 1] &&
                prism.GetValue(string(1, current_input[k]), &alone)) {
              // A syllable spelled in full by the one letter (a, o, e), not the first letter of others.
              for (auto accessor = prism.QuerySpelling(alone); !accessor.exhausted(); accessor.Next()) {
                const auto props = accessor.properties();
                if (props.type == kNormalSpelling && !props.is_correction) { final_particle = true; break; }
              }
            }
            if (!final_particle) extra.insert({f.value, length});
          }
        }
      }
    }
    if (corrector_) {
      for (auto& m : matches) {
        if (!doubled.count({m.value, m.length})) exact_match_syllables.insert(m.value);
      }
      Corrections corrections;
      // CyIME: far from the end of long input only where the typed letters stop reading in full (stray initial
      // correction, see MarkStrayInitials); elsewhere the extra search cost time on every key for nothing.
      // With neighbour correction off only a spot where the typed letters start no spelling is searched.
      if ((matches.empty() || !corrector_->CorrectsOnlyUnreadable()) &&
          (current_input.length() <= 32 || !corrector_->CorrectsStrayInitials() ||
           !ReadsInFull(prism, current_input)))
        corrector_->ToleranceSearch(prism, string{current_input}, &corrections,
                                    5);
      for (const auto& m : corrections) {
        for (auto accessor = prism.QuerySpelling(m.first);
             !accessor.exhausted(); accessor.Next()) {
          auto props = accessor.properties();
          if (props.type == kNormalSpelling && !props.is_correction) {
            matches.push_back({m.first, m.second.length});
            break;
          }
        }
      }
      // CyIME: the final g left off (yianzhuan for 已安装, xiwan for 希望: 600 of the 1500 most common words end
      // in ng). Where the letters up to the end of the input spell a syllable in -n and one more g spells another,
      // that syllable is a correction over the same letters, weighed like any correction. Only at the end of the
      // input: inside it the after-pause omission lookup still applies.
      if (corrector_->CorrectsFinalG() && current_input.length() >= 2 && current_input.back() == 'n' &&
          std::any_of(matches.begin(), matches.end(),
                      [&](const Prism::Match& m) { return m.length == current_input.length(); })) {
        SyllableId spelled;
        if (prism.GetValue(string{current_input} + 'g', &spelled) && !exact_match_syllables.count(spelled)) {
          for (auto accessor = prism.QuerySpelling(spelled); !accessor.exhausted(); accessor.Next()) {
            auto props = accessor.properties();
            if (props.type == kNormalSpelling && !props.is_correction) {
              matches.push_back({spelled, current_input.length()});
              break;
            }
          }
        }
      }
    }

    size_t leading_gap = begin_pos - current_pos;
    if (!matches.empty()) {
      auto& end_vertices(graph->edges[current_pos]);
      for (const auto& m : matches) {
        if (m.length == 0)
          continue;
        size_t end_pos = current_pos + leading_gap + m.length;
        // consume trailing delimiters
        while (end_pos < input.length() &&
               delimiters_.find(input[end_pos]) != string::npos)
          ++end_pos;
        DLOG(INFO) << "end_pos: " << end_pos;
        bool matches_input = (current_pos == 0 && end_pos == input.length());
        SpellingMap& spellings(end_vertices[end_pos]);
        SpellingType end_vertex_type = kInvalidSpelling;
        // when spelling algebra is enabled,
        // a spelling evaluates to a set of syllables;
        // otherwise, it resembles exactly the syllable itself.
        SpellingAccessor accessor(prism.QuerySpelling(m.value));
        while (!accessor.exhausted()) {
          SyllableId syllable_id = accessor.syllable_id();
          EdgeProperties props(accessor.properties());
          if (strict_spelling_ && matches_input &&
              props.type != kNormalSpelling) {
            // disqualify fuzzy spelling or abbreviation as single word
          } else {
            props.end_pos = end_pos;
            // add a syllable with properties to the edge's
            // spelling-to-syllable map
            const bool corrected = corrector_ && (exact_match_syllables.find(m.value) ==
                                                      exact_match_syllables.end() ||
                                                  doubled.count({m.value, m.length}));
            // CyIME: a slip is not read as an initial alone where the schema says so (注音, CorrectsIntoInitials).
            if (corrected && props.type >= kAbbreviation && !corrector_->CorrectsIntoInitials()) {
              accessor.Next();
              continue;
            }
            if (corrected) {
              props.is_correction = true;
              props.credibility = kCorrectionCredibility;
              props.cyime_doubled = doubled.count({m.value, m.length}) > 0;
              props.cyime_extra = extra.count({m.value, m.length}) > 0;
            }
            auto it = spellings.find(syllable_id);
            if (it == spellings.end()) {
              spellings.insert({syllable_id, props});
            } else if (doubled.count({m.value, m.length})) {
              // The typed letters already reach this syllable here (a as an abbreviation of an):
              // a doubled-letter reading must not turn that into a full spelling. It does replace the
              // abbreviation as a correction, though (aniu: an'niu, 按钮).
              if (it->second.type > kNormalSpelling) it->second = props;
            } else if (props.is_correction && !it->second.is_correction) {
              // CyIME (2026-11-29): the letters already read this syllable without a correction (shen as sheng
              // through en/eng 模糊音), and a corrected reading of the same letters (the final g added) must not make
              // that spelling look typed: its type stayed fuzzy only until the correction lowered it to normal, so
              // 女生 for nvshen, 不行 for buxin and 开放 for kaifan led as if typed. A correction over an
              // abbreviation is left as the abbreviation for the same reason.
            } else if (!props.is_correction && it->second.is_correction) {
              // CyIME (2026-11-29): the other way round, a typed reading found after a corrected one of the same
              // syllable replaces it. Kept as a correction, the typed sentence was marked 纠错 and charged as a slip
              // (biedianwoha: 别点我发 through h/f 模糊音 led, 别点我哈 came fourth).
              it->second = props;
            } else {
              it->second.type = (std::min)(it->second.type, props.type);
            }
            // let end_vertex_type be the best (smaller) type of spelling
            // that ends at the vertex
            if (end_vertex_type > props.type && !props.is_correction) {
              end_vertex_type = props.type;
            }
          }
          accessor.Next();
        }
        if (spellings.empty()) {
          DLOG(INFO) << "not spelled.";
          end_vertices.erase(end_pos);
          continue;
        }
        // find the best common type in a path up to the end vertex
        // eg. pinyin "shurfa" has vertex type kNormalSpelling at position 3,
        // kAbbreviation at position 4 and kAbbreviation at position 6
        if (end_vertex_type < vertex.second) {
          end_vertex_type = vertex.second;
        }
        queue.push(Vertex{end_pos, end_vertex_type});
        DLOG(INFO) << "added to syllable graph, edge: [" << current_pos << ", "
                   << end_pos << ")";
      }
    }
  }

  // ── T9 增量缓存：保存 BFS 段输出（剪枝/补全前）的图快照 ──
  // 快照必须取剪枝与补全之前：剪枝会删除顶点/边、补全边随输入末尾变化，
  // 二者每轮全量重跑，不入缓存。此时 Transpose 未执行，indices 为空。
  if (cache) {
    StoreSyllableGraphCache(input, prism, *graph, farthest, cache);
  }

  DLOG(INFO) << "remove stale vertices and edges";
  set<int> good;
  good.insert(farthest);
  // In full pinyin a final n can finish chen or start ne after che. Keep the
  // existing che + n edge alongside chen without opening every n-initial reading.
  SyllableId final_ne = -1;
  if (preserve_final_ne_ && input.size() >= 3 && input.back() == 'n' &&
      farthest == input.size() && graph->edges.count(farthest - 1) &&
      graph->vertices.at(farthest) < kAbbreviation) {
    int spelling = 0;
    if (prism.GetValue("ne", &spelling)) {
      for (auto it = prism.QuerySpelling(spelling); !it.exhausted(); it.Next()) {
        if (it.properties().type == kNormalSpelling && !it.properties().is_correction) {
          final_ne = it.syllable_id();
          break;
        }
      }
    }
  }
  // fuzzy spellings are immune to invalidation by normal spellings
  // CyIME: one key alone keeps the words it starts as well as its own syllable: a single 3 on nine keys,
  // and a single a, e or o on 26 keys (a gave only 啊 阿 吖 锕 腌 呵 嗄, then pages of English; 安 爱 按
  // were gone). They compete by weight with the abbreviation penalty, as on nine keys.
  SpellingType last_type =
      (std::max)(graph->vertices[farthest],
          input.size() == 1 && ((input[0] >= '2' && input[0] <= '9') ||
                                (input[0] >= 'a' && input[0] <= 'z'))
              ? kAbbreviation : kFuzzySpelling);
  // CyIME: while the end is reached only through an initial, nothing here removed the initial readings of the
  // letters before it either. That is every key that starts a syllable (women m), and every key after a slip the
  // letters cannot be read across in full (shj): a long sentence then looked up w o m e n ... as initials again at
  // each such key and cost three times an ordinary key, more with every word. Letters inside a stretch that reads
  // in full (no initials, no corrections) keep only their full readings, as they have when the end is a whole
  // syllable. The last kSpelledInitialsWindow letters of a stretch still keep their initials: short input that
  // happens to spell a syllable is often initials (kad 可爱的, eq 而且, awm 爱我吗). Letters only; nine-key input
  // is unchanged.
  const int kSpelledInitialsWindow = 8;
  const bool spelled_stretches = input.size() > 1 && last_type >= kAbbreviation &&
      input.find_first_not_of("23456789' ") != std::string::npos;
  // spelled_until[i]: the farthest position, still connected to the end, that the letters read in full up to from
  // a position at or before i; -1 when there is none.
  vector<int> spelled_until(farthest + 1, -1);
  if (spelled_stretches) {
    set<int> connected{static_cast<int>(farthest)};
    map<int, int> full_until;
    for (auto v = graph->vertices.rbegin(); v != graph->vertices.rend(); ++v) {
      const int at = static_cast<int>(v->first);
      if (at >= static_cast<int>(farthest)) continue;
      const auto edges = graph->edges.find(at);
      if (edges == graph->edges.end()) continue;
      int until = -1;
      for (const auto& to : edges->second) {
        const int end = static_cast<int>(to.first);
        if (!connected.count(end)) continue;
        connected.insert(at);
        if (std::any_of(to.second.begin(), to.second.end(), [](const auto& spelling) {
              return spelling.second.type < kAbbreviation && !spelling.second.is_correction; })) {
          const auto next = full_until.find(end);
          until = (std::max)(until, next == full_until.end() ? end : (std::max)(end, next->second));
        }
      }
      if (until >= 0) full_until[at] = until;
    }
    int until = -1;
    for (int i = 0; i <= static_cast<int>(farthest); ++i) {
      const auto at = full_until.find(i);
      if (at != full_until.end()) until = (std::max)(until, at->second);
      spelled_until[i] = until;
    }
  }
  const bool t9_settled = last_type >= kAbbreviation && input.size() > kT9SettledMinDigits &&
      input.find_first_not_of("23456789' ") == std::string::npos;
  const vector<int> t9_settled_until = t9_settled ? T9SettledUntil(*graph, input, farthest) : vector<int>();
  // Letters from `from` to `to` lie inside such a stretch, its last kSpelledInitialsWindow letters aside.
  const auto spelled = [&](int from, int to) {
    if (t9_settled) return t9_settled_until[from] >= to + kT9SettledWindow;
    return from >= 0 && spelled_until[from] >= to + kSpelledInitialsWindow;
  };
  for (int i = farthest - 1; i >= 0; --i) {
    if (graph->vertices.find(i) == graph->vertices.end())
      continue;
    // remove stale edges
    for (auto j = graph->edges[i].begin(); j != graph->edges[i].end();) {
      if (good.find(j->first) == good.end()) {
        // not connected
        graph->edges[i].erase(j++);
        continue;
      }
      const SpellingType limit = spelled(i, static_cast<int>(j->first)) ? kFuzzySpelling : last_type;
      // remove disqualified syllables (eg. matching abbreviated spellings)
      // when there is a path of more favored type
      SpellingType edge_type = kInvalidSpelling;
      int whole_mixed_edge = -1;  // IsWholeMixedSpan for this edge, once asked
      for (auto k = j->second.begin(); k != j->second.end();) {
        if (k->second.is_correction) {
          ++k;
          continue;  // Don't care correction edges
        }
        const bool t9_tail_abbreviation =
            k->second.type == kAbbreviation &&
            (j->first == input.size() ||
             (j->first > 0 && j->first <= input.size() && input[j->first - 1] == '\'')) &&
            !input.empty() &&
            input.find_first_not_of("23456789\' ") == std::string::npos;
        // CyIME: likewise a final merged 14-key key (A for a/s) is also the initial of the syllable being
        // typed: QOTEA keeps 我也是 next to 我也啊, as jius gives 就是 on 26 keys. Only merged keys are
        // capitals with abbreviated spellings, so 26-key input is unaffected.
        const bool merged_tail_abbreviation =
            k->second.type == kAbbreviation && j->first == input.size() && j->first > 0 &&
            input[j->first - 1] >= 'A' && input[j->first - 1] <= 'Z';
        const bool final_ne_abbreviation = k->first == final_ne && k->second.type == kAbbreviation &&
            j->first == farthest && static_cast<size_t>(i) + 1 == farthest;
        // CyIME: a mixed word's syllable typed whole (bzhan, agu for A股) is no initial: it stays when the
        // letters also read in full (a'gu), and its word competes by weight (IsWholeMixedSpan).
        auto whole_mixed = [&] {
          if (k->second.type != kAbbreviation) return false;
          if (whole_mixed_edge < 0) whole_mixed_edge = IsWholeMixedSpan(input, i, j->first) ? 1 : 0;
          return whole_mixed_edge == 1;
        };
        if (k->second.type > limit && !t9_tail_abbreviation && !merged_tail_abbreviation &&
            !final_ne_abbreviation && !whole_mixed()) {
          j->second.erase(k++);
        } else {
          // The initial reading is kept only behind the full syllable: a word through it must be 20 times
          // as common to come first (ZGEBDEA stays 真的啊, QOTEA still offers 我也是).
          if (merged_tail_abbreviation && k->second.type > limit && !k->second.cyime_merged_tail) {
            k->second.credibility += std::log(0.05);
            k->second.cyime_merged_tail = true;
          }
          if (k->second.type < edge_type)
            edge_type = k->second.type;
          ++k;
        }
      }
      if (j->second.empty()) {
        graph->edges[i].erase(j++);
      } else {
        if (edge_type < kAbbreviation)
          CheckOverlappedSpellings(graph, i, j->first);
        ++j;
      }
    }
    if ((graph->vertices[i] > last_type &&
         (input.empty() || input.find_first_not_of("23456789' ") != std::string::npos)) ||
        graph->edges[i].empty()) {
      DLOG(INFO) << "remove stale vertex at " << i;
      graph->vertices.erase(i);
      graph->edges.erase(i);
      continue;
    }
    // keep the valid vertex
    good.insert(i);
  }
  if (spelled_stretches) {
    // Positions inside a stretch that only an initial removed above, or only a correction, led to have no
    // reading from the start any more; what only led to them goes with them. One key earlier and one key later
    // they are not there either.
    set<size_t> reached{0};
    for (auto v = graph->vertices.begin(); v != graph->vertices.end();) {
      if (!reached.count(v->first)) {
        graph->edges.erase(v->first);
        v = graph->vertices.erase(v);
        continue;
      }
      const auto edges = graph->edges.find(v->first);
      if (edges != graph->edges.end()) {
        for (const auto& to : edges->second) {
          const bool only_corrections = spelled(static_cast<int>(v->first), static_cast<int>(to.first)) &&
              std::all_of(to.second.begin(), to.second.end(), [](const auto& spelling) {
                return spelling.second.is_correction; });
          if (!only_corrections) reached.insert(to.first);
        }
      }
      ++v;
    }
    for (auto v = graph->vertices.rbegin(); v != graph->vertices.rend();) {
      const size_t at = v->first;
      const auto edges = graph->edges.find(at);
      if (at >= farthest || edges == graph->edges.end()) {
        ++v;
        continue;
      }
      for (auto to = edges->second.begin(); to != edges->second.end();) {
        if (graph->vertices.find(to->first) == graph->vertices.end()) to = edges->second.erase(to);
        else ++to;
      }
      if (edges->second.empty()) {
        graph->edges.erase(edges);
        v = decltype(v)(graph->vertices.erase(std::next(v).base()));
      } else {
        ++v;
      }
    }
  }

  if (enable_completion_ && farthest < input.length()) {
    DLOG(INFO) << "completion enabled";
    const size_t kExpandSearchLimit = 512;
    vector<Prism::Match> keys;
    prism.ExpandSearch(input.substr(farthest), &keys, kExpandSearchLimit);
    if (!keys.empty()) {
      size_t current_pos = farthest;
      size_t end_pos = input.length();
      size_t code_length = end_pos - current_pos;
      auto& end_vertices(graph->edges[current_pos]);
      auto& spellings(end_vertices[end_pos]);
      for (const auto& m : keys) {
        if (m.length < code_length)
          continue;
        // when spelling algebra is enabled,
        // a spelling evaluates to a set of syllables;
        // otherwise, it resembles exactly the syllable itself.
        SpellingAccessor accessor(prism.QuerySpelling(m.value));
        while (!accessor.exhausted()) {
          SyllableId syllable_id = accessor.syllable_id();
          SpellingProperties props = accessor.properties();
          if (props.type < kAbbreviation) {
            props.type = kCompletion;
            props.credibility += kCompletionPenalty;
            props.end_pos = end_pos;
            // add a syllable with properties to the edge's
            // spelling-to-syllable map
            spellings.insert({syllable_id, props});
          }
          accessor.Next();
        }
      }
      if (spellings.empty()) {
        DLOG(INFO) << "no completion could be made.";
        end_vertices.erase(end_pos);
      } else {
        DLOG(INFO) << "added to syllable graph, completion: [" << current_pos
                   << ", " << end_pos << ")";
        farthest = end_pos;
      }
    }
  }

  // CyIME: a mixed word's syllable typed whole is typed in full, so it costs nothing, unlike an initial (b for 不).
  graph->cyime_mixed_starts.clear();
  for (auto& from : graph->edges)
    for (auto& to : from.second) {
      if (!IsWholeMixedSpan(input, from.first, to.first)) continue;
      for (auto& s : to.second)
        if (s.second.type == kAbbreviation && !s.second.is_correction) {
          s.second.credibility = 0;
          s.second.cyime_whole_mixed = true;
          graph->cyime_mixed_starts.insert(from.first);
        }
    }

  graph->cyime_stray_initials = false;
  graph->cyime_max_word_corrections = corrector_ ? corrector_->MaxWordCorrections() : -1;
  graph->cyime_corrected_word_min_syllables = corrector_ ? corrector_->CorrectedWordMinSyllables() : 0;
  if (corrector_ && corrector_->CorrectsStrayInitials())
    MarkStrayInitials(input, graph, farthest);

  graph->input_length = input.length();
  graph->interpreted_length = farthest;
  DLOG(INFO) << "input length: " << graph->input_length;
  DLOG(INFO) << "syllabified length: " << graph->interpreted_length;

  Transpose(graph);

  return farthest;
}

void Syllabifier::StoreSyllableGraphCache(const string& input,
                                          Prism& prism,
                                          const SyllableGraph& graph,
                                          size_t farthest,
                                          SyllableGraphCache* cache) {
  // 仅缓存纯数字输入（九键）；corrector/strict_spelling 会引入跨轮不稳的
  // 边属性；分隔符含数字时，追加数字会改变分隔符跳转的边界，均不入缓存。
  if (!IsAllDigits(input) || corrector_ || strict_spelling_ ||
      delimiters_.find_first_of("0123456789") != string::npos)
    return;
  cache->input = input;
  cache->farthest = farthest;
  cache->graph = graph;
  cache->graph.indices.clear();  // indices 存指针，禁止跨轮携带
  cache->dict_checksum = prism.dict_file_checksum();
  cache->schema_checksum = prism.schema_file_checksum();
  cache->delimiters = delimiters_;
  cache->enable_completion = enable_completion_;
  cache->strict_spelling = strict_spelling_;
  cache->valid = true;
}

bool Syllabifier::TryExtendSyllableGraph(const string& input,
                                         Prism& prism,
                                         SyllableGraph* graph,
                                         SyllableGraphCache* cache) {
  const size_t old_len = cache->input.size();
  if (!cache->valid || old_len == 0 || input.size() <= old_len ||
      input.compare(0, old_len, cache->input) != 0 ||
      cache->graph.vertices.find(cache->farthest) ==
          cache->graph.vertices.end() ||
      cache->dict_checksum != prism.dict_file_checksum() ||
      cache->schema_checksum != prism.schema_file_checksum() ||
      cache->delimiters != delimiters_ ||
      cache->enable_completion != enable_completion_ ||
      cache->strict_spelling != strict_spelling_)
    return false;

  DLOG(INFO) << "T9 syllable graph incremental: '" << cache->input
             << "' -> '" << input << "'";
  // 复用 BFS 段输出的缓存图；indices 为空，扩展结束后重建。
  *graph = cache->graph;
  VertexQueue queue;
  // 把缓存全部顶点按缓存类型重新入队扩展：BFS 首次弹出类型即缓存类型
  // （归纳基础见文件头注释），重新扩展只为发现终点越过旧输入末尾的新边。
  for (const auto& v : graph->vertices) {
    queue.push(Vertex{v.first, v.second});
  }
  size_t farthest = 0;
  set<size_t> expanded;  // 旧顶点已在 vertices 中，用独立集合判重
  while (!queue.empty()) {
    Vertex vertex(queue.top());
    queue.pop();
    size_t current_pos = vertex.first;

    if (graph->vertices.find(current_pos) == graph->vertices.end()) {
      graph->vertices.insert(vertex);
    } else if (expanded.find(current_pos) != expanded.end()) {
      continue;  // 重复（更差类型）候选，与全量路径一致地丢弃
    }
    expanded.insert(current_pos);

    if (current_pos > farthest)
      farthest = current_pos;

    vector<Prism::Match> matches;
    auto current_input = input.substr(current_pos);
    prism.CommonPrefixSearch(current_input, &matches);
    if (matches.empty()) {
      continue;
    }
    auto& end_vertices(graph->edges[current_pos]);
    for (const auto& m : matches) {
      if (m.length == 0)
        continue;
      size_t end_pos = current_pos + m.length;
      // consume trailing delimiters（数字输入 + 分隔符不含数字，不触发）
      while (end_pos < input.length() &&
             delimiters_.find(input[end_pos]) != string::npos)
        ++end_pos;
      SpellingMap& spellings(end_vertices[end_pos]);
      SpellingType end_vertex_type = kInvalidSpelling;
      SpellingAccessor accessor(prism.QuerySpelling(m.value));
      // corrector_ / strict_spelling_ 均已在缓存准入条件中排除，
      // 故省略全量路径中的纠错与 matches_input 分支。
      while (!accessor.exhausted()) {
        SyllableId syllable_id = accessor.syllable_id();
        EdgeProperties props(accessor.properties());
        props.end_pos = end_pos;
        auto it = spellings.find(syllable_id);
        if (it == spellings.end()) {
          spellings.insert({syllable_id, props});
        } else {
          it->second.type = (std::min)(it->second.type, props.type);
        }
        if (end_vertex_type > props.type) {
          end_vertex_type = props.type;
        }
        accessor.Next();
      }
      if (spellings.empty()) {
        end_vertices.erase(end_pos);
        continue;
      }
      if (end_vertex_type < vertex.second) {
        end_vertex_type = vertex.second;
      }
      queue.push(Vertex{end_pos, end_vertex_type});
    }
  }

  // 保存本轮 BFS 段输出（剪枝/补全前）快照，供下一轮扩展
  StoreSyllableGraphCache(input, prism, *graph, farthest, cache);

  // 与全量路径相同的剪枝（锚定新的 farthest，整图重跑）
  DLOG(INFO) << "remove stale vertices and edges (incremental)";
  set<int> good;
  good.insert(farthest);
  SpellingType last_type =
      (std::max)(graph->vertices[farthest],
          input.size() == 1 && ((input[0] >= '2' && input[0] <= '9') ||
                                (input[0] >= 'a' && input[0] <= 'z'))
              ? kAbbreviation : kFuzzySpelling);
  const bool t9_settled = last_type >= kAbbreviation && input.size() > kT9SettledMinDigits &&
      input.find_first_not_of("23456789' ") == std::string::npos;
  const vector<int> t9_settled_until = t9_settled ? T9SettledUntil(*graph, input, farthest) : vector<int>();
  for (int i = farthest - 1; i >= 0; --i) {
    if (graph->vertices.find(i) == graph->vertices.end())
      continue;
    for (auto j = graph->edges[i].begin(); j != graph->edges[i].end();) {
      if (good.find(j->first) == good.end()) {
        graph->edges[i].erase(j++);
        continue;
      }
      const SpellingType limit = t9_settled &&
          t9_settled_until[i] >= static_cast<int>(j->first) + kT9SettledWindow ? kFuzzySpelling : last_type;
      SpellingType edge_type = kInvalidSpelling;
      for (auto k = j->second.begin(); k != j->second.end();) {
        if (k->second.is_correction) {
          ++k;
          continue;
        }
        const bool t9_tail_abbreviation =
            k->second.type == kAbbreviation &&
            (j->first == input.size() ||
             (j->first > 0 && j->first <= input.size() && input[j->first - 1] == '\'')) &&
            !input.empty() &&
            input.find_first_not_of("23456789\' ") == std::string::npos;
        // CyIME: likewise a final merged 14-key key (A for a/s) is also the initial of the syllable being
        // typed: QOTEA keeps 我也是 next to 我也啊, as jius gives 就是 on 26 keys. Only merged keys are
        // capitals with abbreviated spellings, so 26-key input is unaffected.
        const bool merged_tail_abbreviation =
            k->second.type == kAbbreviation && j->first == input.size() && j->first > 0 &&
            input[j->first - 1] >= 'A' && input[j->first - 1] <= 'Z';
        if (k->second.type > limit && !t9_tail_abbreviation && !merged_tail_abbreviation) {
          j->second.erase(k++);
        } else {
          // The initial reading is kept only behind the full syllable: a word through it must be 20 times
          // as common to come first (ZGEBDEA stays 真的啊, QOTEA still offers 我也是).
          if (merged_tail_abbreviation && k->second.type > last_type && !k->second.cyime_merged_tail) {
            k->second.credibility += std::log(0.05);
            k->second.cyime_merged_tail = true;
          }
          if (k->second.type < edge_type)
            edge_type = k->second.type;
          ++k;
        }
      }
      if (j->second.empty()) {
        graph->edges[i].erase(j++);
      } else {
        if (edge_type < kAbbreviation)
          CheckOverlappedSpellings(graph, i, j->first);
        ++j;
      }
    }
    if ((graph->vertices[i] > last_type &&
         (input.empty() || input.find_first_not_of("23456789' ") != std::string::npos)) ||
        graph->edges[i].empty()) {
      graph->vertices.erase(i);
      graph->edges.erase(i);
      continue;
    }
    good.insert(i);
  }

  if (enable_completion_ && farthest < input.length()) {
    const size_t kExpandSearchLimit = 512;
    vector<Prism::Match> keys;
    prism.ExpandSearch(input.substr(farthest), &keys, kExpandSearchLimit);
    if (!keys.empty()) {
      size_t current_pos = farthest;
      size_t end_pos = input.length();
      size_t code_length = end_pos - current_pos;
      auto& end_vertices(graph->edges[current_pos]);
      auto& spellings(end_vertices[end_pos]);
      for (const auto& m : keys) {
        if (m.length < code_length)
          continue;
        SpellingAccessor accessor(prism.QuerySpelling(m.value));
        while (!accessor.exhausted()) {
          SyllableId syllable_id = accessor.syllable_id();
          SpellingProperties props = accessor.properties();
          if (props.type < kAbbreviation) {
            props.type = kCompletion;
            props.credibility += kCompletionPenalty;
            props.end_pos = end_pos;
            spellings.insert({syllable_id, props});
          }
          accessor.Next();
        }
      }
      if (spellings.empty()) {
        end_vertices.erase(end_pos);
      } else {
        farthest = end_pos;
      }
    }
  }

  graph->input_length = input.length();
  graph->interpreted_length = farthest;
  graph->indices.clear();
  Transpose(graph);
  return true;
}

void Syllabifier::CheckOverlappedSpellings(SyllableGraph* graph,
                                           size_t start,
                                           size_t end) {
  if (!graph || graph->edges.find(start) == graph->edges.end())
    return;
  // if "Z" = "YX", mark the vertex between Y and X an ambiguous syllable joint
  auto& y_end_vertices(graph->edges[start]);
  // enumerate Ys
  for (const auto& y : y_end_vertices) {
    size_t joint = y.first;
    if (joint >= end)
      break;
    // test X
    if (graph->edges.find(joint) == graph->edges.end())
      continue;
    auto& x_end_vertices(graph->edges[joint]);
    for (auto& x : x_end_vertices) {
      if (x.first < end)
        continue;
      if (x.first == end) {
        // discourage syllables at an ambiguous joint
        // bad cases include pinyin syllabification "niju'ede"
        for (auto& spelling : x.second) {
          // 這條邊（X）相對於起點構成歧義
          spelling.second.ambiguous_source_positions.insert(start);
        }
        graph->vertices[joint] = kAmbiguousSpelling;
        DLOG(INFO) << "ambiguous syllable joint at position " << joint << ".";
      }
      break;
    }
  }
}

// CyIME: whether the typed letters starting `input` read in full spellings (no abbreviation) for at least the
// next eight letters, the window a correction search would reach.
bool Syllabifier::ReadsInFull(Prism& prism, std::string_view input) {
  constexpr size_t kWindow = 8;
  const std::string_view head = input.substr(0, kWindow + 6);
  vector<bool> reached(head.length() + 1, false);
  reached[0] = true;
  for (size_t pos = 0; pos < kWindow && pos < head.length(); ++pos) {
    if (!reached[pos]) continue;
    vector<Prism::Match> matches;
    prism.CommonPrefixSearch(head.substr(pos), &matches);
    for (const auto& m : matches) {
      for (auto accessor = prism.QuerySpelling(m.value); !accessor.exhausted(); accessor.Next()) {
        if (accessor.properties().type <= kFuzzySpelling) {
          if (pos + m.length >= kWindow) return true;
          reached[pos + m.length] = true;
          break;
        }
      }
    }
  }
  return false;
}

// CyIME: kewojuedezhebzhebg reads as 可我觉得这般这般供 only through initials standing alone between syllables
// (zhe'b'zhe'b'g), while one neighbour-key correction per syllable reads it all in full (zhen'zheng, 真正). Full
// pinyin rarely leaves a lone initial before the last syllable, so when the typed letters cannot be read in full
// and corrections can, such an initial costs as much as a correction and the sentence is chosen by weight.
// Input the typed letters read in full is never touched, nor is the last syllable (still being typed), nor input
// that stays abbreviated with corrections too (nihaobzd).
// A mixed word's syllable (B站 typed bzhan) is spelled as an abbreviation (rime_ice speller), and such a whole
// syllable reads in full here; only a lone initial (b, or zh/ch/sh) is a stray one.
void Syllabifier::MarkStrayInitials(const string& input, SyllableGraph* graph, size_t farthest) {
  if (farthest == 0) return;
  auto full = [&](size_t start, size_t end, const SpellingMap& spellings, bool corrections) {
    for (const auto& s : spellings)
      if ((corrections || !s.second.is_correction) &&
          (s.second.type <= kFuzzySpelling ||
           (s.second.type == kAbbreviation && IsWholeMixedSpan(input, start, end))))
        return true;
    return false;
  };
  // Whether the end is reached through full spellings; the last syllable may be any reading.
  auto reaches_end = [&](bool corrections) {
    set<size_t> reached{0};
    for (const auto& from : graph->edges) {
      if (!reached.count(from.first)) continue;
      for (const auto& to : from.second)
        if (to.first == farthest || full(from.first, to.first, to.second, corrections)) reached.insert(to.first);
    }
    return reached.count(farthest) > 0;
  };
  if (reaches_end(false) || !reaches_end(true)) return;
  for (auto& from : graph->edges)
    for (auto& to : from.second) {
      if (to.first >= farthest || IsWholeMixedSpan(input, from.first, to.first)) continue;
      for (auto& s : to.second)
        if (s.second.type == kAbbreviation && !s.second.is_correction) {
          s.second.credibility += kCorrectionCredibility;
          graph->cyime_stray_initials = true;
        }
    }
}

// CyIME: whether an abbreviation spelling over [start, end) is a mixed word's whole syllable (Bzhan for B站, Agu for
// A股, ADgai for AD钙奶; the rime_ice speller spells such a syllable as its lowercase letters, an abbreviation, so
// that initials-only input keeps its graph: bzd, xgp). rime_ice's own abbreviations are one initial or zh/ch/sh,
// so an abbreviation over two or more lowercase letters other than those is a whole syllable. Nine-key digits and
// 14-key merged capitals never are.
bool Syllabifier::IsWholeMixedSpan(const string& input, size_t start, size_t end) const {
  if (end < start + 2) return false;  // most abbreviation edges: one initial
  size_t letters = 0;
  char first = 0, second = 0;
  for (size_t i = start; i < end && i < input.length(); ++i) {
    const char ch = input[i];
    if (delimiters_.find(ch) != string::npos) continue;
    if (ch < 'a' || ch > 'z') return false;
    if (letters == 0) first = ch; else if (letters == 1) second = ch;
    ++letters;
  }
  if (letters < 2) return false;
  return !(letters == 2 && second == 'h' && (first == 'z' || first == 'c' || first == 's'));
}

void Syllabifier::Transpose(SyllableGraph* graph) {
  for (const auto& start : graph->edges) {
    auto& index(graph->indices[start.first]);
    for (const auto& end : boost::adaptors::reverse(start.second)) {
      for (const auto& spelling : end.second) {
        SyllableId syll_id = spelling.first;
        index[syll_id].push_back(&spelling.second);
      }
    }
  }
}

void Syllabifier::EnableCorrection(Corrector* corrector) {
  corrector_ = corrector;
}

}  // namespace rime