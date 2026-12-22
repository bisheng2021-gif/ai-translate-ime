//
// Copyright RIME Developers
// Distributed under the BSD License
//
// Created by nameoverflow on 2018/11/14.
//

#include "corrector.h"
#include <algorithm>
#include <numeric>
#include <queue>
#include <sstream>
#include <rime/context.h>
#include <rime/engine.h>
#include <rime/schema.h>
#include <rime/service.h>
#include <rime/ticket.h>

using namespace rime;
using namespace corrector;

static hash_map<char, hash_set<char>> keyboard_map = {
    {'1', {'2', 'q', 'w'}},
    {'2', {'1', '3', 'q', 'w', 'e'}},
    {'3', {'2', '4', 'w', 'e', 'r'}},
    {'4', {'3', '5', 'e', 'r', 't'}},
    {'5', {'4', '6', 'r', 't', 'y'}},
    {'6', {'5', '7', 't', 'y', 'u'}},
    {'7', {'6', '8', 'y', 'u', 'i'}},
    {'8', {'7', '9', 'u', 'i', 'o'}},
    {'9', {'8', '0', 'i', 'o', 'p'}},
    {'0', {'9', '-', 'o', 'p', '['}},
    {'-', {'0', '=', 'p', '[', ']'}},
    {'=', {'-', '[', ']', '\\'}},
    {'q', {'w'}},
    {'w', {'q', 'e'}},
    {'e', {'w', 'r'}},
    {'r', {'e', 't'}},
    {'t', {'r', 'y'}},
    {'y', {'t', 'u'}},
    {'u', {'y', 'i'}},
    {'i', {'u', 'o'}},
    {'o', {'i', 'p'}},
    {'p', {'o', '['}},
    {'[', {'p', ']'}},
    {']', {'[', '\\'}},
    {'\\', {']'}},
    {'a', {'s'}},
    {'s', {'a', 'd'}},
    {'d', {'s', 'f'}},
    {'f', {'d', 'g'}},
    {'g', {'f', 'h'}},
    {'h', {'g', 'j'}},
    {'j', {'h', 'k'}},
    {'k', {'j', 'l'}},
    {'l', {'k', ';'}},
    {';', {'l', '\''}},
    {'\'', {';'}},
    {'z', {'x'}},
    {'x', {'z', 'c'}},
    {'c', {'x', 'v'}},
    {'v', {'c', 'b'}},
    {'b', {'v', 'n'}},
    {'n', {'b', 'm'}},
    {'m', {'n', ','}},
    {',', {'m', '.'}},
    {'.', {',', '/'}},
    {'/', {'.'}},
};

void DFSCollect(const string& origin,
                const string& current,
                size_t ed,
                Script& result);

Script SymDeleteCollector::Collect(size_t edit_distance) {
  // TODO: specifically for 1 length str
  Script script;

  for (auto& v : syllabary_) {
    DFSCollect(v, v, edit_distance, script);
  }

  return script;
}

void DFSCollect(const string& origin,
                const string& current,
                size_t ed,
                Script& result) {
  if (ed <= 0)
    return;
  for (size_t i = 0; i < current.size(); i++) {
    string temp = current;
    temp.erase(i, 1);
    Spelling spelling(origin);
    spelling.properties.tips = origin;
    result[temp].push_back(spelling);
    DFSCollect(origin, temp, ed - 1, result);
  }
}

void EditDistanceCorrector::ToleranceSearch(const Prism& prism,
                                            const string& key,
                                            Corrections* results,
                                            size_t threshold) {
  if (key.empty())
    return;
  size_t key_len = key.length();

  vector<size_t> jump_pos(key_len);

  auto match_next = [&](size_t& node, size_t& point) -> bool {
    auto res_val = trie_->traverse(key.c_str(), node, point, point + 1);
    if (res_val == -2)
      return false;
    if (res_val >= 0) {
      for (auto accessor = QuerySpelling(res_val); !accessor.exhausted();
           accessor.Next()) {
        auto origin = accessor.properties().tips;
        auto current_input = key.substr(0, point);
        if (origin == current_input) {
          continue;  // early termination: this comparison is O(n)
        }
        auto distance = RestrictedDistance(origin, current_input, threshold);
        if (distance <= threshold) {  // only trace near words
          SyllableId corrected;
          if (prism.GetValue(origin, &corrected)) {
            results->Alter(corrected, {distance, corrected, point});
          }
        }
      }
    }
    return true;
  };

  // pass through origin key, cache trie nodes
  size_t max_match = 0;
  for (size_t next_node = 0; max_match < key_len;) {
    jump_pos[max_match] = next_node;
    if (!match_next(next_node, max_match))
      break;
  }

  // start at the next position of deleted char
  for (size_t del_pos = 0; del_pos <= max_match; del_pos++) {
    size_t next_node = jump_pos[del_pos];
    for (size_t key_point = del_pos + 1; key_point < key_len;) {
      if (!match_next(next_node, key_point))
        break;
    }
  }
}

inline uint8_t SubstCost(char left, char right) {
  if (left == right)
    return 0;
  if (keyboard_map[left].find(right) != keyboard_map[left].end()) {
    return 1;
  }
  return 4;
}

// This nice O(min(m, n)) implementation is from
// https://en.wikibooks.org/wiki/Algorithm_Implementation/Strings/Levenshtein_distance#C++
Distance EditDistanceCorrector::LevenshteinDistance(const std::string& s1,
                                                    const std::string& s2) {
  // To change the type this function manipulates and returns, change
  // the return type and the types of the two variables below.
  auto s1len = (size_t)s1.size();
  auto s2len = (size_t)s2.size();

  auto column_start = (decltype(s1len))1;

  auto column = new decltype(s1len)[s1len + 1];
  std::iota(column + column_start - 1, column + s1len + 1, column_start - 1);

  for (auto x = column_start; x <= s2len; x++) {
    column[0] = x;
    auto last_diagonal = x - column_start;
    for (auto y = column_start; y <= s1len; y++) {
      auto old_diagonal = column[y];
      auto possibilities = {column[y] + 1, column[y - 1] + 1,
                            last_diagonal + SubstCost(s1[y - 1], s2[x - 1])};

      column[y] = (std::min)(possibilities);
      last_diagonal = old_diagonal;
    }
  }
  auto result = column[s1len];
  delete[] column;
  return result;
}

// L's distance with transposition allowed
Distance EditDistanceCorrector::RestrictedDistance(const std::string& s1,
                                                   const std::string& s2,
                                                   Distance threshold) {
  auto len1 = s1.size(), len2 = s2.size();
  vector<size_t> d((len1 + 1) * (len2 + 1));

  auto index = [len1, len2](size_t i, size_t j) { return i * (len2 + 1) + j; };

  d[0] = 0;
  for (size_t i = 1; i <= len1; ++i)
    d[index(i, 0)] = i * 2;
  for (size_t i = 1; i <= len2; ++i)
    d[index(0, i)] = i * 2;

  for (size_t i = 1; i <= len1; ++i) {
    auto min_d = threshold + 1;
    for (size_t j = 1; j <= len2; ++j) {
      d[index(i, j)] = (std::min)(
          {d[index(i - 1, j)] + 2, d[index(i, j - 1)] + 2,
           d[index(i - 1, j - 1)] + SubstCost(s1[i - 1], s2[j - 1])});
      if (i > 1 && j > 1 && s1[i - 2] == s2[j - 1] && s1[i - 1] == s2[j - 2]) {
        d[index(i, j)] = (std::min)(d[index(i, j)], d[index(i - 2, j - 2)] + 2);
      }
      min_d = (std::min)(min_d, d[index(i, j)]);
    }
    // early termination: do not continue if too far
    if (min_d > threshold)
      return min_d;
  }
  return (uint8_t)d[index(len1, len2)];
}
bool EditDistanceCorrector::Build(const Syllabary& syllabary,
                                  const Script* script,
                                  uint32_t dict_file_checksum,
                                  uint32_t schema_file_checksum) {
  Syllabary correct_syllabary;
  if (script && !script->empty()) {
    for (auto& v : *script) {
      correct_syllabary.insert(v.first);
    }
  } else {
    correct_syllabary = syllabary;
  }

  SymDeleteCollector collector(correct_syllabary);
  auto correction_script = collector.Collect((size_t)1);

  return Prism::Build(syllabary, &correction_script, dict_file_checksum,
                      schema_file_checksum);
}
EditDistanceCorrector::EditDistanceCorrector(const path& file_path)
    : Prism(file_path) {}

void NearSearchCorrector::RefreshNeighbors() {
  auto geometry = engine_->context()->get_property("cyime_neighbors");
  // A merged-key keyboard (14 keys: QETUOADGJZCB, l and m alone) has no measured letter layout; its keys sit in a
  // fixed grid, given by the schema. The keyboard's 邻键纠错 switch reaches it as a session option.
  // Nine keys (translator/cyime_merged_neighbor_option) correct only while their own switch sets that option.
  if (geometry.empty() && !merged_neighbors_.empty() &&
      (merged_neighbor_option_.empty() ? !engine_->context()->get_option("_cyime_merged_neighbor_off")
                                        : engine_->context()->get_option(merged_neighbor_option_)))
    geometry = merged_neighbors_;
  if (geometry == geometry_) return;
  geometry_ = geometry;
  neighbors_.clear();
  // Entries are split at ';', or at line breaks when there are any: 注音 (大千) key codes include ';' (ㄤ).
  const char separator = geometry.find('\n') == string::npos ? ';' : '\n';
  // "~;" first: neighbour correction is off, only unreadable spots are corrected (CorrectsOnlyUnreadable).
  unreadable_only_ = geometry.size() >= 2 && geometry[0] == '~' && geometry[1] == separator;
  std::istringstream entries(geometry);
  string entry;
  while (std::getline(entries, entry, separator)) {
    // Letters a-z (measured layouts), merged keys A-Z (merged_neighbors_), nine-key digits 2-9 (merged_neighbors_
    // of t9_pinyin: the keys above, below and beside on the 3×3 grid) and 注音 (大千) key codes, digits and , . / ; -
    // (ZhuyinKeys.neighborGeometry).
    auto key = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                                   c == ',' || c == '.' || c == '/' || c == ';' || c == '-'; };
    if (entry.size() < 2 || entry[1] != ':' || !key(entry[0])) continue;
    for (size_t i = 2; i < entry.size() && i < 8; ++i) {
      if (key(entry[i]) && entry[i] != entry[0])
        neighbors_[entry[0]].insert(entry[i]);
    }
  }
}

bool NearSearchCorrector::IsExtraKeyPress(char typed, char before, char after) {
  // Like neighbour correction, no measured layout (a hardware keyboard) means no correction.
  if (!engine_) return false;
  RefreshNeighbors();
  // An extra letter sits inside letters that read; with correction off those stay as typed.
  if (neighbors_.empty() || unreadable_only_) return false;
  if (typed == before || typed == after) return true;
  auto it = neighbors_.find(typed);
  return it != neighbors_.end() && (it->second.count(before) || it->second.count(after));
}

bool NearSearchCorrector::CorrectsOnlyUnreadable() {
  if (!engine_) return false;
  RefreshNeighbors();
  return unreadable_only_;
}

void NearSearchCorrector::ToleranceSearch(const Prism& prism,
                                          const string& whole_key,
                                          Corrections* results,
                                          size_t threshold) {
  if (whole_key.empty())
    return;

  // CyIME supplies measured adjacency for the active layout. Missing geometry
  // deliberately means no correction, never a fallback to a different keyboard.
  if (engine_) {
    RefreshNeighbors();
    if (neighbors_.empty()) return;
    threshold = std::min(threshold, size_t{1});
  }
  // Far from the end of long input (more than 32 letters left) positions are not searched, except with stray
  // initial correction, where the syllabifier asks only where the typed letters stop reading in full: a
  // correction spans one spelling (six letters at most), so only the next letters are searched. Skipping such
  // positions left the start of a long sentence uncorrected (kewojuedezhebzhebg... kept zhe'b for zhen).
  // Swapped letters are only looked for near the end anyway.
  const bool far_from_end = engine_ && whole_key.size() > 32;
  // Nine keys (digit neighbours) search there too: a sentence runs past 32 digits within a few words, and a row that
  // lost its corrections when the input grew made the joint decoder build the whole sentence again on every key.
  const bool digits = !merged_neighbors_.empty() && merged_neighbors_[0] >= '2' && merged_neighbors_[0] <= '9';
  if (far_from_end && !stray_initials_ && !digits) return;
  const string key = far_from_end ? whole_key.substr(0, 16) : whole_key;
  const auto& adjacent = engine_ ? neighbors_ : keyboard_map;
  const hash_set<char> empty;
  auto near = [&](char c) -> const hash_set<char>& {
    auto it = adjacent.find(c);
    return it == adjacent.end() ? empty : it->second;
  };
  string input = key;

  using record = struct {
    size_t node_pos;
    size_t idx;
    size_t distance;
    char ch;
  };

  std::queue<record> queue;
  // CyIME: two neighbouring letters typed in swapped order (lnu for lun) cost one edit, as a
  // neighbour-key slip does, and rank after typed words like any correction.
  auto transpose = [&](size_t node, size_t point, size_t distance) {
    // Only the last letters typed: a swap shows up while typing it and is corrected then; earlier
    // syllables are not searched again on every key (each search adds spellings to the whole graph).
    if (!engine_ || !transpositions_ || point + 1 >= key.size() || key[point] == key[point + 1]) return;
    // (cyime_transposition_anywhere: at every syllable. A sentence is typed to its end before it is read, so a
    // swap in an earlier syllable stayed uncorrected: of 109 real messages typed with one swapped pair the
    // first choice was right for 60% of the swaps in the last syllable and 18% of the others.)
    if (!transpositions_anywhere_ && (far_from_end || point + 3 < key.size())) return;
    {
      // Only where the typed letters stop spelling anything within three keys (lnu, tain, quna):
      // inside a spelling that goes on (zhong, xian) a swap is no likelier than the typed letters.
      size_t typed_node = node, typed_point = point;
      bool typed_fails = false;
      for (size_t end = point + 1; end <= std::min(key.size(), point + 3); ++end) {
        if (prism.trie().traverse(key.c_str(), typed_node, typed_point, end) == -2) { typed_fails = true; break; }
      }
      if (!typed_fails) return;
    }
    const char swapped[2] = {key[point + 1], key[point]};
    size_t at = 0;
    if (prism.trie().traverse(swapped, node, at, 1) == -2) return;
    auto val = prism.trie().traverse(swapped, node, at, 2);
    point += 2;
    if (val >= 0) results->Alter(val, {distance + 1, val, point});
    if (val != -2 && point < key.size()) queue.push({node, point, distance + 1, key[point]});
  };
  queue.push({0, 0, 0, key[0]});
  for (auto subst : (threshold > 0 ? near(key[0]) : empty)) {
    queue.push({0, 0, 1, subst});
  }
  if (threshold > 0) transpose(0, 0, 0);
  for (; !queue.empty(); queue.pop()) {
    auto& rec = queue.front();
    char ch = rec.ch;
    char& exchange(input[rec.idx]);
    std::swap(ch, exchange);
    auto val =
        prism.trie().traverse(input.c_str(), rec.node_pos, rec.idx, rec.idx + 1);
    std::swap(ch, exchange);

    if (val == -2)
      continue;
    if (val >= 0) {
      results->Alter(val, {rec.distance, val, rec.idx});
    }
    if (rec.idx < key.size()) {
      queue.push({rec.node_pos, rec.idx, rec.distance, key[rec.idx]});
      if (rec.distance < threshold) {
        for (auto subst : near(key[rec.idx])) {
          queue.push({rec.node_pos, rec.idx, rec.distance + 1, subst});
        }
        transpose(rec.node_pos, rec.idx, rec.distance);
      }
    }
  }
}
void CorrectorComponent::Unified::ToleranceSearch(const Prism& prism,
                                                  const string& key,
                                                  Corrections* results,
                                                  size_t tolerance) {
  for (auto& c : contents) {
    c->ToleranceSearch(prism, key, results, tolerance);
  }
}
CorrectorComponent::CorrectorComponent()
    : resolver_(Service::instance().CreateDeployedResourceResolver(
          {"corrector", "", ".correction.bin"})) {}

Corrector* CorrectorComponent::Create(const Ticket& ticket) noexcept {
  bool measured_neighbors = false;
  if (ticket.schema && ticket.engine &&
      ticket.schema->config()->GetBool(ticket.name_space + "/cyime_neighbor_correction", &measured_neighbors) && measured_neighbors) {
    bool doubled_letters = false;
    ticket.schema->config()->GetBool(ticket.name_space + "/cyime_doubled_letter_correction", &doubled_letters);
    bool extra_letters = false;
    ticket.schema->config()->GetBool(ticket.name_space + "/cyime_extra_letter_correction", &extra_letters);
    bool transpositions = false;
    ticket.schema->config()->GetBool(ticket.name_space + "/cyime_transposition_correction", &transpositions);
    bool stray_initials = false;
    ticket.schema->config()->GetBool(ticket.name_space + "/cyime_stray_initial_correction", &stray_initials);
    bool final_g = false;
    ticket.schema->config()->GetBool(ticket.name_space + "/cyime_final_g_correction", &final_g);
    string merged_neighbors;
    ticket.schema->config()->GetString(ticket.name_space + "/cyime_merged_key_neighbors", &merged_neighbors);
    auto* corrector = new NearSearchCorrector(ticket.engine, doubled_letters, extra_letters, transpositions,
                                              stray_initials, final_g, merged_neighbors);
    bool anywhere = false;
    ticket.schema->config()->GetBool(ticket.name_space + "/cyime_transposition_anywhere", &anywhere);
    corrector->set_transpositions_anywhere(anywhere);
    bool initials_only = true;
    if (ticket.schema->config()->GetBool(ticket.name_space + "/cyime_correct_into_initials", &initials_only))
      corrector->set_corrects_into_initials(initials_only);
    int most = -1;
    if (ticket.schema->config()->GetInt(ticket.name_space + "/cyime_max_word_corrections", &most))
      corrector->set_max_word_corrections(most);
    int least = 0;
    if (ticket.schema->config()->GetInt(ticket.name_space + "/cyime_corrected_word_min_syllables", &least))
      corrector->set_corrected_word_min_syllables(least);
    string on_option;
    if (ticket.schema->config()->GetString(ticket.name_space + "/cyime_merged_neighbor_option", &on_option))
      corrector->set_merged_neighbor_option(on_option);
    return corrector;
  }
  // Don't use edit distance based correction for now.
#if 0
  if (!ticket.schema) return nullptr;
  Config* config = ticket.schema->config();
  string prism_name;
  if (!config->GetString(ticket.name_space + "/prism", &prism_name)) {
    config->GetString(ticket.name_space + "/dictionary", &prism_name);
  }

  auto file_path = resolver_->ResolvePath(prism_name);

  auto ed_corrector = New<EditDistanceCorrector>(file_path);
  if (ed_corrector->Load()) {
    return Combine(New<NearSearchCorrector>(), ed_corrector);
  } else {
    return new NearSearchCorrector();
  }
#endif
  return new NearSearchCorrector();
}
