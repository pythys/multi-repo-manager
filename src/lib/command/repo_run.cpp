#include "command/repo_run.hpp"
#include "presentation/output_view.hpp"
#include "presentation/tracked_operation.hpp"
#include "util/common.hpp"
#include "util/constants.hpp"
#include <atomic>
#include <boost/asio.hpp>
#include <cstddef>
#include <exception>
#include <utility>

namespace asio = boost::asio;

namespace {
struct Node {
    const Tree *tree;
    const Repo *repo;
    std::optional<std::size_t> parent;
};

struct Run {
    Tracker &tracker;
    const RepoRunOptions &options;
    const std::function<void(RepoJob &)> &work;
    std::vector<Node> nodes;
    std::atomic_bool has_error{false};
};

void run_job(Run &run, RepoJob &job) {
    const std::string &root = job.tree().root;
    const std::string &name = job.repo().name;
    run.tracker.set_phase(root, name, RepoPhase::RUNNING);
    try {
        run.work(job);
    } catch (const std::exception &e) {
        job.fail(e.what());
    } catch (...) {
        job.fail("");
    }
    if (job.failed()) {
        run.has_error.store(true);
        return;
    }
    run.tracker.set_phase(
        root,
        name,
        RepoPhase::SUCCEEDED,
        run.options.success_message);
    if (job.hidden_on_success()) {
        run.tracker.remove_repo(root, name);
    }
}

void add_nodes(
    const Tree &tree,
    const std::vector<Repo> &repos,
    std::optional<std::size_t> parent,
    std::vector<Node> &nodes) {
    for (const auto &repo : repos) {
        const std::size_t index = nodes.size();
        nodes.push_back({.tree = &tree, .repo = &repo, .parent = parent});
        add_nodes(tree, repo.children, index, nodes);
    }
}

void post_jobs(
    asio::thread_pool &pool,
    Run &run,
    std::optional<std::size_t> parent_index,
    const std::shared_ptr<const RepoJob> &parent) {
    for (std::size_t i = 0; i < run.nodes.size(); ++i) {
        const Node &node = run.nodes[i];
        if (node.parent != parent_index) {
            continue;
        }
        asio::post(pool, [&, i, parent] {
            const auto job = std::make_shared<RepoJob>(
                run.tracker,
                *node.tree,
                *node.repo,
                parent);
            run_job(run, *job);
            post_jobs(pool, run, i, job);
        });
    }
}
} // namespace

RepoJob::RepoJob(
    Tracker &tracker,
    const Tree &tree,
    const Repo &repo,
    std::shared_ptr<const RepoJob> parent)
    : tracker_(tracker), tree_(tree), repo_(repo), parent_(std::move(parent)) {}

const Tree &RepoJob::tree() const {
    return tree_;
}

const Repo &RepoJob::repo() const {
    return repo_;
}

std::string RepoJob::path() const {
    return construct_repo_path(tree().path, repo().name);
}

const RepoJob *RepoJob::parent() const {
    return parent_.get();
}

void RepoJob::info(const std::string &message) {
    report(message, MessageLevel::INFO);
}

void RepoJob::output(const std::string &message) {
    report(message, MessageLevel::OUTPUT);
}

void RepoJob::warn(const std::string &message) {
    report(message, MessageLevel::WARNING);
}

void RepoJob::fail(const std::string &message) {
    failed_ = true;
    report(message.empty() ? "Unknown error" : message, MessageLevel::ERROR);
}

bool RepoJob::failed() const {
    return failed_;
}

void RepoJob::hide_on_success() {
    hidden_on_success_ = true;
}

bool RepoJob::hidden_on_success() const {
    return hidden_on_success_;
}

void RepoJob::report(const std::string &message, MessageLevel level) {
    tracker_.get().set_phase(
        tree().root,
        repo().name,
        failed_ ? RepoPhase::FAILED : RepoPhase::RUNNING,
        message,
        level);
}

int run_repos(
    const std::vector<Tree> &trees,
    const RepoRunOptions &options,
    const std::function<void(RepoJob &)> &work) {
    TrackedOperation operation(trees, DisplayFormat::PROGRESS, options.quiet);
    Run run{
        .tracker = operation.tracker(),
        .options = options,
        .work = work,
        .nodes = {},
    };
    for (const auto &tree : trees) {
        add_nodes(tree, tree.repos, std::nullopt, run.nodes);
    }
    for (std::size_t i = 0; i < options.parents.size(); ++i) {
        run.nodes.at(i).parent = options.parents[i];
    }
    asio::thread_pool pool(
        static_cast<std::size_t>(
            options.jobs > 0 ? options.jobs : SYNC_POOL_SIZE));
    post_jobs(pool, run, std::nullopt, nullptr);
    pool.join();
    return run.has_error.load() ? 1 : 0;
}
