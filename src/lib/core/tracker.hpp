#ifndef SRC_LIB_CORE_TRACKER_HPP_
#define SRC_LIB_CORE_TRACKER_HPP_

#include "core/run_state.hpp"
#include "core/tree.hpp"
#include <condition_variable>
#include <mutex>
#include <string>
#include <vector>

class Tracker {
  public:
    void populate(const std::vector<Tree> &initial);

    void set_phase(
        const std::string &root,
        const std::string &repo,
        RepoPhase phase,
        const std::string &message = "",
        MessageLevel level = MessageLevel::INFO);

    std::vector<Tree> trees() const;

    std::vector<TreeRun> snapshot() const;

    std::vector<TrackerEvent> wait_events();

    void close();

    void remove_repo(const std::string &root, const std::string &name);

    void finish_repo(
        const std::string &root,
        const std::string &name,
        RepoPhase phase);

  private:
    void publish(const TrackerEvent &event);

    mutable std::mutex mutex_;
    std::condition_variable condition_;
    std::vector<Tree> trees_;
    std::vector<TreeRun> runs_;
    std::vector<TrackerEvent> events_;
    bool closed_ = false;
};

#endif // SRC_LIB_CORE_TRACKER_HPP_
