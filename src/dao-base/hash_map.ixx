module;

#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/container/node_hash_map.h"
#include "absl/container/node_hash_set.h"

export module dao.base:hash_map;

export namespace dao::base {

template <typename Key, typename Value>
using NodeHashMap = absl::node_hash_map<Key, Value>;

template <typename Key, typename Value>
using FlatHashMap = absl::flat_hash_map<Key, Value>;

template <typename Key>
using NodeHashSet = absl::node_hash_set<Key>;

template <typename Key>
using FlatHashSet = absl::flat_hash_set<Key>;

}  // namespace dao::base
