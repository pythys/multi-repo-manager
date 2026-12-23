#include "test_utils.hpp"
#include "vcs/git_guard.hpp"
#include <algorithm>
#include <csignal>
#include <cstddef>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
namespace fs = std::filesystem;
using test_utils::cli_error;
using test_utils::contains;
using test_utils::read_file;
using test_utils::read_scenario;

const GitGuard git_guard;
const std::string CONFIG = "configs/local_repo.yml";

class FileSizeLimit {
  public:
    explicit FileSizeLimit(rlim_t size) {
        EXPECT_EQ(0, getrlimit(RLIMIT_FSIZE, &previous_));
        const rlimit limit{.rlim_cur = size, .rlim_max = previous_.rlim_max};
        EXPECT_EQ(0, setrlimit(RLIMIT_FSIZE, &limit));
    }

    ~FileSizeLimit() {
        setrlimit(RLIMIT_FSIZE, &previous_);
        (void)std::signal(SIGXFSZ, handler_);
    }

    FileSizeLimit(const FileSizeLimit &) = delete;
    FileSizeLimit &operator=(const FileSizeLimit &) = delete;

  private:
    void (*handler_)(int) = std::signal(SIGXFSZ, SIG_IGN);
    rlimit previous_{};
};

class SaveTests : public testing::Test {
  protected:
    void SetUp() override {
        test_utils::create_repo("work/api");
        test_utils::create_repo("work/app");
        test_utils::install_scenario("config", "local_repo.yml", "configs");
    }

    static std::string save(const std::string &config) {
        return cli_error({"mrm", "find", "work", "--save", config});
    }

    static bool holds_only(const fs::path &directory, const std::string &name) {
        const fs::directory_iterator entries(directory);
        return std::all_of(
            begin(entries),
            end(entries),
            [&](const fs::directory_entry &entry) {
                return entry.path().filename() == name;
            });
    }

  private:
    test_utils::ScopedTempCwd scratch_{"mrm-save"};
};
} // namespace

TEST_F(SaveTests, AWriteThatFailsLeavesTheOldFileAndNothingElse) {
    constexpr rlim_t LESS_THAN_THE_CONFIG = 80;
    {
        const FileSizeLimit limit(LESS_THAN_THE_CONFIG);
        EXPECT_TRUE(contains(save(CONFIG), CONFIG));
        EXPECT_NE("", save("configs/new.yml"));
    }
    EXPECT_EQ(read_scenario("config", "local_repo.yml"), read_file(CONFIG));
    EXPECT_TRUE(holds_only("configs", "local_repo.yml"));

    EXPECT_EQ("", save(CONFIG));
    EXPECT_TRUE(contains(read_file(CONFIG), "name: app\n"));
    EXPECT_TRUE(holds_only("configs", "local_repo.yml"));
}

TEST_F(SaveTests, PermissionsOfTheOldFileAreKept) {
    const fs::perms perms = fs::perms::owner_read | fs::perms::owner_write;
    fs::permissions(CONFIG, perms);
    EXPECT_EQ("", save(CONFIG));
    EXPECT_EQ(perms, fs::status(CONFIG).permissions());
    EXPECT_TRUE(contains(read_file(CONFIG), "name: app\n"));
}

TEST_F(SaveTests, ALinkedFileIsWrittenThroughItsLinks) {
    fs::create_directory("links");
    fs::create_symlink("../configs/local_repo.yml", "links/first.yml");
    fs::create_symlink("links/first.yml", "mrm.yml");
    fs::create_symlink("configs/new.yml", "dangling.yml");
    for (const std::string link : {"mrm.yml", "dangling.yml"}) {
        EXPECT_EQ("", save(link));
        EXPECT_TRUE(fs::is_symlink(link));
        EXPECT_TRUE(contains(read_file(link), "name: app\n"));
    }
    EXPECT_TRUE(fs::is_symlink("links/first.yml"));
    EXPECT_FALSE(fs::is_symlink(CONFIG));
}

TEST_F(SaveTests, AFileThatMayNotBeWrittenIsNotReplaced) {
    const fs::perms original = fs::status(CONFIG).permissions();
    fs::permissions(CONFIG, fs::perms::owner_read);
    if (std::ofstream(CONFIG, std::ios::app).is_open()) {
        GTEST_SKIP() << "permissions are not enforced";
    }
    EXPECT_TRUE(contains(save(CONFIG), CONFIG));
    EXPECT_EQ(read_scenario("config", "local_repo.yml"), read_file(CONFIG));
    fs::permissions(CONFIG, original);
}

TEST_F(SaveTests, AFileThatIsNotRegularIsWrittenInPlace) {
    constexpr mode_t OWNER_ONLY = 0600;
    constexpr std::size_t SIZE = 4096;
    ASSERT_EQ(0, mkfifo("pipe", OWNER_ONLY));
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
    const int reader = open("pipe", O_RDONLY | O_NONBLOCK);
    ASSERT_LE(0, reader);

    EXPECT_EQ("", save("pipe"));

    std::string text(SIZE, '\0');
    EXPECT_LT(0, read(reader, text.data(), text.size()));
    close(reader);
    EXPECT_TRUE(contains(text, "name: app\n"));
    EXPECT_TRUE(fs::is_fifo("pipe"));
}
