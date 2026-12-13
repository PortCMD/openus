#include "secrets.hpp"
#include <algorithm>

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#else
#include <libsecret/secret.h>
#endif

namespace openus {
namespace {
#ifdef __APPLE__
template <typename T> class CFHandle {
  public:
    explicit CFHandle(T value) : value_(value) {}
    ~CFHandle() {
        if (value_)
            CFRelease(value_);
    }
    CFHandle(const CFHandle &) = delete;
    CFHandle &operator=(const CFHandle &) = delete;
    T get() const {
        return value_;
    }

  private:
    T value_;
};

CFStringRef cf_string(const std::string &value) {
    return CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8 *>(value.data()),
                                   value.size(), kCFStringEncodingUTF8, false);
}

CFMutableDictionaryRef keychain_query(const std::string &workspace, const std::string &id) {
    auto query = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks,
                                           &kCFTypeDictionaryValueCallBacks);
    CFHandle<CFStringRef> account(cf_string(workspace + ":" + id));
    CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(query, kSecAttrService, CFSTR("com.openus.credentials"));
    CFDictionarySetValue(query, kSecAttrAccount, account.get());
    return query;
}

void check_keychain(OSStatus status) {
    if (status != errSecSuccess) {
        throw SecretStoreError(
            "Не удалось открыть связку ключей macOS. Разблокируйте её и повторите действие");
    }
}
#else
const SecretSchema schema = [] {
    SecretSchema value{};
    value.name = "com.openus.credentials";
    value.flags = SECRET_SCHEMA_NONE;
    value.attributes[0] = {"workspace", SECRET_SCHEMA_ATTRIBUTE_STRING};
    value.attributes[1] = {"profile", SECRET_SCHEMA_ATTRIBUTE_STRING};
    return value;
}();

void check_secret_service(GError *error) {
    if (!error)
        return;
    g_error_free(error);
    throw SecretStoreError("Не удалось открыть хранилище паролей. Разблокируйте системную связку "
                           "ключей и повторите действие");
}
#endif
} // namespace

std::optional<json> SecretStore::get(const std::string &profile_id) const {
    std::string encoded;
#ifdef __APPLE__
    CFHandle<CFMutableDictionaryRef> query(keychain_query(workspace_, profile_id));
    CFDictionarySetValue(query.get(), kSecReturnData, kCFBooleanTrue);
    CFDictionarySetValue(query.get(), kSecMatchLimit, kSecMatchLimitOne);
    CFTypeRef result = nullptr;
    OSStatus status = SecItemCopyMatching(query.get(), &result);
    CFHandle<CFTypeRef> result_guard(result);
    if (status == errSecItemNotFound)
        return std::nullopt;
    check_keychain(status);
    if (!result || CFGetTypeID(result) != CFDataGetTypeID()) {
        throw SecretStoreError("Повреждённая запись в связке ключей");
    }
    auto data = static_cast<CFDataRef>(result);
    encoded.assign(reinterpret_cast<const char *>(CFDataGetBytePtr(data)), CFDataGetLength(data));
#else
    GError *error = nullptr;
    char *value =
        secret_password_lookup_sync(&schema, nullptr, &error, "workspace", workspace_.c_str(),
                                    "profile", profile_id.c_str(), nullptr);
    check_secret_service(error);
    if (!value)
        return std::nullopt;
    encoded = value;
    secret_password_free(value);
#endif
    auto result_json = json::parse(encoded, nullptr, false);
    std::fill(encoded.begin(), encoded.end(), '\0');
    if (!result_json.is_object())
        throw SecretStoreError("Не удалось прочитать сохранённые данные входа");
    return result_json;
}

void SecretStore::put(const std::string &profile_id, const json &credentials) const {
    auto encoded = credentials.dump();
#ifdef __APPLE__
    CFHandle<CFMutableDictionaryRef> query(keychain_query(workspace_, profile_id));
    CFHandle<CFDataRef> data(
        CFDataCreate(nullptr, reinterpret_cast<const UInt8 *>(encoded.data()), encoded.size()));
    CFHandle<CFMutableDictionaryRef> update(CFDictionaryCreateMutable(
        nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
    CFDictionarySetValue(update.get(), kSecValueData, data.get());
    OSStatus status = SecItemUpdate(query.get(), update.get());
    if (status == errSecItemNotFound) {
        CFDictionarySetValue(query.get(), kSecValueData, data.get());
        CFDictionarySetValue(query.get(), kSecAttrLabel, CFSTR("Openus"));
        status = SecItemAdd(query.get(), nullptr);
    }
    std::fill(encoded.begin(), encoded.end(), '\0');
    check_keychain(status);
#else
    GError *error = nullptr;
    bool saved = secret_password_store_sync(
        &schema, SECRET_COLLECTION_DEFAULT, "Openus", encoded.c_str(), nullptr, &error, "workspace",
        workspace_.c_str(), "profile", profile_id.c_str(), nullptr);
    std::fill(encoded.begin(), encoded.end(), '\0');
    check_secret_service(error);
    if (!saved)
        throw SecretStoreError("Не удалось сохранить данные входа в системном хранилище");
#endif
}

void SecretStore::remove(const std::string &profile_id) const {
#ifdef __APPLE__
    CFHandle<CFMutableDictionaryRef> query(keychain_query(workspace_, profile_id));
    auto status = SecItemDelete(query.get());
    if (status != errSecItemNotFound)
        check_keychain(status);
#else
    GError *error = nullptr;
    secret_password_clear_sync(&schema, nullptr, &error, "workspace", workspace_.c_str(), "profile",
                               profile_id.c_str(), nullptr);
    check_secret_service(error);
#endif
}
} // namespace openus
