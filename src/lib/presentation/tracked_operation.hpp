#ifndef SRC_LIB_PRESENTATION_TRACKED_OPERATION_HPP_
#define SRC_LIB_PRESENTATION_TRACKED_OPERATION_HPP_

#include "core/tracker.hpp"
#include <memory>

class OutputView;

class TrackedOperation {
  public:
    explicit TrackedOperation(
        const std::vector<Tree> &trees,
        bool quiet = false);
    ~TrackedOperation();

    Tracker &tracker();

    TrackedOperation(const TrackedOperation &) = delete;
    TrackedOperation &operator=(const TrackedOperation &) = delete;

  private:
    Tracker tracker_;
    std::unique_ptr<OutputView> view_;
};

#endif // SRC_LIB_PRESENTATION_TRACKED_OPERATION_HPP_
