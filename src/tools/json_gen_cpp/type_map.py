import re

IdlCppMap = {
    "any"                   : "embd::ScriptValue",
    "object"                : "embd::ScriptObject",
    "null"                  : "std::nullptr_t",
    "undefined"             : "embd::JSUndefined",
    "string"                : "embd::String",
    "boolean"               : "bool",
    "int16"                 : "int16_t",
    "uint16"                : "uint16_t",
    "int32"                 : "int32_t",
    "uint32"                : "uint32_t",
    "int64"                 : "int64_t",
    "uint64"                : "uint64_t",
    "double"                : "double",
    "short"                 : "int16_t",
    "unsigned short"        : "uint16_t",
    "long"                  : "int32_t",
    "unsigned long"         : "uint32_t",
    "long long"             : "int64_t",
    "unsigned long long"    : "uint64_t",
    "..."                   : "std::vector<embd::ScriptValue>",
}

def is_base_idl_type(idl_type: str="") -> bool:
    if idl_type:
        return idl_type in IdlCppMap.keys()
    
def is_base_cpp_type(cpp_type: str="") -> bool:
    if cpp_type:
        return any(cpp_type in str(value) for value in IdlCppMap.values())

def get_cpp_type_by_idl(idl_type: str="") -> str:
    idl_type = "null" if idl_type == None else idl_type
    if is_base_idl_type(idl_type):
        return IdlCppMap[idl_type]
    else:
        return idl_type

def is_optional_type(idl_type: str) -> bool:
    if idl_type == None:
        return False
    return "optional " in idl_type or idl_type == "..."
def get_optional_type(idl_type: str) -> str:
    if idl_type == "...":
        return idl_type
    args = idl_type.split(" ")
    args.pop(0)
    arg = " ".join(args)
    return arg

def is_function_type(idl_type: str) -> bool:
    if idl_type == None:
        return False
    pattern = r'^function<.*>$'
    return bool(re.match(pattern, idl_type))
def get_function_type(idl_type: str) -> str:
    match = re.search(r'function<(.+?)>', idl_type)
    if match:
        return match.group(1).strip()
    return ""

def is_array_type(idl_type: str) -> bool:
    if idl_type == None:
        return False
    pattern = r'^array<.*>$'
    return bool(re.match(pattern, idl_type))
def get_array_type(idl_type: str) -> str:
    match = re.search(r'array<(.+?)>', idl_type)
    if match:
        return match.group(1).strip()
    return ""

def is_promise_type(idl_type: str) -> bool:
    if idl_type == None:
        return False
    pattern = r'^promise<.*>$'
    return bool(re.match(pattern, idl_type))
def get_promise_type(idl_type: str) -> str:
    match = re.search(r'promise<(.+?)>', idl_type)
    if match:
        return match.group(1).strip()
    return ""

def get_absolute_idl_type(idl_type):
    idl_type = "undefined" if not idl_type else idl_type
    if is_optional_type(idl_type):
        if idl_type == "...":
            return idl_type
        idl_type = get_optional_type(idl_type)
        return get_absolute_idl_type(idl_type)
    if is_promise_type(idl_type):
        idl_type = get_promise_type(idl_type)
    elif is_function_type(idl_type):
        idl_type = get_function_type(idl_type)
    elif is_array_type(idl_type):
        idl_type = get_array_type(idl_type)
    return idl_type

def get_type_cpp(idl_type):
    idl_type = "undefined" if not idl_type else idl_type
    if is_optional_type(idl_type):
        idl_type = get_optional_type(idl_type)
    if is_base_idl_type(idl_type):
        return get_cpp_type_by_idl(idl_type)
    
    elif is_promise_type(idl_type):
        return f"embd::ScriptPromise<{get_promise_type(idl_type)}>"
    elif is_function_type(idl_type):
        return get_function_type(idl_type)
    elif is_array_type(idl_type):
        idl_type = get_array_type(idl_type)
        return f"std::vector<{get_cpp_type_by_idl(idl_type)}{"" if is_base_idl_type(idl_type) else "*"}>"
    return idl_type
