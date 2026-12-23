find_package(Boost REQUIRED)
find_package(ftxui CONFIG REQUIRED)
find_package(GTest REQUIRED)
include(GoogleTest)

add_library(test_support STATIC main.cpp test_utils.cpp)
target_include_directories(test_support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(
    test_support
    PUBLIC TEST_RESOURCES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/resources")
target_link_libraries(test_support PUBLIC GTest::gtest mrm_core)

function(add_labelled_tests label)
    foreach(test_src ${ARGN})
        get_filename_component(test_name ${test_src} NAME_WE)
        add_executable(${test_name} ${test_src})
        target_link_libraries(${test_name} PRIVATE test_support)
        gtest_discover_tests(${test_name} DISCOVERY_MODE PRE_TEST
                             DISCOVERY_TIMEOUT 30 PROPERTIES LABELS ${label})
    endforeach()
endfunction()

add_labelled_tests(
    unit
    unit/completion_tests.cpp
    unit/config_diff_tests.cpp
    unit/directory_identity_tests.cpp
    unit/find_tests.cpp
    unit/nesting_tests.cpp
    unit/repo_run_tests.cpp
    unit/report_tests.cpp
    unit/runtime_tests.cpp
    unit/server_timeout_tests.cpp
    unit/ssh_credentials_tests.cpp
    unit/sync_plan_tests.cpp
    unit/tracker_tests.cpp
    unit/output_view_tests.cpp
    unit/config_tests.cpp
    unit/git_manager_tests.cpp
    unit/test_utils_tests.cpp)
target_link_libraries(report_tests PRIVATE ftxui::screen ftxui::dom)
target_link_libraries(server_timeout_tests PRIVATE Boost::headers)

add_labelled_tests(
    integration
    integration/cli_tests.cpp
    integration/config_loading_tests.cpp
    integration/sync_tests.cpp
    integration/remotesync_tests.cpp
    integration/status_tests.cpp
    integration/diff_tests.cpp
    integration/duplicate_directory_tests.cpp
    integration/exec_tests.cpp
    integration/init_tests.cpp
    integration/list_tests.cpp
    integration/update_tests.cpp)

if(UNIX)
    add_labelled_tests(integration integration/cancellation_tests.cpp
                       integration/save_tests.cpp)
    target_link_libraries(cancellation_tests PRIVATE Boost::headers)
    target_compile_definitions(cancellation_tests
                               PRIVATE MRM_BINARY="$<TARGET_FILE:mrm>")
    add_dependencies(cancellation_tests mrm)
endif()

add_labelled_tests(network network/clone_tests.cpp)

add_test(NAME InstallScript
         COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/integration/install_tests.sh)
set_tests_properties(InstallScript PROPERTIES LABELS integration
                                              SKIP_RETURN_CODE 77)
