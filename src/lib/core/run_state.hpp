#ifndef SRC_LIB_CORE_RUN_STATE_HPP_
#define SRC_LIB_CORE_RUN_STATE_HPP_

#include "core/tree.hpp"
#include <cstdint>
#include <string>
#include <vector>

enum class RepoPhase : std::uint8_t { QUEUED, RUNNING, SUCCEEDED, FAILED };
enum class MessageLevel : std::uint8_t { INFO, WARNING, ERROR, OUTPUT };

struct Message {
    std::string text;
    MessageLevel level;
};

struct RepoRun {
    std::string name;
    RepoPhase phase = RepoPhase::QUEUED;
    std::vector<Message> messages;
};

struct TreeRun {
    std::string root;
    std::vector<RepoRun> repos;
};

struct TrackerEvent {
    std::string root;
    std::string repo;
    RepoPhase phase = RepoPhase::QUEUED;
    MessageLevel level = MessageLevel::INFO;
    std::string message;
    bool removed = false;
    bool finished = false;
};

std::vector<TreeRun> queue_runs(const std::vector<Tree> &trees);

void apply_event(std::vector<TreeRun> &runs, TrackerEvent event);

#endif // SRC_LIB_CORE_RUN_STATE_HPP_
