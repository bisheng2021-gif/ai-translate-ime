//
// Copyright RIME Developers
// Distributed under the BSD License
//
// Created by nameoverflow on 2018/11/14.
//

#ifndef RIME_CORRECTOR_H
#define RIME_CORRECTOR_H

#include <rime/common.h>
#include <rime/component.h>
#include <rime/algo/algebra.h>
#include <rime/algo/spelling.h>
#include <rime/dict/prism.h>
#include <rime/dict/vocabulary.h>

namespace rime {
struct Ticket;
class Engine;

class SymDeleteCollector {
 public:
  explicit SymDeleteCollector(const Syllabary& syllabary)
      : syllabary_(syllabary) {}

  Script Collect(size_t edit_distance);

 private:
  const Syllabary& syllabary_;
};

namespace corrector {
using Distance = size_t;
struct Correction {
  size_t distance;
  SyllableId syllable;
  size_t length;
};
class Corrections : public hash_map<SyllableId, Correction> {
 public:
  /// Update for better correction
  /// \param syllable
  /// \param correction
  inline void Alter(SyllableId syllable, Correction correction) {
    if (find(syllable) == end() ||
        correction.distance < (*this)[syllable].distance) {
      (*this)[syllable] = correction;
    }
  };
};
}  // namespace corrector

/**
 * The unify interface of correctors
 */
class Corrector : public Class<Corrector, const Ticket&> {
 public:
  virtual ~Corrector() = default;
  RIME_DLL virtual void ToleranceSearch(const Prism& prism,
                                        const string& key,
                                        corrector::Corrections* results,
                                        size_t tolerance) = 0;
  // CyIME: also read a doubled letter typed once at a syllable boundary (chengong) as a correction.
  virtual bool CorrectsDoubledLetters() const { return false; }
  // CyIME: also read one letter typed too many inside a syllable (zhonng) as a correction.
  virtual bool CorrectsExtraLetters() const { return false; }
  // CyIME: when the typed letters read only with an initial standing alone between syllables (zheb as
  // zhe'b) and a correction reads them all in full (zhen), that initial counts as a slip.
  virtual bool CorrectsStrayInitials() const { return false; }
  // CyIME: also read letters that end the input on -n as the -ng syllable (yianzhuan: zhuang; xiwan: wang).
  virtual bool CorrectsFinalG() const { return false; }
  // CyIME: whether `typed`, between `before` and `after`, looks like an extra key press: the
  // same key pressed twice or a key next to one of its neighbours touched with it.
  virtual bool IsExtraKeyPress(char typed, char before, char after) { return false; }
  // CyIME: with neighbour correction switched off the keyboard still sends its layout, marked "~;": then only a
  // spot where the typed letters start no spelling at all is corrected (a slip in double pinyin, wp for wo, left
  // no candidate at all). Typed letters that read are never corrected in this mode.
  virtual bool CorrectsOnlyUnreadable() { return false; }
  // CyIME: whether a slip may be read as an initial alone (an abbreviated spelling). 注音 sets it false
  // (translator/cyime_correct_into_initials): ㄓㄔㄕㄖㄗㄘㄙ alone are whole syllables there and also the initials of
  // every zh/ch/sh/r/z/c/s syllable, so each slip into one of them added all those readings, and two such keys
  // (ㄔㄘ, ㄔㄕ) cost 0.2 to 0.7 s on a desktop. Pinyin keeps them (a slip into a, e or o).
  virtual bool CorrectsIntoInitials() const { return true; }
  // CyIME: the most corrected syllables one dictionary word may read through (-1 = no limit), see
  // SyllableGraph::cyime_max_word_corrections.
  virtual int MaxWordCorrections() const { return -1; }
  virtual int CorrectedWordMinSyllables() const { return 0; }
};

class CorrectorComponent : public Corrector::Component {
 public:
  CorrectorComponent();
  ~CorrectorComponent() override = default;
  Corrector* Create(const Ticket& ticket) noexcept override;

 private:
  template <class... Cs>
  static Corrector* Combine(Cs... args);

  the<ResourceResolver> resolver_;

  class Unified : public Corrector {
   public:
    Unified() = default;
    RIME_DLL void ToleranceSearch(const Prism& prism,
                                  const string& key,
                                  corrector::Corrections* results,
                                  size_t tolerance) override;
    template <class... Cs>
    void Add(Cs... args) {
      contents = {args...};
    }

   private:
    vector<of<Corrector>> contents = {};
  };
};

class EditDistanceCorrector : public Corrector, public Prism {
 public:
  ~EditDistanceCorrector() override = default;
  RIME_DLL explicit EditDistanceCorrector(const path& file_path);

  RIME_DLL bool Build(const Syllabary& syllabary,
                      const Script* script = nullptr,
                      uint32_t dict_file_checksum = 0,
                      uint32_t schema_file_checksum = 0);

  RIME_DLL void ToleranceSearch(const Prism& prism,
                                const string& key,
                                corrector::Corrections* results,
                                size_t tolerance) override;
  corrector::Distance LevenshteinDistance(const std::string& s1,
                                          const std::string& s2);
  corrector::Distance RestrictedDistance(const std::string& s1,
                                         const std::string& s2,
                                         corrector::Distance threshold);
};

class RIME_DLL NearSearchCorrector : public Corrector {
 public:
  NearSearchCorrector() = default;
  // transpositions: two neighbouring letters typed swapped (lnu) are read as one edit; full pinyin only,
  // in double pinyin a swapped pair is usually another valid syllable.
  explicit NearSearchCorrector(Engine* engine, bool doubled_letters = false,
                               bool extra_letters = false, bool transpositions = false,
                               bool stray_initials = false, bool final_g = false,
                               const string& merged_neighbors = string())
      : engine_(engine), doubled_letters_(doubled_letters), extra_letters_(extra_letters),
        transpositions_(transpositions), stray_initials_(stray_initials), final_g_(final_g),
        merged_neighbors_(merged_neighbors) {}
  bool CorrectsDoubledLetters() const override { return doubled_letters_; }
  bool CorrectsExtraLetters() const override { return extra_letters_; }
  bool CorrectsStrayInitials() const override { return stray_initials_; }
  bool CorrectsFinalG() const override { return final_g_; }
  // translator/cyime_correct_into_initials (default true).
  void set_corrects_into_initials(bool initials) { corrects_into_initials_ = initials; }
  bool CorrectsIntoInitials() const override { return corrects_into_initials_; }
  // CyIME: translator/cyime_transposition_anywhere: swapped letters are looked for at every syllable of the
  // input, not only in its last three letters.
  void set_transpositions_anywhere(bool anywhere) { transpositions_anywhere_ = anywhere; }
  bool IsExtraKeyPress(char typed, char before, char after) override;
  bool CorrectsOnlyUnreadable() override;
  // translator/cyime_max_word_corrections.
  void set_max_word_corrections(int most) { max_word_corrections_ = most; }
  int MaxWordCorrections() const override { return max_word_corrections_; }
  // translator/cyime_corrected_word_min_syllables.
  void set_corrected_word_min_syllables(int least) { corrected_word_min_syllables_ = least; }
  // translator/cyime_merged_neighbor_option: a session option that must be on for merged_neighbors_ to apply (nine
  // keys: 九键打字时纠错, off unless set). Without it 14 keys follow 邻键纠错 (_cyime_merged_neighbor_off).
  void set_merged_neighbor_option(const string& option) { merged_neighbor_option_ = option; }
  int CorrectedWordMinSyllables() const override { return corrected_word_min_syllables_; }
  ~NearSearchCorrector() override = default;
  void ToleranceSearch(const Prism& prism,
                       const string& key,
                       corrector::Corrections* results,
                       size_t tolerance) override;
 private:
  Engine* engine_ = nullptr;
  bool doubled_letters_ = false;
  bool extra_letters_ = false;
  bool transpositions_ = false;
  bool transpositions_anywhere_ = false;
  bool stray_initials_ = false;
  bool final_g_ = false;
  bool corrects_into_initials_ = true;
  int max_word_corrections_ = -1;
  int corrected_word_min_syllables_ = 0;
  string merged_neighbor_option_;
  void RefreshNeighbors();
  // CyIME: fixed key adjacency of a merged-key keyboard (14 keys, translator/cyime_merged_key_neighbors), used when
  // the keyboard sends no measured layout; the session option _cyime_merged_neighbor_off (邻键纠错 off) turns it off.
  string merged_neighbors_;
  string geometry_;
  bool unreadable_only_ = false;
  hash_map<char, hash_set<char>> neighbors_;
};

template <class... Cs>
Corrector* CorrectorComponent::Combine(Cs... args) {
  auto u = new Unified();
  u->Add(args...);
  return u;
}

}  // namespace rime

#endif  // RIME_CORRECTOR_H
