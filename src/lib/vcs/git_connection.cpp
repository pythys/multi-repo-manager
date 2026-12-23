#include "vcs/git_connection.hpp"
#include "util/cancellation.hpp"
#include "util/runtime.hpp"
#include "vcs/git_resource.hpp"
#include "vcs/ssh_credentials.hpp"
#include <cstddef>
#include <filesystem>
#include <git2.h>
#include <git2/sys/errors.h>
#include <string>
#include <vector>

namespace {

int stop_if_cancelled(void *payload) {
    if (!cancel_requested()) {
        return 0;
    }
    static_cast<Connection *>(payload)->cancelled = true;
    git_error_set_str(GIT_ERROR_NET, "Cancelled");
    return GIT_EUSER;
}

int credential_callback(
    git_credential **out,
    const char *url,
    const char *username_from_url,
    unsigned int allowed_types,
    void *payload) {
    (void)url;
    if ((allowed_types & GIT_CREDENTIAL_SSH_KEY) == 0) {
        return GIT_PASSTHROUGH;
    }
    if (const int stopped = stop_if_cancelled(payload)) {
        return stopped;
    }
    return static_cast<Connection *>(payload)->credentials.offer_next(
        out,
        username_from_url);
}

int rejected_push_callback(
    const char *ref_name,
    const char *rejection,
    void *payload) {
    (void)ref_name;
    (void)payload;
    if (rejection == nullptr) {
        return 0;
    }
    git_error_set_str(GIT_ERROR_NET, rejection);
    return GIT_EUSER;
}

int push_progress_callback(
    unsigned int written,
    unsigned int total,
    size_t bytes,
    void *payload) {
    (void)bytes;
    return written < total ? stop_if_cancelled(payload) : 0;
}

git_remote_callbacks remote_callbacks(Connection *connection) {
    git_remote_callbacks callbacks;
    git_remote_init_callbacks(&callbacks, GIT_REMOTE_CALLBACKS_VERSION);
    callbacks.credentials = credential_callback;
    callbacks.remote_ready = [](git_remote *, int, void *payload) {
        return stop_if_cancelled(payload);
    };
    callbacks.payload = connection;
    return callbacks;
}

} // namespace

std::vector<std::filesystem::path> home_ssh_keys() {
    const auto home = get_home_directory();
    return home ? find_ssh_keys(*home / ".ssh")
                : std::vector<std::filesystem::path>{};
}

void check_connection(
    int error_code,
    const Connection &connection,
    const std::string &message) {
    if (error_code != 0 && connection.cancelled) {
        throw Cancelled();
    }
    check_error(error_code, message);
}

git_remote_callbacks fetch_callbacks(Connection *connection) {
    git_remote_callbacks callbacks = remote_callbacks(connection);
    callbacks.sideband_progress = [](const char *, int, void *payload) {
        return stop_if_cancelled(payload);
    };
    callbacks.transfer_progress = [](const git_indexer_progress *,
                                     void *payload) {
        return stop_if_cancelled(payload);
    };
    return callbacks;
}

git_remote_callbacks push_callbacks(Connection *connection) {
    git_remote_callbacks callbacks = remote_callbacks(connection);
    callbacks.push_update_reference = rejected_push_callback;
    callbacks.push_negotiation =
        [](const git_push_update **, size_t, void *payload) {
            return stop_if_cancelled(payload);
        };
    callbacks.pack_progress =
        [](int, unsigned int, unsigned int, void *payload) {
            return stop_if_cancelled(payload);
        };
    callbacks.push_transfer_progress = push_progress_callback;
    return callbacks;
}
