if(NOT DEFINED GIT_EXECUTABLE OR
        NOT DEFINED HAVEL_FETCH_REPOSITORY OR
        NOT DEFINED HAVEL_FETCH_COMMIT OR
        NOT DEFINED HAVEL_FETCH_SOURCE_DIR)
    message(FATAL_ERROR "FetchHavel.cmake requires the Git executable, repository, commit, and source directory")
endif()

if(NOT EXISTS "${HAVEL_FETCH_SOURCE_DIR}/.git")
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" clone --no-checkout
            --config advice.detachedHead=false
            "${HAVEL_FETCH_REPOSITORY}" "${HAVEL_FETCH_SOURCE_DIR}"
        RESULT_VARIABLE _clone_result)
    if(NOT _clone_result EQUAL 0)
        message(FATAL_ERROR "Failed to clone ${HAVEL_FETCH_REPOSITORY}")
    endif()
endif()

# Do not persist safe.directory globally or rely on repository-local config:
# Git only honors this protected setting from command/system/global scopes.
execute_process(
    COMMAND "${GIT_EXECUTABLE}" -c "safe.directory=${HAVEL_FETCH_SOURCE_DIR}"
        -C "${HAVEL_FETCH_SOURCE_DIR}" checkout "${HAVEL_FETCH_COMMIT}" --
    RESULT_VARIABLE _checkout_result)
if(NOT _checkout_result EQUAL 0)
    message(FATAL_ERROR "Failed to check out Havel commit ${HAVEL_FETCH_COMMIT}")
endif()

execute_process(
    COMMAND "${GIT_EXECUTABLE}" -c "safe.directory=${HAVEL_FETCH_SOURCE_DIR}"
        -C "${HAVEL_FETCH_SOURCE_DIR}" rev-parse HEAD
    OUTPUT_VARIABLE _actual_commit
    OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE _rev_parse_result)
if(NOT _rev_parse_result EQUAL 0 OR NOT _actual_commit STREQUAL HAVEL_FETCH_COMMIT)
    message(FATAL_ERROR
        "Havel checkout revision ${_actual_commit} does not match ${HAVEL_FETCH_COMMIT}")
endif()

if(DEFINED HAVEL_FETCH_PATCH)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" -c "safe.directory=${HAVEL_FETCH_SOURCE_DIR}"
            -C "${HAVEL_FETCH_SOURCE_DIR}" apply --check "${HAVEL_FETCH_PATCH}"
        RESULT_VARIABLE _patch_check_result)
    if(_patch_check_result EQUAL 0)
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" -c "safe.directory=${HAVEL_FETCH_SOURCE_DIR}"
                -C "${HAVEL_FETCH_SOURCE_DIR}" apply "${HAVEL_FETCH_PATCH}"
            RESULT_VARIABLE _patch_result)
        if(NOT _patch_result EQUAL 0)
            message(FATAL_ERROR "Failed to apply Havel patch ${HAVEL_FETCH_PATCH}")
        endif()
    else()
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" -c "safe.directory=${HAVEL_FETCH_SOURCE_DIR}"
                -C "${HAVEL_FETCH_SOURCE_DIR}" apply --reverse --check "${HAVEL_FETCH_PATCH}"
            RESULT_VARIABLE _patch_applied_result)
        if(NOT _patch_applied_result EQUAL 0)
            message(FATAL_ERROR
                "Havel patch ${HAVEL_FETCH_PATCH} neither applies nor is already applied")
        endif()
        message(STATUS "Havel patch is already applied: ${HAVEL_FETCH_PATCH}")
    endif()
endif()
