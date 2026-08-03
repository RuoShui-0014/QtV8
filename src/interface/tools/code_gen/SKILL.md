# Web Standard Object Code Generation Rules

## File Structure
Each Web standard object requires 3 files:
- `xxx.json` — interface definition (IDL-like)
- `xxx.h` — C++ class declaration
- `xxx.cpp` — C++ class implementation

## JSON Rules

```json
{
  "namespace": "dweb",
  "interface": {
    "name": "ClassName",           // PascalCase
    "parent": "ParentClass",       // or null for ScriptWrappable direct
    "tag": 14,                     // always 14
    "max_subclass_tag": 15,        // always 15
    "flags": []                    // "Illegal" | "NoInterfaceObject" | []
  },
  "constructor": { "args": [] },   // constructor arg types
  "handler": [],                   // optional index handler
  "attributes": [
    { "name": "propName", "writable": false, "return": "Type", "flags": ["kPrototype"] }
  ],
  "operations": [
    { "name": "methodName", "args": ["ArgType"], "return": "ReturnType", "flags": ["kPrototype"] }
  ],
  "exposed_constructs": []         // constructors exposed on global object
}
```

### JSON Field Rules
- `flags: ["Illegal"]` — constructor throws TypeError (abstract/utility classes)
- `flags: ["NoInterfaceObject"]` — no JS constructor, no interface object exposed
- `flags: []` — normal constructable class
- Primitive return/arg types: boolean, string, int16, uint16, int32, uint32, int64, uint64, double
- Non-primitive types: use class name directly (e.g., "Node", "Element", "Document")
- `"return": null` for void operations

## Header (.h) Rules

```cpp
#pragma once

#include "base/config.h"
#include "path/to/parent.h"          // or "embedder/script_wrappable.h" if parent is null

namespace dweb {

// Forward declare non-primitive types used as return/param
class SomeType;

class BASE_EXPORT ClassName : public ParentClass {
  DEFINE_WRAPPERTYPEINFO();

 public:
  ClassName();
  ~ClassName();

  // Attributes → GetPascalName() getter
  ReturnType GetPascalName() { return default_value; }

  // Writable attributes → also add setter
  void SetPascalName(Type value) {}

  // Operations → PascalName() method
  ReturnType PascalName(ArgType arg) { return default_value; }

  void Trace(cppgc::Visitor* visitor) const override;
};

}  // namespace dweb
```

### Header Rules
- If `parent` is null → include `"embedder/script_wrappable.h"` and extend `embd::ScriptWrappable`
- If `parent` is set → include `"path/to/parent.h"` and extend `ParentClass`
- Primitive return types (in IdlCppMap): use value semantics (e.g., `uint32_t`, `bool`, `std::string`, `double`)
- Non-primitive return types: use pointer semantics (e.g., `Node*`, `Element*`, `Document*`)
- Non-primitive types used in attributes/operations: add forward declarations before class
- Attribute getter format: `ReturnType GetPascalName()` — prefix PascalCase name with "Get"
- Attribute setter format: `void SetPascalName(Type value)` — prefix PascalCase name with "Set"
- Operation format: `ReturnType PascalName(ArgType arg)` — just PascalCase name
- `"return": null` → `void` return type
- `"return": "string"` → `std::string` (by value)
- Default returns: pointers → `nullptr`, strings → `""`, bool → `false`, numbers → `0`

## Source (.cpp) Rules

```cpp
#include "path/to/class.h"

#include "embedder/script_wrappable.h"  // ONLY if parent is null (direct ScriptWrappable)

namespace dweb {

ClassName::ClassName() {}
ClassName ::~ClassName() {}

void ClassName::Trace(cppgc::Visitor* visitor) const {
  embd::ScriptWrappable::Trace(visitor);
}

}  // namespace dweb
```

### Source Rules
- Only include `"embedder/script_wrappable.h"` if the class extends `embd::ScriptWrappable` directly
- Constructor/destructor bodies are always empty `{}`
- Trace always calls `embd::ScriptWrappable::Trace(visitor)`
- If parent is non-null and non-ScriptWrappable, don't include extra headers
- File naming: snake_case of class name (e.g., `character_data.cpp`, `named_node_map.cpp`)

## Directory Placement
- `src/core/dom/` — DOM nodes and collections
- `src/core/dom/html/` — HTML-specific elements
- `src/core/event/` — Event types
- `src/core/` — Top-level window/global objects
