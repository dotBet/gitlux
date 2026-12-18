cmake_minimum_required(VERSION 3.16)
project(GitLux LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/W4)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

find_package(ZLIB REQUIRED)

add_library(gitlux_core
    src/graph.c
    src/git_repo.c
    src/parser.c
)
target_include_directories(gitlux_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(gitlux_core PUBLIC ZLIB::ZLIB)

add_executable(gitlux src/main.c)
target_link_libraries(gitlux PRIVATE gitlux_core)

include(GNUInstallDirs)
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
    endif()
endif()
