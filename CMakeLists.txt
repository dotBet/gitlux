cmake_minimum_required(VERSION 3.16)
project(GitLux LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
option(GITLUX_DUCKDB "Enable DuckDB and Parquet export" OFF)
option(GITLUX_TREE_SITTER "Enable Tree-sitter language parsers" OFF)

find_package(ZLIB REQUIRED)
include(FetchContent)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_CLI OFF CACHE BOOL "" FORCE)
set(USE_HTTPS OFF CACHE STRING "" FORCE)
set(USE_SSH OFF CACHE STRING "" FORCE)
FetchContent_Declare(libgit2
    GIT_REPOSITORY https://github.com/libgit2/libgit2.git
    GIT_TAG v1.9.1
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(libgit2)

add_library(gitlux_core
    src/graph.c
    src/git_repo.c
    src/parser.c
)
target_include_directories(gitlux_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${libgit2_SOURCE_DIR}/include ${libgit2_BINARY_DIR}/include)
target_link_libraries(gitlux_core PUBLIC ZLIB::ZLIB libgit2package)
if(GITLUX_TREE_SITTER)
    FetchContent_Declare(gl_ts_runtime
        GIT_REPOSITORY https://github.com/tree-sitter/tree-sitter.git
        GIT_TAG v0.25.4 GIT_SHALLOW TRUE SOURCE_SUBDIR _gitlux_unused)
    FetchContent_MakeAvailable(gl_ts_runtime)
    add_library(gitlux_ts_runtime STATIC "${gl_ts_runtime_SOURCE_DIR}/lib/src/lib.c")
    target_include_directories(gitlux_ts_runtime PUBLIC "${gl_ts_runtime_SOURCE_DIR}/lib/include"
        PRIVATE "${gl_ts_runtime_SOURCE_DIR}/lib/src")
    target_compile_definitions(gitlux_ts_runtime PRIVATE _POSIX_C_SOURCE=200112L _DEFAULT_SOURCE)

    function(gitlux_grammar name repository tag subdir)
        FetchContent_Declare(gl_ts_${name}
            GIT_REPOSITORY "${repository}" GIT_TAG "${tag}" GIT_SHALLOW TRUE
            SOURCE_SUBDIR _gitlux_unused)
        FetchContent_MakeAvailable(gl_ts_${name})
        set(grammar_dir "${gl_ts_${name}_SOURCE_DIR}/${subdir}src")
        add_library(gitlux_ts_${name} STATIC "${grammar_dir}/parser.c")
        if(EXISTS "${grammar_dir}/scanner.c")
            target_sources(gitlux_ts_${name} PRIVATE "${grammar_dir}/scanner.c")
        endif()
        target_include_directories(gitlux_ts_${name} PRIVATE "${grammar_dir}")
        target_link_libraries(gitlux_core PUBLIC gitlux_ts_${name})
        set(gl_ts_${name}_SOURCE_DIR "${gl_ts_${name}_SOURCE_DIR}" PARENT_SCOPE)
    endfunction()
    gitlux_grammar(c https://github.com/tree-sitter/tree-sitter-c.git v0.24.1 "")
    gitlux_grammar(cpp https://github.com/tree-sitter/tree-sitter-cpp.git v0.23.4 "")
    gitlux_grammar(python https://github.com/tree-sitter/tree-sitter-python.git v0.23.6 "")
    gitlux_grammar(javascript https://github.com/tree-sitter/tree-sitter-javascript.git v0.23.1 "")
    gitlux_grammar(typescript https://github.com/tree-sitter/tree-sitter-typescript.git v0.23.2 "typescript/")
    add_library(gitlux_ts_tsx STATIC "${gl_ts_typescript_SOURCE_DIR}/tsx/src/parser.c"
        "${gl_ts_typescript_SOURCE_DIR}/tsx/src/scanner.c")
    target_include_directories(gitlux_ts_tsx PRIVATE "${gl_ts_typescript_SOURCE_DIR}/tsx/src")
    target_link_libraries(gitlux_core PUBLIC gitlux_ts_tsx)
    gitlux_grammar(csharp https://github.com/tree-sitter/tree-sitter-c-sharp.git v0.23.5 "")
    FetchContent_Declare(gl_ts_sql
        GIT_REPOSITORY https://github.com/DerekStride/tree-sitter-sql.git
        GIT_TAG df94628d6880d4850573bd8e632959b118c457de
        SOURCE_SUBDIR _gitlux_unused)
    FetchContent_MakeAvailable(gl_ts_sql)
    add_library(gitlux_ts_sql STATIC "${gl_ts_sql_SOURCE_DIR}/src/parser.c"
        "${gl_ts_sql_SOURCE_DIR}/src/scanner.c")
    target_include_directories(gitlux_ts_sql PRIVATE "${gl_ts_sql_SOURCE_DIR}/src")
    target_sources(gitlux_core PRIVATE src/tree_sitter_parser.c)
    target_link_libraries(gitlux_core PUBLIC gitlux_ts_runtime gitlux_ts_sql)
    target_compile_definitions(gitlux_core PUBLIC GITLUX_TREE_SITTER=1)
endif()
if(GITLUX_DUCKDB)
    find_path(DUCKDB_INCLUDE_DIR duckdb.h REQUIRED)
    find_library(DUCKDB_LIBRARY NAMES duckdb REQUIRED)
    target_sources(gitlux_core PRIVATE src/duckdb_export.c)
    target_include_directories(gitlux_core PRIVATE ${DUCKDB_INCLUDE_DIR})
    target_link_libraries(gitlux_core PUBLIC ${DUCKDB_LIBRARY})
    target_compile_definitions(gitlux_core PUBLIC GITLUX_DUCKDB=1)
endif()

include(GNUInstallDirs)
add_executable(gitlux src/main.c)
target_link_libraries(gitlux PRIVATE gitlux_core)
if(GITLUX_DUCKDB AND WIN32)
    get_filename_component(DUCKDB_LIBRARY_DIR "${DUCKDB_LIBRARY}" DIRECTORY)
    find_file(DUCKDB_RUNTIME NAMES duckdb.dll PATHS "${DUCKDB_LIBRARY_DIR}" NO_DEFAULT_PATH)
    if(DUCKDB_RUNTIME)
        add_custom_command(TARGET gitlux POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${DUCKDB_RUNTIME}" "$<TARGET_FILE_DIR:gitlux>")
        install(FILES "${DUCKDB_RUNTIME}" DESTINATION ${CMAKE_INSTALL_BINDIR})
    endif()
endif()
if(MSVC)
    target_compile_options(gitlux_core PRIVATE /W4)
    target_compile_options(gitlux PRIVATE /W4)
else()
    target_compile_options(gitlux_core PRIVATE -Wall -Wextra -Wpedantic)
    target_compile_options(gitlux PRIVATE -Wall -Wextra -Wpedantic)
endif()

install(TARGETS gitlux
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

include(CTest)
if(BUILD_TESTING)
    add_executable(gitlux_tests tests/test_graph.c)
    target_link_libraries(gitlux_tests PRIVATE gitlux_core)
    add_test(NAME gitlux_tests COMMAND gitlux_tests)
    find_package(Git QUIET)
    if(GIT_FOUND)
        add_test(NAME gitlux_repository
            COMMAND ${CMAKE_COMMAND}
                "-DGITLUX=$<TARGET_FILE:gitlux>"
                "-DGIT=${GIT_EXECUTABLE}"
                "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_repository.cmake")
        find_package(Python3 COMPONENTS Interpreter QUIET)
        if(Python3_Interpreter_FOUND)
            if(GITLUX_DUCKDB)
                add_executable(gitlux_duckdb_check tests/test_duckdb.c)
                target_include_directories(gitlux_duckdb_check PRIVATE ${DUCKDB_INCLUDE_DIR})
                target_link_libraries(gitlux_duckdb_check PRIVATE ${DUCKDB_LIBRARY})
                set(DUCKDB_CHECK "$<TARGET_FILE:gitlux_duckdb_check>")
            endif()
            add_test(NAME gitlux_export
                COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_export.py"
                    "$<TARGET_FILE:gitlux>" "${GIT_EXECUTABLE}" ${DUCKDB_CHECK})
            if(GITLUX_TREE_SITTER)
                add_test(NAME gitlux_tree_sitter
                    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_tree_sitter.py"
                        "$<TARGET_FILE:gitlux>" "${GIT_EXECUTABLE}")
            endif()
        endif()
    endif()
endif()
