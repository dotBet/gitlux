string(RANDOM LENGTH 12 ALPHABET 0123456789abcdef suffix)
set(repo "${TEST_ROOT}/gitlux-fixture-${suffix}")
file(MAKE_DIRECTORY "${repo}/nested/deep")

function(run_git)
    execute_process(COMMAND "${GIT}" -C "${repo}" ${ARGN}
        RESULT_VARIABLE status OUTPUT_QUIET ERROR_VARIABLE error)
    if(NOT status EQUAL 0)
        message(FATAL_ERROR "git ${ARGN} failed: ${error}")
    endif()
endfunction()

run_git(init -q)
run_git(config user.name "GitLux Test")
run_git(config user.email "gitlux-test@example.invalid")
# 62-byte index header + 18-byte path requires an additional 8-byte pad.
file(WRITE "${repo}/123456789012345678" "alignment\n")
file(WRITE "${repo}/nested/deep/final.py" "def target_symbol():\n    pass\n")
foreach(i RANGE 1 80)
    file(WRITE "${repo}/file${i}.py" "def function${i}():\n    pass\n")
endforeach()
run_git(add .)
run_git(commit -q -m fixture)
file(APPEND "${repo}/nested/deep/final.py" "\ndef second_symbol():\n    pass\n")
run_git(add nested/deep/final.py)
run_git(commit -q -m second)
run_git(gc --prune=now)

execute_process(COMMAND "${GITLUX}" build "${repo}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 0 OR NOT EXISTS "${repo}/.gitlux/graph.bin")
    message(FATAL_ERROR "Build failed (${status}): ${output}\n${error}")
endif()
if(NOT output MATCHES "opening nested/deep/final.py" OR
   NOT output MATCHES "Files: 82" OR NOT output MATCHES "Commits: 2" OR
   NOT output MATCHES "Build complete")
    message(FATAL_ERROR "Index was truncated or build did not complete: ${output}\n${error}")
endif()

execute_process(COMMAND "${GITLUX}" query --repo "${repo}" --node target_symbol
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 0 OR NOT output MATCHES "target_symbol")
    message(FATAL_ERROR "Query failed (${status}): ${output}\n${error}")
endif()

run_git(update-index --index-version 4)
execute_process(COMMAND "${GITLUX}" build "${repo}"
    RESULT_VARIABLE status OUTPUT_QUIET ERROR_VARIABLE error)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "Version 4 index build failed (${status}): ${error}")
endif()

file(REMOVE_RECURSE "${repo}")
