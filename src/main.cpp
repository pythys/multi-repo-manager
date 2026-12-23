#include "cli.hpp"
#include "util/cancellation.hpp"
#include "vcs/git_guard.hpp"
#include <exception>
#include <iostream>

int main(int argc, char **argv) {
    const GitGuard git_guard;
    try {
        return parse_cli(argc, argv);
    } catch (const Cancelled &) {
        return CANCELLED_EXIT_CODE;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
