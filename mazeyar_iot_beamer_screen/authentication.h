#pragma once
#include <Preferences.h>
#include <esp_system.h>
#include <mbedtls/pkcs5.h>
#include <mbedtls/sha256.h>

// Geen wachtwoorden of sessietokens in platte tekst in NVS.
class Authentication {
  static constexpr size_t SLOT_COUNT = 4;
  static constexpr unsigned ITERATIONS = 20000;
  struct Account { uint32_t version; char username[33]; uint8_t salt[16]; uint8_t hash[32]; };
  struct Sessions { uint8_t hashes[SLOT_COUNT][32]; uint8_t next; };
  Preferences& storage;
  Account account = {};
  Sessions remembered = {};
  Sessions temporary = {};
  bool configured = false;
  bool storageError = false;

  static bool equal(const uint8_t* a, const uint8_t* b, size_t length) {
    uint8_t difference = 0;
    for (size_t i = 0; i < length; ++i) difference |= a[i] ^ b[i];
    return difference == 0;
  }
  static bool empty(const uint8_t* hash) {
    uint8_t zero[32] = {};
    return equal(hash, zero, sizeof(zero));
  }
  static bool passwordHash(const String& password, const uint8_t* salt, uint8_t* output) {
    return mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256,
      reinterpret_cast<const unsigned char*>(password.c_str()), password.length(), salt, 16,
      ITERATIONS, 32, output) == 0;
  }
  static bool tokenHash(const String& token, uint8_t* output) {
    if (token.length() != 64) return false;
    for (size_t i = 0; i < token.length(); ++i)
      if (!((token[i] >= '0' && token[i] <= '9') || (token[i] >= 'a' && token[i] <= 'f'))) return false;
    return mbedtls_sha256(reinterpret_cast<const unsigned char*>(token.c_str()), token.length(), output, 0) == 0;
  }
public:
  explicit Authentication(Preferences& preferences) : storage(preferences) {}
  void load() {
    size_t accountLength = storage.getBytesLength("auth_account");
    configured = accountLength == sizeof(account) &&
      storage.getBytes("auth_account", &account, sizeof(account)) == sizeof(account) &&
      account.version == 1 && account.username[0] && account.username[32] == '\0';
    storageError = accountLength != 0 && !configured;
    if (storage.getBytesLength("auth_sessions") == sizeof(remembered))
      storage.getBytes("auth_sessions", &remembered, sizeof(remembered));
  }
  bool isConfigured() const { return configured; }
  bool hasStorageError() const { return storageError; }
  bool createAccount(const String& username, const String& password) {
    if (configured || storageError || username.length() < 1 || username.length() > 32 || password.length() < 12 || password.length() > 64 ||
        strlen(username.c_str()) != username.length() || strlen(password.c_str()) != password.length()) return false;
    Account next = {};
    next.version = 1;
    username.toCharArray(next.username, sizeof(next.username));
    esp_fill_random(next.salt, sizeof(next.salt));
    if (!passwordHash(password, next.salt, next.hash)) return false;
    if (storage.putBytes("auth_account", &next, sizeof(next)) != sizeof(next)) return false;
    account = next;
    configured = true;
    return true;
  }
  bool verify(const String& username, const String& password) const {
    if (!configured || password.length() > 64) return false;
    uint8_t hash[32];
    if (!passwordHash(password, account.salt, hash)) return false;
    return equal(hash, account.hash, sizeof(hash)) && username == account.username;
  }
  // Een token wordt pas uitgegeven nadat de bijbehorende hash succesvol is opgeslagen.
  bool createSession(bool remember, String& token) {
    Sessions& sessions = remember ? remembered : temporary;
    size_t index = 0;
    while (index < SLOT_COUNT && !empty(sessions.hashes[index])) ++index;
    if (index == SLOT_COUNT) index = sessions.next % SLOT_COUNT;
    uint8_t bytes[32], hash[32];
    esp_fill_random(bytes, sizeof(bytes));
    const char digits[] = "0123456789abcdef";
    token = "";
    for (uint8_t value : bytes) { token += digits[value >> 4]; token += digits[value & 15]; }
    if (!tokenHash(token, hash)) return false;
    Sessions next = sessions;
    memcpy(next.hashes[index], hash, sizeof(hash));
    next.next = (index + 1) % SLOT_COUNT;
    if (remember && storage.putBytes("auth_sessions", &next, sizeof(next)) != sizeof(next)) return false;
    sessions = next;
    return true;
  }
  bool authorized(const String& token) const {
    uint8_t hash[32];
    if (!configured || !tokenHash(token, hash)) return false;
    for (size_t i = 0; i < SLOT_COUNT; ++i)
      if ((!empty(remembered.hashes[i]) && equal(hash, remembered.hashes[i], 32)) ||
          (!empty(temporary.hashes[i]) && equal(hash, temporary.hashes[i], 32))) return true;
    return false;
  }
  bool revoke(const String& token) {
    uint8_t hash[32];
    if (!tokenHash(token, hash)) return false;
    for (size_t i = 0; i < SLOT_COUNT; ++i) {
      if (equal(hash, remembered.hashes[i], 32)) {
        Sessions next = remembered;
        memset(next.hashes[i], 0, 32);
        if (storage.putBytes("auth_sessions", &next, sizeof(next)) != sizeof(next)) return false;
        remembered = next;
        return true;
      }
      if (equal(hash, temporary.hashes[i], 32)) {
        memset(temporary.hashes[i], 0, 32);
        return true;
      }
    }
    return false;
  }
};
