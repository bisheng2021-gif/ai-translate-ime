//
// Copyright RIME Developers
// Distributed under the BSD License
//
// 2012-01-17 GONG Chen <chen.sst@gmail.com>
//

#ifndef RIME_SPELLING_H_
#define RIME_SPELLING_H_

#include <rime/common.h>

namespace rime {

enum SpellingType {
  kNormalSpelling,
  kFuzzySpelling,
  kAbbreviation,
  kCompletion,
  kAmbiguousSpelling,
  kInvalidSpelling
};

struct SpellingProperties {
  SpellingType type = kNormalSpelling;
  size_t end_pos = 0;
  double credibility = 0.0;
  string tips;
  bool is_correction = false;
  // CyIME: an edge read through a doubled letter typed once (chengong: cheng over chen).
  bool cyime_doubled = false;
  // CyIME: such an edge made by leaving out the second press of a key pressed twice (zhonng: zhong).
  bool cyime_extra = false;
  // CyIME: the initial reading of a final merged 14-key key, kept behind the full syllable.
  bool cyime_merged_tail = false;

  // 疊加運算規則, 將運算規則產生的屬性應用到當前拼寫上
  void Compose(const SpellingProperties& delta);
  // 更新優化拼寫, 將另一個候選拼寫合併到當前記錄
  void Update(const SpellingProperties& other);
};

struct Spelling {
  string str;
  SpellingProperties properties;

  Spelling() = default;
  Spelling(const string& _str) : str(_str) {}

  bool operator==(const Spelling& other) { return str == other.str; }
  bool operator<(const Spelling& other) { return str < other.str; }
};

}  // namespace rime

#endif  // RIME_SPELLING_H_
