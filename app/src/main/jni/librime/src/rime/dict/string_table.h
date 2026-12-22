//
// Copyright RIME Developers
// Distributed under the BSD License
//
// 2014-06-25 GONG Chen <chen.sst@gmail.com>
//

#ifndef RIME_STRING_TABLE_H_
#define RIME_STRING_TABLE_H_

#include <cstdint>
#include <mutex>
#include <utility>
#include <marisa.h>
#include <rime_api.h>
#include <rime/common.h>

namespace rime {

using StringId = std::uint32_t;

const StringId kInvalidStringId = (StringId)(-1);

class RIME_DLL StringTable {
 public:
  StringTable() = default;
  virtual ~StringTable() = default;
  StringTable(const char* ptr, size_t size);

  bool HasKey(const string& key);
  StringId Lookup(const string& key);
  void CommonPrefixMatch(const string& query, vector<StringId>* result);
  void Predict(const string& query, vector<StringId>* result);
  string GetString(StringId string_id);

  size_t NumKeys() const;
  size_t BinarySize() const;

 protected:
  marisa::Trie trie_;
  // CyIME: texts already read out of the trie, by id. Making the candidates of a key read the same few hundred
  // words out of the packed trie again on every key (a twentieth of the time of a key on a tablet, more on nine
  // keys). The trie of a loaded table never changes; a builder drops the texts when it is built again.
  void ForgetTexts();
 private:
  std::mutex texts_mutex_;
  hash_map<StringId, string> texts_;
};

class RIME_DLL StringTableBuilder : public StringTable {
 public:
  void Add(const string& key,
           double weight = 1.0,
           StringId* reference = nullptr);
  void Clear();
  void Build();
  void Dump(char* ptr, size_t size);

 private:
  void UpdateReferences();

  marisa::Keyset keys_;
  vector<StringId*> references_;
};

}  // namespace rime

#endif  // RIME_STRING_TABLE_H_
