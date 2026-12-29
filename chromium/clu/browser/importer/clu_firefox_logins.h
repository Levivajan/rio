// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_IMPORTER_CLU_FIREFOX_LOGINS_H_
#define CLU_BROWSER_IMPORTER_CLU_FIREFOX_LOGINS_H_

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "clu/browser/importer/clu_arc_secrets.h"

// Saved passwords of a Firefox profile: logins.json, whose user names and passwords are sealed with a key in key4.db.
// That key is itself sealed with the profile's primary password, which is empty unless the user set one. With one set
// nothing here opens it: the passwords then come over from the CSV file that browser exports. Reads a copy of the
// database and never writes to the profile, never logs a value. Blocking.
namespace clu {

struct FirefoxLogins {
  std::vector<SidebarLogin> logins;
  // The user set a primary password, so none came.
  bool locked = false;
};

// Whether the profile has saved passwords; reads nothing.
bool HasFirefoxLogins(const base::FilePath& profile);

FirefoxLogins ReadFirefoxLogins(const base::FilePath& profile,
                                const base::FilePath& temp_root,
                                SidebarSecretsSkips* skips);

// A key's bytes by the id a sealed value names. Wiped when it goes.
class FirefoxKeys {
 public:
  FirefoxKeys();
  FirefoxKeys(const FirefoxKeys&) = delete;
  FirefoxKeys& operator=(const FirefoxKeys&) = delete;
  FirefoxKeys(FirefoxKeys&&);
  FirefoxKeys& operator=(FirefoxKeys&&);
  ~FirefoxKeys();

  void Add(std::string id, std::string key);
  const std::string* Find(std::string_view id) const;
  bool empty() const { return keys_.empty(); }

 private:
  std::map<std::string, std::string, std::less<>> keys_;
};

// A value sealed by a password (the check value and the keys of key4.db): PBES2 with PBKDF2-HMAC-SHA256 and
// AES-256-CBC, or the older PBE of SHA-1 and 3DES. The primary password is taken as empty. nullopt when it is
// neither, or doesn't open.
std::optional<std::string> OpenFirefoxPbe(base::span<const uint8_t> der, base::span<const uint8_t> global_salt);
// A user name or password of logins.json: the key's id, then 3DES-CBC or AES-256-CBC.
std::optional<std::string> OpenFirefoxValue(base::span<const uint8_t> der, const FirefoxKeys& keys);
std::vector<SidebarLogin> ParseFirefoxLogins(std::string_view json, const FirefoxKeys& keys, SidebarSecretsSkips* skips);

}  // namespace clu

#endif  // CLU_BROWSER_IMPORTER_CLU_FIREFOX_LOGINS_H_
