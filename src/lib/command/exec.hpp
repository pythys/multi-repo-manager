#ifndef SRC_LIB_COMMAND_EXEC_HPP_
#define SRC_LIB_COMMAND_EXEC_HPP_

#include "core/tree.hpp"
#include "util/command_options.hpp"
#include <string>
#include <vector>

struct ExecPlanItem {
    std::string root;
    std::string root_path;
    std::string repo_name;
    std::string repo_path;
    std::string command;
};

struct ExecPlanResult {
    std::vector<ExecPlanItem> items;
    std::string error;
};

ExecPlanResult
plan_exec(const std::string &custom_command, const std::vector<Tree> &config);

int run_exec(const ExecutionOptions &options);

#endif // SRC_LIB_COMMAND_EXEC_HPP_
