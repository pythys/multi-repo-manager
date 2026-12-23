#include "presentation/output_view.hpp"
#include "core/run_state.hpp"
#include "presentation/line_list.hpp"
#include "presentation/report.hpp"
#include "util/cancellation.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <ftxui/component/component.hpp>
#include <ftxui/component/loop.hpp>
#include <ftxui/component/screen_interactive.hpp>
#include <ftxui/dom/elements.hpp>
#include <functional>
#include <iostream>
#include <iterator>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

constexpr std::size_t SCROLL_SINGLE_STEP = 1;
constexpr std::size_t SCROLL_WHEEL_STEP = 3;
constexpr std::chrono::milliseconds INPUT_DRAIN_TIMEOUT{500};
constexpr std::string_view DISABLE_MOUSE_TRACKING = "\x1b[?1000l"
                                                    "\x1b[?1002l"
                                                    "\x1b[?1003l"
                                                    "\x1b[?1006l"
                                                    "\x1b[?1015l";
constexpr std::string_view REQUEST_TERMINAL_STATUS = "\x1b[5n";
constexpr const char *TERMINAL_STATUS_REPLY = "\x1b[0n";

void print_finished_repos(Tracker &tracker) {
    while (true) {
        const auto events = tracker.wait_events();
        if (events.empty()) {
            return;
        }
        for (const auto &event : events) {
            if (event.finished) {
                std::cerr << format_plain(build_run_heading(
                                 event.phase,
                                 event.root,
                                 event.repo)) +
                                 "\n";
            }
        }
    }
}

void print_progress(const Tracker &tracker, OutputMode mode) {
    const auto runs = tracker.snapshot();
    print_report(build_progress_report(runs, mode), mode);
}

void reset_terminal_state() {
    std::cout << "\x1b[0 q" << DISABLE_MOUSE_TRACKING << std::flush;
}

class TextView final : public OutputView {
  public:
    TextView(Tracker &tracker, OutputStyle style)
        : tracker_(tracker), style_(style) {}

    ~TextView() override {
        finish_progress();
    }

    void start() override {
        if (!cancel_requested()) {
            notice_.emplace();
        }
        if (style_ == OutputStyle::FULL && !progress_thread_.joinable()) {
            progress_thread_ =
                std::thread([this] { print_finished_repos(tracker_); });
        }
    }

    void stop() override {
        if (stopped_.exchange(true)) {
            return;
        }
        finish_progress();
        notice_.reset();
        if (style_ == OutputStyle::QUIET) {
            print_quiet_progress(tracker_.snapshot());
            return;
        }
        print_progress(tracker_, OutputMode::TEXT);
    }

  private:
    void finish_progress() {
        if (progress_thread_.joinable()) {
            tracker_.close();
            progress_thread_.join();
        }
    }

    Tracker &tracker_;
    OutputStyle style_;
    std::thread progress_thread_;
    std::optional<CancelNotice> notice_;
    std::atomic<bool> stopped_ = false;
};

class TuiView final : public OutputView {
  public:
    explicit TuiView(Tracker &tracker) : tracker_(tracker) {}

    ~TuiView() override {
        stop();
    }

    void start() override {
        if (started_.exchange(true)) {
            return;
        }
        runs_ = queue_runs(tracker_.trees());
        cancel_listener_.emplace([this](CancelLevel level) {
            if (level == CancelLevel::GRACEFUL) {
                leave_screen();
            }
        });
        ui_thread_ = std::thread([this] { run_ui_loop(); });
        event_thread_ = std::thread([this] { process_tracker_events(); });
    }

    void stop() override {
        if (!started_.exchange(false)) {
            return;
        }
        tracker_.close();

        if (event_thread_.joinable()) {
            event_thread_.join();
        }

        leave_screen();

        if (ui_thread_.joinable()) {
            ui_thread_.join();
        }
        cancel_listener_.reset();
        print_progress(tracker_, OutputMode::TUI);
    }

  private:
    void leave_screen() {
        std::scoped_lock<std::mutex> lock(screen_mutex_);
        stop_requested_ = true;
        if (exit_loop_) {
            exit_loop_();
        }
    }

    bool stop_requested() {
        std::scoped_lock<std::mutex> lock(screen_mutex_);
        return stop_requested_;
    }

    void scroll_up(std::size_t lines) {
        if (selected_line_ > lines) {
            selected_line_ -= lines;
            return;
        }
        selected_line_ = 0;
    }

    void scroll_down(std::size_t lines) {
        if (line_count_ == 0) {
            selected_line_ = 0;
            return;
        }
        const std::size_t max_line = line_count_ - 1;
        if (lines > max_line - selected_line_) {
            selected_line_ = max_line;
            return;
        }
        selected_line_ += lines;
    }

    bool handle_input_event(ftxui::Event event) {
        if (event == ftxui::Event::ArrowUp) {
            scroll_up(SCROLL_SINGLE_STEP);
            return true;
        }
        if (event == ftxui::Event::ArrowDown) {
            scroll_down(SCROLL_SINGLE_STEP);
            return true;
        }
        if (event.is_mouse()) {
            const auto button = event.mouse().button;
            if (button == ftxui::Mouse::WheelUp) {
                scroll_up(SCROLL_WHEEL_STEP);
                return true;
            }
            if (button == ftxui::Mouse::WheelDown) {
                scroll_down(SCROLL_WHEEL_STEP);
                return true;
            }
        }
        return false;
    }

    void apply_pending_events() {
        std::vector<TrackerEvent> events;
        {
            std::scoped_lock<std::mutex> lock(pending_mutex_);
            events.swap(pending_events_);
        }
        for (auto &event : events) {
            apply_event(runs_, std::move(event));
        }
    }

    ftxui::Element render_ui() {
        apply_pending_events();
        auto lines = build_progress_report(runs_, OutputMode::TUI);
        line_count_ = lines.count;
        selected_line_ = std::min(selected_line_, line_count_ - 1);
        return scroll_lines(std::move(lines), selected_line_);
    }

    void process_tracker_events() {
        while (true) {
            auto events = tracker_.wait_events();
            if (events.empty()) {
                return;
            }
            {
                std::scoped_lock<std::mutex> lock(pending_mutex_);
                std::ranges::move(events, std::back_inserter(pending_events_));
            }
            std::scoped_lock<std::mutex> lock(screen_mutex_);
            if (post_refresh_) {
                post_refresh_();
            }
        }
    }

    void attach_screen(ftxui::ScreenInteractive &screen) {
        std::scoped_lock<std::mutex> lock(screen_mutex_);
        exit_loop_ = [this, &screen] {
            screen.Post([this] { begin_input_drain(); });
        };
        post_refresh_ = [&screen] { screen.PostEvent(ftxui::Event::Custom); };
        if (stop_requested_) {
            exit_loop_();
        }
    }

    void detach_screen() {
        std::scoped_lock<std::mutex> lock(screen_mutex_);
        post_refresh_ = {};
        exit_loop_ = {};
    }

    void begin_input_drain() {
        if (drain_deadline_) {
            return;
        }
        drain_deadline_ =
            std::chrono::steady_clock::now() + INPUT_DRAIN_TIMEOUT;
        std::cout << DISABLE_MOUSE_TRACKING << REQUEST_TERMINAL_STATUS
                  << std::flush;
    }

    [[nodiscard]] bool input_drain_expired() const {
        return drain_deadline_ &&
               std::chrono::steady_clock::now() >= *drain_deadline_;
    }

    void run_ui_loop() {
        auto screen = ftxui::ScreenInteractive::Fullscreen();
        screen.ForceHandleCtrlC(false);
        bool forced = false;

        auto renderer = ftxui::Renderer([this] { return render_ui(); });
        auto component = ftxui::CatchEvent(renderer, [&](ftxui::Event event) {
            if (event == ftxui::Event::CtrlC) {
                if (cancel_requested()) {
                    forced = true;
                    screen.Exit();
                } else {
                    request_cancel();
                }
                return true;
            }
            if (drain_deadline_ &&
                event == ftxui::Event::Special(TERMINAL_STATUS_REPLY)) {
                screen.Exit();
                return true;
            }
            return handle_input_event(std::move(event));
        });

        {
            ftxui::Loop loop(&screen, component);
            attach_screen(screen);
            while (!loop.HasQuitted()) {
                loop.RunOnceBlocking();
                if (input_drain_expired()) {
                    screen.Exit();
                }
            }
            detach_screen();
        }
        reset_terminal_state();

        if (forced || !stop_requested()) {
            request_cancel();
        }
        if (cancel_requested()) {
            announce_cancel();
        }
    }

    Tracker &tracker_;
    std::atomic<bool> started_ = false;
    std::thread ui_thread_;
    std::thread event_thread_;
    std::vector<TreeRun> runs_;
    std::mutex pending_mutex_;
    std::vector<TrackerEvent> pending_events_;
    std::mutex screen_mutex_;
    std::function<void()> post_refresh_;
    std::function<void()> exit_loop_;
    bool stop_requested_ = false;
    std::optional<CancelListener> cancel_listener_;
    std::optional<std::chrono::steady_clock::time_point> drain_deadline_;
    std::size_t selected_line_ = 0;
    std::size_t line_count_ = 0;
};

} // namespace

std::unique_ptr<OutputView>
create_output_view(OutputMode mode, Tracker &tracker, OutputStyle style) {
    if (style == OutputStyle::QUIET) {
        return std::make_unique<TextView>(tracker, style);
    }
    if (mode == OutputMode::TUI) {
        return std::make_unique<TuiView>(tracker);
    }
    return std::make_unique<TextView>(tracker, style);
}
