cmake_minimum_required(VERSION 3.29)
project(QtV8)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# 根据自己的环境配置一下三个目录：
# Qt工具套件目录
set(CMAKE_PREFIX_PATH "D:/Qt/6.9.1/msvc2022_x64_static_mt")
# v8引擎源码目录
set(V8_SRC_DIR "E:/src/v8_13.0.245.18/v8")
set(ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}")

# ============================================================
# Code Generation: JSON → V8 Binding Layer
# Generates v8_xxx.h / v8_xxx.cpp from src/interface/*.json
# ============================================================
find_package(Python3 REQUIRED COMPONENTS Interpreter)

# Collect all JSON interface definition files
file(GLOB INTERFACE_JSON_FILES "${ROOT_DIR}/src/interface/*.json")

# Derive generated output files: v8_{name}.h / v8_{name}.cpp → build dir
set(CODEGEN_OUTPUT_DIR "${CMAKE_BINARY_DIR}/generated/interface")
set(CODEGEN_OUTPUT_FILES "")
foreach(json_file ${INTERFACE_JSON_FILES})
    get_filename_component(base_name ${json_file} NAME_WE)
    list(APPEND CODEGEN_OUTPUT_FILES
        "${CODEGEN_OUTPUT_DIR}/v8_${base_name}.h"
        "${CODEGEN_OUTPUT_DIR}/v8_${base_name}.cpp"
    )
endforeach()

# Stamp file to track generation freshness
set(CODEGEN_STAMP "${CMAKE_BINARY_DIR}/codegen.stamp")

add_custom_command(
    OUTPUT ${CODEGEN_OUTPUT_FILES} ${CODEGEN_STAMP}
    COMMAND ${Python3_EXECUTABLE}
        "${ROOT_DIR}/tools/codegen/gen_all.py"
        "--output-dir" "${CODEGEN_OUTPUT_DIR}"
    COMMAND ${CMAKE_COMMAND} -E touch ${CODEGEN_STAMP}
    DEPENDS
        "${ROOT_DIR}/tools/codegen/gen_all.py"
        "${ROOT_DIR}/tools/codegen/gen_interface.py"
        ${INTERFACE_JSON_FILES}
    COMMENT "[codegen] Generating V8 binding code → ${CODEGEN_OUTPUT_DIR}"
    VERBATIM
)

# Phony target to invoke codegen manually
add_custom_target(codegen DEPENDS ${CODEGEN_STAMP})

add_executable(QtV8
	src/main.cpp

	src/base/logger.cpp

	src/embedder/read_value.h
	src/embedder/exception_messages.h
	src/embedder/check_argument.h
	src/embedder/v8_binding.h
	src/embedder/v8_object_constructor.cpp
	src/embedder/v8_object_constructor.h
	src/embedder/generated_code_helper.cpp
	src/embedder/generated_code_helper.h
	src/embedder/wrapper_type_info.cpp
	src/embedder/wrapper_type_info.h
	src/embedder/script_wrappable.cpp
	src/embedder/script_wrappable.h
	src/embedder/v8_per_isolate_data.cpp
	src/embedder/v8_per_isolate_data.h
	src/embedder/v8_per_context_data.cpp
	src/embedder/v8_per_context_data.h
	src/embedder/v8_initialize.cpp
	src/embedder/v8_initialize.h

	src/gui/QtV8GUI.cpp
	src/gui/QtV8GUI.h
	src/gui/QtV8GUI.ui
	src/gui/qt_v8_thread.cpp
	src/gui/qt_v8_thread.h
	src/gui/v8_runner.cpp
	src/gui/v8_runner.h
	src/gui/qt_console_delegate.cpp
	src/gui/qt_console_delegate.h

	src/module/qt_platform.cpp
	src/module/qt_platform.h
	src/module/qt_task_runner.cpp
	src/module/qt_task_runner.h
	src/module/initializer.cpp
	src/module/initializer.h
	src/module/isolate_handle.cpp
	src/module/isolate_handle.h
	src/module/context_handle.cpp
	src/module/context_handle.h
	src/module/inspector/inspector_agent.cpp
	src/module/inspector/inspector_agent.h

	src/interface/dao.cpp
	src/interface/dao.h
	src/interface/driver_loader.cpp
	src/interface/driver_loader.h
	src/interface/event.cpp
	src/interface/event.h

	# Generated V8 bridge files (output to build dir)
	${CODEGEN_OUTPUT_FILES}
)

# Ensure generated binding code is up-to-date before building QtV8
add_dependencies(QtV8 codegen)

# Mark codegen output files as GENERATED for IDE awareness
set_source_files_properties(${CODEGEN_OUTPUT_FILES} PROPERTIES GENERATED TRUE)
source_group("Generated\\Interface" FILES ${CODEGEN_OUTPUT_FILES})

add_compile_definitions(_ITERATOR_DEBUG_LEVEL=0)
add_compile_options(
	$<$<CXX_COMPILER_ID:MSVC>:/MT>
	$<$<AND:$<CXX_COMPILER_ID:Clang>,$<PLATFORM_ID:Windows>>:/MT>
)
target_compile_definitions(QtV8 PUBLIC
	#	V8_ENABLE_SANDBOX
	V8_COMPRESS_POINTERS
	#	V8_COMPRESS_POINTERS_IN_SHARED_CAGE
	V8_31BIT_SMIS_ON_64BIT_ARCH
	V8_TYPED_ARRAY_MAX_SIZE_IN_HEAP=64
	V8_INTL_SUPPORT
	V8_ATOMIC_OBJECT_FIELD_WRITES
	V8_ENABLE_LAZY_SOURCE_POSITIONS
	V8_SHARED_RO_HEAP
	V8_ENABLE_WEBASSEMBLY
	CPPGC_CAGED_HEAP
	CPPGC_YOUNG_GENERATION
	CPPGC_POINTER_COMPRESSION
	CPPGC_SLIM_WRITE_BARRIER
	CPPGC_ENABLE_LARGER_CAGE

	$<$<CONFIG:Debug>:DEBUG>
	$<$<PLATFORM_ID:Windows>:OS_WIN;NOMINMAX;_WIN32_WINNT=0x0601>
	$<$<PLATFORM_ID:Linux>:OS_LINUX>
	$<$<PLATFORM_ID:Darwin>:OS_MAC>
)

target_compile_options(QtV8 PRIVATE
	$<$<CXX_COMPILER_ID:MSVC>:/MT;/GR;/EHsc;/Zi;/utf-8;/wd4275;/wd4251;/wd4834>
	$<$<AND:$<CXX_COMPILER_ID:Clang>,$<PLATFORM_ID:Windows>>:/MT;/GR;/EHsc;/Zi;-Wno-unused-result>
	$<$<AND:$<CXX_COMPILER_ID:Clang>,$<NOT:$<PLATFORM_ID:Windows>>>:-fno-rtti;-fno-exceptions;-Wno-unused-result>
	$<$<CXX_COMPILER_ID:GNU>:-Wno-unused-result>

	$<$<AND:$<CONFIG:Release>,$<PLATFORM_ID:Windows>>:/O2>
	$<$<AND:$<CONFIG:Debug>,$<NOT:$<PLATFORM_ID:Windows>>>:-g>
	$<$<AND:$<CONFIG:Release>,$<NOT:$<PLATFORM_ID:Windows>>>:-O2>
)

target_include_directories(QtV8 PRIVATE
	${ROOT_DIR}
	${ROOT_DIR}/src
	${CODEGEN_OUTPUT_DIR}  # generated v8_ bridge files
	${V8_SRC_DIR}
	${V8_SRC_DIR}/include
	${V8_SRC_DIR}/include/libplatform
)

target_link_directories(QtV8 PRIVATE ${V8_SRC_DIR}/out/clang_x64_release/obj)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets WebSockets)
target_link_libraries(QtV8 PRIVATE
	v8_monolith winmm dbghelp
	Qt::Core Qt::Gui Qt::Widgets Qt6::WebSockets
)

set(ABSL_MSVC_STATIC_RUNTIME ON CACHE BOOL "Use static runtime" FORCE)
set(ABSL_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(ABSL_PROPAGATE_CXX_STD ON CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
add_subdirectory(src/third_party/abseil-cpp)
target_link_libraries(QtV8 PRIVATE absl::flat_hash_map absl::node_hash_map)

set_target_properties(QtV8 PROPERTIES WIN32_EXECUTABLE TRUE)
