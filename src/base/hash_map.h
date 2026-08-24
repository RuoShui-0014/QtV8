#pragma once

#include "absl/container/flat_hash_map.h"
#include "absl/container/node_hash_map.h"

namespace base {

template <typename Key, typename Value>
using NodeHashMap = absl::node_hash_map<Key, Value>;

template <typename Key, typename Value>
using FlatHashMap = absl::flat_hash_map<Key, Value>;

}  // namespace base
