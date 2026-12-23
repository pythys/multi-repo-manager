#include "core/tracker.hpp"
#include "core/tree.hpp"
#include <chrono>
#include <future>
#include <gtest/gtest.h>
#include <vector>

namespace {
constexpr int WAITER_SLEEP_MS = 10;

std::vector<Tree> make_trees() {
    return {
        Tree{
            .root = "root",
            .repos =
                {
                    Repo{
                        .name = "repo",
                        .remotes = {},
                        .branches = {},
                    },
                },
        },
    };
}
} // namespace

TEST(TrackerTests, SetPhaseUpdatesSnapshotAndMessage) {
    Tracker tracker;
    tracker.populate(make_trees());
    tracker.set_phase("root", "repo", RepoPhase::RUNNING, "starting");

    const auto snapshot = tracker.snapshot();
    ASSERT_EQ(1, snapshot.size());
    ASSERT_EQ(1, snapshot[0].repos.size());
    EXPECT_EQ(RepoPhase::RUNNING, snapshot[0].repos[0].phase);
    ASSERT_EQ(1, snapshot[0].repos[0].messages.size());
    EXPECT_EQ("starting", snapshot[0].repos[0].messages[0].text);
}

TEST(TrackerTests, WaitNextEventReturnsPublishedEvent) {
    Tracker tracker;
    tracker.populate(make_trees());
    tracker.set_phase("root", "repo", RepoPhase::SUCCEEDED, "done");

    const auto events = tracker.wait_events();
    ASSERT_EQ(1, events.size());
    const TrackerEvent &event = events[0];
    EXPECT_EQ("root", event.root);
    EXPECT_EQ("repo", event.repo);
    EXPECT_EQ(RepoPhase::SUCCEEDED, event.phase);
    EXPECT_EQ(MessageLevel::INFO, event.level);
    EXPECT_EQ("done", event.message);
}

TEST(TrackerTests, CloseUnblocksWaiter) {
    Tracker tracker;
    tracker.populate(make_trees());
    auto waiter = std::async(std::launch::async, [&tracker] {
        return tracker.wait_events();
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(WAITER_SLEEP_MS));
    tracker.close();

    EXPECT_TRUE(waiter.get().empty());
}

TEST(TrackerTests, EventOrderMatchesSetPhaseOrder) {
    Tracker tracker;
    tracker.populate(make_trees());
    tracker.set_phase("root", "repo", RepoPhase::RUNNING, "step1");
    tracker.set_phase("root", "repo", RepoPhase::SUCCEEDED, "step2");

    const auto events = tracker.wait_events();
    ASSERT_EQ(2, events.size());
    EXPECT_EQ("step1", events[0].message);
    EXPECT_EQ("step2", events[1].message);
}

TEST(TrackerTests, WaitEventsReturnsEachEventOnce) {
    Tracker tracker;
    tracker.populate(make_trees());
    tracker.set_phase("root", "repo", RepoPhase::RUNNING, "step1");
    ASSERT_EQ(1, tracker.wait_events().size());
    tracker.set_phase("root", "repo", RepoPhase::SUCCEEDED, "step2");

    const auto events = tracker.wait_events();
    ASSERT_EQ(1, events.size());
    EXPECT_EQ("step2", events[0].message);
}

TEST(TrackerTests, RemovedRepoLeavesTheStateOfWhoeverAppliesTheEvents) {
    Tracker tracker;
    const auto trees = make_trees();
    tracker.populate(trees);
    tracker.set_phase("root", "repo", RepoPhase::SUCCEEDED);
    tracker.remove_repo("root", "repo");

    auto runs = queue_runs(trees);
    ASSERT_EQ(1, runs[0].repos.size());
    for (const auto &event : tracker.wait_events()) {
        apply_event(runs, event);
    }
    EXPECT_TRUE(runs[0].repos.empty());
    EXPECT_TRUE(tracker.snapshot()[0].repos.empty());
}
