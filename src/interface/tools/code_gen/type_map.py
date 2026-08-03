
IdlCppMap = {
    "null"          : "nullptr",
    "boolean"       : "bool",
    "string"        : "embd::String",
    "int16"         : "int16_t",
    "uint16"        : "uint16_t",
    "int32"         : "int32_t",
    "uint32"        : "uint32_t",
    "int64"         : "int64_t",
    "uint64"        : "uint64_t",
    "double"        : "double",
}

def get_cpp_type(idl_type: str) -> str:
    if idl_type in IdlCppMap.keys():
        return IdlCppMap[idl_type]
    else:
        return "nullptr"

def have_native_type(idl_type: str="", cpp_type: str="") -> bool:
    if idl_type:
        return idl_type in IdlCppMap.keys()
    if cpp_type:
        return any(cpp_type in str(value) for value in IdlCppMap.values())