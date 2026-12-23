#include "core/tracker.hpp"
#include <utility>

void Tracker::populate(const std::vector<Tree> &initial) {
    std::scoped_lock<std::mutex> lock(mutex_);
    trees_ = initial;
    runs_ = queue_runs(initial);
}

void Tracker::set_phase(
    const std::string &root,
    const std::string &repo,
    RepoPhase phase,
    const std::string &message,
    MessageLevel level) {
    publish({
        .root = root,
        .repo = repo,
        .phase = phase,
        .level = level,
        .message = message,
    });
}

std::vector<Tree> Tracker::trees() const {
    std::scoped_lock<std::mutex> lock(mutex_);
    return trees_;
}

std::vector<TreeRun> Tracker::snapshot() const {
    std::scoped_lock<std::mutex> lock(mutex_);
    return runs_;
}

std::vector<TrackerEvent> Tracker::wait_events() {
    std::unique_lock<std::mutex> lock(mutex_);
    condition_.wait(lock, [&] { return closed_ || !events_.empty(); });
    return std::exchange(events_, {});
}

void Tracker::close() {
    std::scoped_lock<std::mutex> lock(mutex_);
    closed_ = true;
    condition_.notify_all();
}

void Tracker::remove_repo(const std::string &root, const std::string &name) {
    publish({.root = root, .repo = name, .message = {}, .removed = true});
}

void Tracker::finish_repo(
    const std::string &root,
    const std::string &name,
    RepoPhase phase) {
    publish({
        .root = root,
        .repo = name,
        .phase = phase,
        .message = {},
        .finished = true,
    });
}

void Tracker::publish(const TrackerEvent &event) {
    std::scoped_lock<std::mutex> lock(mutex_);
    if (closed_) {
        return;
    }
    apply_event(runs_, event);
    events_.push_back(event);
    condition_.notify_one();
}
