#include "profile_store.hpp"
#include "host_os.hpp"
#include <fstream>
#include <iostream>
#include <sys/stat.h>

using namespace openus;
namespace {
void expect(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}
} // namespace
int main() {
    auto directory = std::filesystem::absolute(".deps/storage-test-" + random_id());
    SecretStore vault(directory.string());
    const std::string first_id = random_id();
    const std::string second_id = random_id();
    const std::string password = "test-password-" + random_id();
    const std::string key = "-----BEGIN OPENSSH PRIVATE KEY-----\nfixture-" + random_id() +
                            "\n-----END OPENSSH PRIVATE KEY-----\n";
    int result = 0;
    try {
        expect(host_os_from_release("ID=debian\n") == "debian", "Debian detection failed");
        expect(host_os_from_release("ID=ubuntu\nID_LIKE=debian\n") == "ubuntu",
               "Ubuntu was mistaken for Debian");
        expect(host_os_from_release("ID=\"arch\"\r\n") == "arch", "Arch detection failed");
        expect(host_os_from_release("ID=linuxmint\nID_LIKE=\"ubuntu debian\"\n") == "ubuntu",
               "Distribution family detection failed");
        expect(host_os_from_release("ID=fedora\nID_LIKE=rhel\n") == "unknown" &&
                   host_os_from_release("") == "unknown" &&
                   host_os_from_release("ID=$(echo ubuntu)\n") == "unknown",
               "Unknown/malformed OS metadata was trusted");
        // Start from the schema used by already installed versions of Openus.
        std::filesystem::create_directories(directory);
        sqlite3 *legacy = nullptr;
        expect(sqlite3_open((directory / "openus.sqlite3").c_str(), &legacy) == SQLITE_OK,
               "Cannot create legacy database");
        const int migration = sqlite3_exec(
            legacy, "CREATE TABLE profiles(id TEXT PRIMARY KEY NOT NULL,name TEXT NOT NULL,"
                    "host TEXT NOT NULL,port INTEGER NOT NULL,username TEXT NOT NULL,"
                    "auth TEXT NOT NULL,has_credentials INTEGER NOT NULL DEFAULT 0);"
                    "PRAGMA user_version=1;", nullptr, nullptr, nullptr);
        sqlite3_close(legacy);
        expect(migration == SQLITE_OK, "Cannot prepare legacy schema");
        {
            sqlite3 *database = nullptr;
            sqlite3_open((directory / "openus.sqlite3").c_str(), &database);
            sqlite3_stmt *insert = nullptr;
            sqlite3_prepare_v2(database,
                "INSERT INTO profiles VALUES(?,'Legacy host','127.0.0.1',22,'test','password',0)",
                -1, &insert, nullptr);
            sqlite3_bind_text(insert, 1, first_id.c_str(), -1, SQLITE_TRANSIENT);
            const int inserted = sqlite3_step(insert);
            sqlite3_finalize(insert);
            sqlite3_close(database);
            expect(inserted == SQLITE_DONE, "Cannot create legacy profile");
        }
        {
            ProfileStore store(directory);
            expect(store.get(first_id).at("name") == "Legacy host" &&
                       store.get(first_id).at("os") == "unknown",
                   "Schema migration lost the existing profile");
            json first = {{"id", first_id},
                          {"name", "Тестовый сервер"},
                          {"host", "127.0.0.1"},
                          {"port", 22},
                          {"username", "test"},
                          {"auth", "password"},
                          {"credentials", {{"password", password}}}};
            auto saved = store.save(first);
            expect(saved.at("os") == "unknown", "New profile OS was not unknown");
            expect(store.update_os(first_id, "127.0.0.1", 22, "ubuntu"), "OS was not saved");
            expect(!store.update_os(first_id, "other-host", 22, "arch") &&
                       !store.update_os(first_id, "127.0.0.1", 23, "arch") &&
                       !store.update_os(first_id, "127.0.0.1", 22, "../../bad"),
                   "Stale or invalid detection modified the profile");
            expect(saved.at("hasCredentials") == true, "Credentials were not marked as saved");
            expect(!saved.contains("credentials") && !saved.contains("password"),
                   "Response leaked a secret");
            expect(store.session_config(first_id).at("password") == password,
                   "Password roundtrip failed");
            saved["name"] = "Переименованный сервер";
            store.save(saved);
            expect(store.get(first_id).at("os") == "ubuntu", "Renaming lost detected OS");
            expect(store.session_config(first_id).at("password") == password,
                   "Editing metadata lost the password");
            store.import_profiles(json::array({first}));
            expect(store.list().size() == 1, "Import duplicated the profile");
            expect(store.get(first_id).at("name") == "Переименованный сервер",
                   "Import overwrote an existing profile");
            store.save({{"id", second_id},
                        {"name", "SSH key"},
                        {"host", "localhost"},
                        {"port", 2222},
                        {"username", "test"},
                        {"auth", "key"},
                        {"credentials", {{"privateKey", key}, {"passphrase", "тест"}}}});
        }
        {
            ProfileStore store(directory);
            expect(store.list().size() == 2, "Profiles did not survive reopening the database");
            expect(store.get(first_id).at("os") == "ubuntu", "Detected OS did not survive restart");
            auto moved = store.get(first_id);
            moved["port"] = 2222;
            expect(store.save(moved).at("os") == "unknown", "Changing target retained old OS");
            expect(store.session_config(first_id).at("password") == password,
                   "Password was kept only in memory");
            expect(store.session_config(second_id).at("privateKey") == key,
                   "Private key was kept only in memory");
            expect(store.session_config(second_id).at("passphrase") == "тест",
                   "Passphrase did not survive reopening");
            auto changed = store.get(first_id);
            changed["auth"] = "key";
            store.save(changed);
            expect(!store.get(first_id).at("hasCredentials").get<bool>(),
                   "Changing auth retained incompatible credentials");
            expect(!vault.get(first_id).has_value(), "Old password remained in the vault");
            bool missing = false;
            try {
                store.session_config(first_id);
            } catch (const CredentialsRequired &) {
                missing = true;
            }
            expect(missing, "Missing credentials did not require authentication");
            for (auto suffix : {"", "-wal"}) {
                std::ifstream input((directory / "openus.sqlite3").string() + suffix,
                                    std::ios::binary);
                std::string bytes((std::istreambuf_iterator<char>(input)), {});
                expect(bytes.find(password) == std::string::npos &&
                           bytes.find(key) == std::string::npos,
                       "A secret was written into SQLite");
            }
            struct stat permissions{};
            stat((directory / "openus.sqlite3").c_str(), &permissions);
            expect((permissions.st_mode & 0077) == 0, "Database permissions are too broad");
            store.remove(first_id);
            expect(!store.update_os(first_id, "127.0.0.1", 2222, "debian"),
                   "Detection resurrected a deleted profile");
            expect(store.list().size() == 1, "Deleting one profile affected another");
            store.remove(second_id);
            expect(store.list().empty() && !vault.get(second_id).has_value(),
                   "Delete did not clean up credentials");
        }
        std::cout << "PASS SQLite persistence, system vault, password/key/passphrase, migration, "
                     "editing, deletion and permissions\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    try {
        vault.remove(first_id);
        vault.remove(second_id);
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    std::filesystem::remove_all(directory);
    return result;
}
