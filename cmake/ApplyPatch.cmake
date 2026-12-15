# Applies SS_PATCH with SS_GIT in the working directory, a fetched dependency.
#
# FetchContent can rerun its patch step on a tree it already patched, so a
# patch that is already in place counts as applied.

execute_process(COMMAND "${SS_GIT}" apply --check "${SS_PATCH}"
                RESULT_VARIABLE _forward ERROR_VARIABLE _forward_err)
if(_forward EQUAL 0)
    execute_process(COMMAND "${SS_GIT}" apply "${SS_PATCH}"
                    RESULT_VARIABLE _rv ERROR_VARIABLE _err)
    if(NOT _rv EQUAL 0)
        message(FATAL_ERROR "git apply ${SS_PATCH} failed:\n${_err}")
    endif()
    return()
endif()

execute_process(COMMAND "${SS_GIT}" apply --reverse --check "${SS_PATCH}"
                RESULT_VARIABLE _reverse OUTPUT_QUIET ERROR_QUIET)
if(NOT _reverse EQUAL 0)
    message(FATAL_ERROR "${SS_PATCH} does not apply:\n${_forward_err}")
endif()
