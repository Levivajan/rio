// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_firefox_logins.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "base/base64.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/strings/strcat.h"
#include "sql/database.h"
#include "sql/statement.h"
#include "sql/test/test_helpers.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

// Sealed by a separate Python script from the formats' definitions, not by the code under test: the salt is the bytes
// 0 to 19, the key the bytes 200 to 231, its id kKeyId.
constexpr char kCheckPbes2[] =
    "MIGBMG0GCSqGSIb3DQEFDTBgMEEGCSqGSIb3DQEFDDA0BCBkZWZnaGlqa2xtbm9wcXJzdHV2d3h5ent8fX5/gIGCgwIBAQIB"
    "IDAKBggqhkiG9w0CCTAbBglghkgBZQMEASoEDgECAwQFBgcICQoLDA0OBBB1Rd8Y6FsCLRoJfB2RRoiu";
constexpr char kCheckSha1[] =
    "MDwwKAYLKoZIhvcNAQwFAQMwGQQUMjM0NTY3ODk6Ozw9Pj9AQUJDREUCAQEEEAbBBUZCPqpLwyrII7CXuJA=";
constexpr char kCheckLocked[] =
    "MIGBMG0GCSqGSIb3DQEFDTBgMEEGCSqGSIb3DQEFDDA0BCBkZWZnaGlqa2xtbm9wcXJzdHV2d3h5ent8fX5/gIGCgwIBAQIB"
    "IDAKBggqhkiG9w0CCTAbBglghkgBZQMEASoEDgECAwQFBgcICQoLDA0OBBBiSZIed3CybF9svHrMV2sa";
constexpr char kSealedKey[] =
    "MIGhMG0GCSqGSIb3DQEFDTBgMEEGCSqGSIb3DQEFDDA0BCBkZWZnaGlqa2xtbm9wcXJzdHV2d3h5ent8fX5/gIGCgwIBAQIB"
    "IDAKBggqhkiG9w0CCTAbBglghkgBZQMEASoEDgECAwQFBgcICQoLDA0OBDAZ0C+UeDR0o1Til3yJ5D026TqMzd720e39e7eC"
    "k1qJkZqOtUGdjw4AFyAarns15NA=";
constexpr char kUserAes[] =
    "MEMEEPgAAAAAAAAAAAAAAAAAAAEwHQYJYIZIAWUDBAEqBBAAAQIDBAUGBwgJCgsMDQ4PBBD6Yc9iHb2iQYP8RHeXIkXD";
constexpr char kPasswordAes[] =
    "MEMEEPgAAAAAAAAAAAAAAAAAAAEwHQYJYIZIAWUDBAEqBBAAAQIDBAUGBwgJCgsMDQ4PBBBVnJajhDrx95n/REjX+t6U";
constexpr char kUserDes[] =
    "MDIEEPgAAAAAAAAAAAAAAAAAAAEwFAYIKoZIhvcNAwcECAABAgMEBQYHBAhvPyKkA7O65g==";

std::vector<uint8_t> Bytes(std::string_view base64) {
  return *base::Base64Decode(base64);
}

std::string Count(uint8_t from, size_t count) {
  std::string out;
  for (size_t i = 0; i < count; ++i) {
    out.push_back(static_cast<char>(from + i));
  }
  return out;
}

std::string KeyId() {
  std::string id(16, '\0');
  id.front() = static_cast<char>(0xF8);
  id.back() = 1;
  return id;
}

std::vector<uint8_t> Salt() {
  const std::string salt = Count(0, 20);
  return base::ToVector(base::as_byte_span(salt));
}

FirefoxKeys Keys() {
  FirefoxKeys keys;
  keys.Add(KeyId(), Count(200, 32));
  return keys;
}

std::string Row(std::string_view hostname, std::string_view user, std::string_view password, std::string_view more = "") {
  return base::StrCat({R"({"hostname":")", hostname, R"(","encryptedUsername":")", user, R"(","encryptedPassword":")",
                       password, R"(","timeCreated":1700000000000)", more, "}"});
}

TEST(CluFirefoxLoginsTest, OpensBothWaysAKeyIsSealed) {
  EXPECT_EQ(OpenFirefoxPbe(Bytes(kCheckPbes2), Salt()), "password-check");
  EXPECT_EQ(OpenFirefoxPbe(Bytes(kCheckSha1), Salt()), "password-check");
  EXPECT_EQ(OpenFirefoxPbe(Bytes(kSealedKey), Salt()), Count(200, 32));
  // Sealed with a primary password.
  EXPECT_NE(OpenFirefoxPbe(Bytes(kCheckLocked), Salt()), "password-check");
}

TEST(CluFirefoxLoginsTest, JunkOpensNothing) {
  std::vector<uint8_t> cut = Bytes(kCheckPbes2);
  while (!cut.empty()) {
    cut.pop_back();
    EXPECT_EQ(OpenFirefoxPbe(cut, Salt()), std::nullopt);
    EXPECT_EQ(OpenFirefoxValue(cut, Keys()), std::nullopt);
  }
  EXPECT_EQ(OpenFirefoxValue(Bytes(kUserAes), FirefoxKeys()), std::nullopt);
}

TEST(CluFirefoxLoginsTest, OpensUserNamesAndPasswords) {
  EXPECT_EQ(OpenFirefoxValue(Bytes(kUserAes), Keys()), "ada");
  EXPECT_EQ(OpenFirefoxValue(Bytes(kPasswordAes), Keys()), "pässword");
  // The older cipher takes the first 24 bytes of a longer key.
  EXPECT_EQ(OpenFirefoxValue(Bytes(kUserDes), Keys()), "ada");
}

TEST(CluFirefoxLoginsTest, ReadsTheLoginsOfPagesOnly) {
  SidebarSecretsSkips skips;
  const std::string json = base::StrCat(
      {R"({"logins":[)",
       Row("https://shop.example", kUserAes, kPasswordAes,
           R"(,"formSubmitURL":"https://shop.example/login","usernameField":"email","passwordField":"pw")"),
       ",", Row("https://router.example", kUserDes, kPasswordAes, R"(,"httpRealm":"Router")"), ",",
       Row("chrome://FirefoxAccounts", kUserAes, kPasswordAes), ",", Row("https://broken.example", "AAAA", kPasswordAes),
       ",", Row("not a page", kUserAes, kPasswordAes), ",7]}"});
  const std::vector<SidebarLogin> logins = ParseFirefoxLogins(json, Keys(), &skips);
  ASSERT_EQ(logins.size(), 2u);
  EXPECT_EQ(logins[0].origin_url, "https://shop.example/");
  EXPECT_EQ(logins[0].signon_realm, "https://shop.example/");
  EXPECT_EQ(logins[0].action_url, "https://shop.example/login");
  EXPECT_EQ(logins[0].username_element, "email");
  EXPECT_EQ(logins[0].username, "ada");
  EXPECT_EQ(logins[0].password, "pässword");
  EXPECT_EQ(logins[1].signon_realm, "https://router.example/Router");
  EXPECT_EQ(skips.undecryptable, 1);
  EXPECT_EQ(skips.bad_rows, 2);
  EXPECT_TRUE(ParseFirefoxLogins("[]", Keys(), &skips).empty());
  EXPECT_TRUE(ParseFirefoxLogins("{", Keys(), &skips).empty());
}

class CluFirefoxLoginsFileTest : public testing::Test {
 protected:
  void SetUp() override {
    ASSERT_TRUE(profile_.CreateUniqueTempDir());
    ASSERT_TRUE(temp_.CreateUniqueTempDir());
    ASSERT_TRUE(base::WriteFile(
        profile_.GetPath().Append("logins.json"),
        base::StrCat({R"({"logins":[)", Row("https://shop.example", kUserAes, kPasswordAes), "]}"})));
  }

  void WriteKeys(std::string_view check) {
    sql::Database db(sql::test::kTestTag);
    ASSERT_TRUE(db.Open(profile_.GetPath().Append("key4.db")));
    ASSERT_TRUE(db.Execute("CREATE TABLE metaData (id PRIMARY KEY, item1, item2)"));
    ASSERT_TRUE(db.Execute("CREATE TABLE nssPrivate (id INTEGER PRIMARY KEY, a11, a102)"));
    sql::Statement meta(db.GetUniqueStatement("INSERT INTO metaData VALUES ('password', ?, ?)"));
    meta.BindBlob(0, Salt());
    meta.BindBlob(1, Bytes(check));
    ASSERT_TRUE(meta.Run());
    sql::Statement key(db.GetUniqueStatement("INSERT INTO nssPrivate VALUES (1, ?, ?)"));
    key.BindBlob(0, Bytes(kSealedKey));
    const std::string id = KeyId();
    key.BindBlob(1, base::as_byte_span(id));
    ASSERT_TRUE(key.Run());
  }

  base::ScopedTempDir profile_;
  base::ScopedTempDir temp_;
};

TEST_F(CluFirefoxLoginsFileTest, ReadsAProfile) {
  EXPECT_FALSE(HasFirefoxLogins(profile_.GetPath()));
  WriteKeys(kCheckPbes2);
  EXPECT_TRUE(HasFirefoxLogins(profile_.GetPath()));
  SidebarSecretsSkips skips;
  const FirefoxLogins read = ReadFirefoxLogins(profile_.GetPath(), temp_.GetPath(), &skips);
  EXPECT_FALSE(read.locked);
  ASSERT_EQ(read.logins.size(), 1u);
  EXPECT_EQ(read.logins[0].password, "pässword");
  // The copy of the keys is gone.
  EXPECT_TRUE(base::IsDirectoryEmpty(temp_.GetPath()));
}

TEST_F(CluFirefoxLoginsFileTest, APrimaryPasswordKeepsThemLocked) {
  WriteKeys(kCheckLocked);
  SidebarSecretsSkips skips;
  const FirefoxLogins read = ReadFirefoxLogins(profile_.GetPath(), temp_.GetPath(), &skips);
  EXPECT_TRUE(read.locked);
  EXPECT_TRUE(read.logins.empty());
}

}  // namespace
}  // namespace clu
