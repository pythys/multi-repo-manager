#ifndef SRC_LIB_COMMAND_REPO_RUN_HPP_
#define SRC_LIB_COMMAND_REPO_RUN_HPP_

#include "core/tracker.hpp"
#include "core/tree.hpp"
#include "persistence/duplicates.hpp"
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class RepoJob {
  public:
    RepoJob(
        Tracker &tracker,
        const Tree &tree,
        const Repo &repo,
        std::shared_ptr<const RepoJob> parent);

    const Tree &tree() const;
    const Repo &repo() const;
    std::string path() const;
    const RepoJob *parent() const;

    void info(const std::string &message);
    void output(const std::string &message);
    void warn(const std::string &message);
    void fail(const std::string &message);
    bool failed() const;
    void hide_on_success();
    bool hidden_on_success() const;

  private:
    void report(const std::string &message, MessageLevel level);

    std::reference_wrapper<Tracker> tracker_;
    std::reference_wrapper<const Tree> tree_;
    std::reference_wrapper<const Repo> repo_;
    std::shared_ptr<const RepoJob> parent_;
    bool failed_ = false;
    bool hidden_on_success_ = false;
};

struct RepoRunOptions {
    int jobs = 0;
    bool quiet = false;
    std::string success_message;
    // NOLINTNEXTLINE(readability-redundant-member-init)
    std::vector<std::optional<std::size_t>> parents = {};
    // NOLINTNEXTLINE(readability-redundant-member-init)
    RepoErrors errors = {};
};

int run_repos(
    const std::vector<Tree> &trees,
    const RepoRunOptions &options,
    const std::function<void(RepoJob &)> &work);

#endif // SRC_LIB_COMMAND_REPO_RUN_HPP_
