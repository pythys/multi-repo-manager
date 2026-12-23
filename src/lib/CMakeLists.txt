find_package(Boost REQUIRED)
find_package(CLI11 CONFIG REQUIRED)
find_package(ftxui CONFIG REQUIRED)
find_package(libgit2 CONFIG REQUIRED)
find_package(yaml-cpp CONFIG REQUIRED)

add_library(mrm_core STATIC)

target_sources(
    mrm_core
    PRIVATE cli.cpp
            command/completion.cpp
            command/diff.cpp
            command/exec.cpp
            command/find.cpp
            command/init.cpp
            command/list.cpp
            command/process_group.cpp
            command/remotesync.cpp
            command/repo_run.cpp
            command/staged_clone.cpp
            command/status.cpp
            command/sync.cpp
            command/sync_action.cpp
            command/sync_plan.cpp
            command/update.cpp
            completion/completion_bash.cpp
            completion/completion_spec.cpp
            completion/completion_zsh.cpp
            core/nesting.cpp
            core/tracker.cpp
            core/run_state.cpp
            core/tree.cpp
            persistence/config.cpp
            persistence/discovery.cpp
            persistence/duplicates.cpp
            presentation/config_diff.cpp
            presentation/line_list.cpp
            presentation/output_view.cpp
            presentation/report.cpp
            presentation/tracked_operation.cpp
            util/cancellation.cpp
            util/common.cpp
            util/directory_identity.cpp
            util/runtime.cpp
            util/signals_blocked.cpp
            util/unique_directory.cpp
            vcs/git_connection.cpp
            vcs/git_manager.cpp
            vcs/git_resource.cpp
            vcs/git_status.cpp
            vcs/git_worktree.cpp
            vcs/ssh_credentials.cpp)

target_include_directories(mrm_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(mrm_core PRIVATE Boost::headers Boost::filesystem)
target_link_libraries(mrm_core PUBLIC CLI11::CLI11)
target_link_libraries(mrm_core PRIVATE ftxui::screen ftxui::dom
                                       ftxui::component)
target_link_libraries(mrm_core PUBLIC libgit2::libgit2)
target_link_libraries(mrm_core PUBLIC yaml-cpp::yaml-cpp)
