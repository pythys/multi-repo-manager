#include "test_utils.hpp"
#include "vcs/ssh_credentials.hpp"
#include <filesystem>
#include <git2.h>
#include <git2/sys/credential.h>
#include <gtest/gtest.h>
#include <string>
#include <system_error>
#include <vector>

namespace {
namespace fs = std::filesystem;
using test_utils::contains;
using test_utils::TempDir;
using test_utils::write_file;

using Paths = std::vector<fs::path>;
using SshKey = git_credential_ssh_key;

constexpr const char *PUBLIC_KEY =
    "ssh-ed25519 "
    "AAAAC3NzaC1lZDI1NTE5AAAAIOMqqnkVzrm0SdG6UOoqKLsabgH5C9okWi0dh2l9GKJl "
    "someone@host\n";

void write_key(const fs::path &path) {
    write_file(path, "private");
    write_file(path.string() + ".pub", PUBLIC_KEY);
}

struct Offer {
    std::string username;
    std::string private_key;
    std::string public_key;

    bool operator==(const Offer &) const = default;
};

std::vector<Offer> offers_until_refused(SshCredentials &credentials) {
    const auto text = [](const char *value) {
        return std::string(value == nullptr ? "" : value);
    };
    std::vector<Offer> offers;
    git_credential *credential = nullptr;
    while (credentials.offer_next(&credential, "git") == 0) {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        const auto *key = reinterpret_cast<const SshKey *>(credential);
        offers.push_back({
            .username = text(key->username),
            .private_key = text(key->privatekey),
            .public_key = text(key->publickey),
        });
        git_credential_free(credential);
    }
    return offers;
}
} // namespace

TEST(SshKeyTests, KeysWithAPublicHalfAreFoundInFilenameOrder) {
    const TempDir ssh;
    write_key(ssh.path() / "work");
    write_key(ssh.path() / "id_rsa");
    write_key(ssh.path() / "id_ed25519");
    EXPECT_EQ(
        (Paths{
            ssh.path() / "id_ed25519",
            ssh.path() / "id_rsa",
            ssh.path() / "work",
        }),
        find_ssh_keys(ssh.path()));
}

TEST(SshKeyTests, FilesWithoutBothHalvesAreLeftOut) {
    const TempDir ssh;
    write_file(ssh.path() / "config", "Host *\n");
    write_file(ssh.path() / "known_hosts", "host key\n");
    write_file(ssh.path() / "private_only", "private");
    write_file(ssh.path() / "public_only.pub", PUBLIC_KEY);
    fs::create_directory(ssh.path() / "directory");
    write_file(ssh.path() / "directory.pub", PUBLIC_KEY);
    write_key(ssh.path() / "id_rsa");
    EXPECT_EQ(Paths{ssh.path() / "id_rsa"}, find_ssh_keys(ssh.path()));
}

TEST(SshKeyTests, AKeyWhosePublicHalfCannotBeReadIsLeftOut) {
    const TempDir ssh;
    const std::vector<std::string> malformed = {
        "",
        "\n",
        "junk\n",
        "ssh-ed25519\n",
        "ssh-ed25519 \n",
        "ssh-ed25519 AAAAC\n",
        "ssh-ed25519 not*base64! someone@host\n",
        "---- BEGIN SSH2 PUBLIC KEY ----\n",
        std::string("\n") + PUBLIC_KEY,
    };
    for (const auto &content : malformed) {
        write_key(ssh.path() / "id");
        write_file(ssh.path() / "id.pub", content);
        EXPECT_EQ(Paths{}, find_ssh_keys(ssh.path())) << content;
    }
    const std::string key(PUBLIC_KEY);
    for (const auto &content : {
             key,
             key.substr(0, key.rfind(' ')),
             key.substr(0, key.rfind(' ')) + "\r\n",
         }) {
        write_file(ssh.path() / "id.pub", content);
        EXPECT_EQ(Paths{ssh.path() / "id"}, find_ssh_keys(ssh.path()))
            << content;
    }
}

TEST(SshKeyTests, ALinkedKeyIsFoundAndABrokenLinkIsNot) {
    const TempDir ssh;
    const TempDir elsewhere;
    write_key(elsewhere.path() / "key");
    std::error_code ec;
    fs::create_symlink(elsewhere.path() / "key", ssh.path() / "linked", ec);
    if (ec) {
        GTEST_SKIP() << "cannot create symbolic links";
    }
    write_file(ssh.path() / "linked.pub", PUBLIC_KEY);
    fs::create_symlink(elsewhere.path() / "gone", ssh.path() / "broken");
    write_file(ssh.path() / "broken.pub", PUBLIC_KEY);
    EXPECT_EQ(Paths{ssh.path() / "linked"}, find_ssh_keys(ssh.path()));
}

TEST(SshKeyTests, AMissingDirectoryHoldsNoKeys) {
    const TempDir home;
    EXPECT_TRUE(find_ssh_keys(home.path() / ".ssh").empty());
}

TEST(SshCredentialsTests, TheAgentIsOfferedOnceThenEachKeyInOrder) {
    SshCredentials credentials({"/keys/a", "/keys/b"});
    const std::vector<Offer> expected = {
        {.username = "git", .private_key = "", .public_key = ""},
        {
            .username = "git",
            .private_key = "/keys/a",
            .public_key = "/keys/a.pub",
        },
        {
            .username = "git",
            .private_key = "/keys/b",
            .public_key = "/keys/b.pub",
        },
    };
    EXPECT_TRUE(expected == offers_until_refused(credentials));
}

TEST(SshCredentialsTests, RunningOutOfKeysIsAnAuthenticationError) {
    SshCredentials credentials({"/keys/a"});
    offers_until_refused(credentials);
    git_credential *credential = nullptr;
    EXPECT_EQ(GIT_EAUTH, credentials.offer_next(&credential, "git"));
    EXPECT_EQ(nullptr, credential);
    const std::string message = git_error_last()->message;
    EXPECT_TRUE(contains(message, "SSH authentication failed")) << message;
    EXPECT_TRUE(contains(message, "ssh-agent")) << message;
    EXPECT_TRUE(contains(message, "/keys/a")) << message;
}
