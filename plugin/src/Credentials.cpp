#include "Credentials.hpp"

#if defined(_WIN32)
#include <windows.h>
#include <wincred.h>
#elif defined(__APPLE__)
#include <Security/Security.h>
#else
#include <libsecret/secret.h>
#endif

namespace ral {
namespace {
constexpr char service[] = "wavelogik.RAL";
#if defined(__linux__)
const SecretSchema schema{service, SECRET_SCHEMA_NONE, {{"origin", SECRET_SCHEMA_ATTRIBUTE_STRING}, {nullptr, SECRET_SCHEMA_ATTRIBUTE_STRING}}};
#endif
}

std::string loadToken(const std::string& origin) {
    std::string result;
#if defined(_WIN32)
    const auto key = std::string(service) + "/" + origin;
    PCREDENTIALA item = nullptr;
    if (CredReadA(key.c_str(), CRED_TYPE_GENERIC, 0, &item)) {
        if (item->CredentialBlobSize == 43)
            result.assign(reinterpret_cast<const char*>(item->CredentialBlob), item->CredentialBlobSize);
        CredFree(item);
    }
#elif defined(__APPLE__)
    UInt32 size = 0;
    void* data = nullptr;
    if (SecKeychainFindGenericPassword(nullptr, sizeof(service)-1, service,
            static_cast<UInt32>(origin.size()), origin.data(), &size, &data, nullptr) == errSecSuccess) {
        result.assign(static_cast<const char*>(data), size);
        SecKeychainItemFreeContent(nullptr, data);
    }
#else
    if (auto* data = secret_password_lookup_sync(&schema, nullptr, nullptr, "origin", origin.c_str(), nullptr)) {
        result = data;
        secret_password_free(data);
    }
#endif
    return result;
}

bool saveToken(const std::string& origin, const std::string& token) {
#if defined(_WIN32)
    auto key = std::string(service) + "/" + origin;
    if (token.empty()) return CredDeleteA(key.c_str(), CRED_TYPE_GENERIC, 0) || GetLastError() == ERROR_NOT_FOUND;
    CREDENTIALA item{};
    item.Type = CRED_TYPE_GENERIC;
    item.TargetName = key.data();
    item.Persist = CRED_PERSIST_LOCAL_MACHINE;
    item.CredentialBlobSize = static_cast<DWORD>(token.size());
    item.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char*>(token.data()));
    return CredWriteA(&item, 0);
#elif defined(__APPLE__)
    SecKeychainItemRef item = nullptr;
    const auto length = static_cast<UInt32>(origin.size());
    const auto size = static_cast<UInt32>(token.size());
    auto status = SecKeychainFindGenericPassword(nullptr, sizeof(service)-1, service,
                                                length, origin.data(), nullptr, nullptr, &item);
    if (status == errSecItemNotFound)
        return token.empty() || SecKeychainAddGenericPassword(nullptr, sizeof(service)-1, service,
            length, origin.data(), size, token.data(), nullptr) == errSecSuccess;
    if (status != errSecSuccess) return false;
    status = token.empty() ? SecKeychainItemDelete(item)
                           : SecKeychainItemModifyAttributesAndData(item, nullptr, size, token.data());
    CFRelease(item);
    return status == errSecSuccess;
#else
    if (token.empty())
        return secret_password_clear_sync(&schema, nullptr, nullptr, "origin", origin.c_str(), nullptr);
    return secret_password_store_sync(&schema, SECRET_COLLECTION_DEFAULT, "RAL streaming token",
                                      token.c_str(), nullptr, nullptr, "origin", origin.c_str(), nullptr);
#endif
}
}
