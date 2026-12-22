//
// Copyright RIME Developers
// Distributed under the BSD License
//
// 2011-05-29 GONG Chen <chen.sst@gmail.com>
//
#ifndef RIME_MENU_H_
#define RIME_MENU_H_

#include <rime_api.h>
#include <algorithm>
#include <rime/candidate.h>
#include <rime/common.h>

namespace rime {

struct Page {
  int page_size = 0;
  int page_no = 0;
  bool is_last_page = false;
  CandidateList candidates;
};

class Filter;
class MergedTranslation;
class Translation;

class Menu {
 public:
  RIME_DLL Menu();

  RIME_DLL void AddTranslation(an<Translation> translation);
  void AddFilter(Filter* filter);

  RIME_DLL size_t Prepare(size_t candidate_count);
  RIME_DLL Page* CreatePage(size_t page_size, size_t page_no);
  an<Candidate> GetCandidateAt(size_t index);

  // CAVEAT: returns the number of candidates currently obtained,
  // rather than the total number of available candidates.
  size_t candidate_count() const { return candidates_.size(); }

  // Keep materialized survivors in place; lazy refill only appends at the tail.
  // Do not refresh composition or delete/learn dictionary entries here.
  void SuppressText(const string& text) {
    suppressed_.insert(text);
    candidates_.erase(std::remove_if(candidates_.begin(), candidates_.end(),
        [&](const auto& candidate) { return candidate->text() == text; }),
        candidates_.end());
  }

  bool IsSuppressed(const string& text) const {
    return suppressed_.count(text) != 0;
  }

  bool empty() const;

 private:
  an<MergedTranslation> merged_;
  an<Translation> result_;
  CandidateList candidates_;
  set<string> suppressed_;
};

}  // namespace rime

#endif  // RIME_MENU_H_
