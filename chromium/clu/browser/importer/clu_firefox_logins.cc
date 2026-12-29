// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_firefox_logins.h"

#include <algorithm>
#include <array>
#include <utility>

#include "base/base64.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/values.h"
#include "clu/browser/importer/clu_chrome_history.h"
#include "clu/browser/importer/clu_import_rules.h"
#include "sql/database.h"
#include "sql/statement.h"
#include "third_party/boringssl/src/include/openssl/bytestring.h"
#include "third_party/boringssl/src/include/openssl/cipher.h"
#include "third_party/boringssl/src/include/openssl/digest.h"
#include "third_party/boringssl/src/include/openssl/evp.h"
#include "third_party/boringssl/src/include/openssl/hmac.h"
#include "third_party/boringssl/src/include/openssl/mem.h"
#include "third_party/boringssl/src/include/openssl/sha.h"
#include "url/gurl.h"

namespace clu {

namespace {

constexpr size_t kMaxLoginsBytes = 64 * 1024 * 1024;
// NSS uses 1 or 10,000 rounds; a damaged file must not keep the import busy for minutes.
constexpr uint64_t kMaxRounds = 1'000'000;
constexpr char kPasswordCheck[] = "password-check";

// The object ids, as DER writes them.
constexpr uint8_t kPbes2[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x05, 0x0D};
constexpr uint8_t kPbkdf2[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x05, 0x0C};
constexpr uint8_t kHmacSha256[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x02, 0x09};
constexpr uint8_t kAes256Cbc[] = {0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x2A};
constexpr uint8_t kPbeSha1TripleDes[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x0C, 0x05, 0x01, 0x03};
constexpr uint8_t kTripleDesCbc[] = {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x03, 0x07};

void Wipe(std::string& text) {
  OPENSSL_cleanse(text.data(), text.size());
  text.clear();
}

base::span<const uint8_t> SpanOf(const CBS& cbs) {
  // SAFETY: a CBS holds a pointer and the length of what it points at.
  return UNSAFE_BUFFERS(base::span(CBS_data(&cbs), CBS_len(&cbs)));
}

bool Is(const CBS& oid, base::span<const uint8_t> bytes) {
  return std::ranges::equal(SpanOf(oid), bytes);
}

std::optional<std::string> Decrypt(const EVP_CIPHER* cipher,
                                   base::span<const uint8_t> key,
                                   base::span<const uint8_t> iv,
                                   base::span<const uint8_t> sealed) {
  if (key.size() != EVP_CIPHER_key_length(cipher) || iv.size() != EVP_CIPHER_iv_length(cipher) || sealed.empty() ||
      sealed.size() % EVP_CIPHER_block_size(cipher) != 0 || sealed.size() > kMaxLoginsBytes) {
    return std::nullopt;
  }
  bssl::ScopedEVP_CIPHER_CTX ctx;
  std::string out(sealed.size() + EVP_MAX_BLOCK_LENGTH, '\0');
  int first = 0;
  int last = 0;
  base::span<uint8_t> to = base::as_writable_byte_span(out);
  if (!EVP_DecryptInit_ex(ctx.get(), cipher, nullptr, key.data(), iv.data()) ||
      !EVP_DecryptUpdate(ctx.get(), to.data(), &first, sealed.data(), static_cast<int>(sealed.size())) ||
      !EVP_DecryptFinal_ex(ctx.get(), to.subspan(static_cast<size_t>(first)).data(), &last)) {
    Wipe(out);
    return std::nullopt;
  }
  out.resize(static_cast<size_t>(first + last));
  return out;
}

// SHA-1 of the salt and an empty primary password, what both schemes start from.
std::array<uint8_t, SHA_DIGEST_LENGTH> SaltedPassword(base::span<const uint8_t> global_salt) {
  std::array<uint8_t, SHA_DIGEST_LENGTH> out;
  SHA1(global_salt.data(), global_salt.size(), out.data());
  return out;
}

std::optional<std::string> OpenPbes2(CBS params, base::span<const uint8_t> sealed, base::span<const uint8_t> global_salt) {
  CBS kdf, kdf_oid, kdf_params, salt, prf, prf_oid, scheme, scheme_oid, iv_tail;
  uint64_t rounds = 0;
  uint64_t length = 0;
  if (!CBS_get_asn1(&params, &kdf, CBS_ASN1_SEQUENCE) || !CBS_get_asn1(&kdf, &kdf_oid, CBS_ASN1_OBJECT) ||
      !Is(kdf_oid, kPbkdf2) || !CBS_get_asn1(&kdf, &kdf_params, CBS_ASN1_SEQUENCE) ||
      !CBS_get_asn1(&kdf_params, &salt, CBS_ASN1_OCTETSTRING) || !CBS_get_asn1_uint64(&kdf_params, &rounds) ||
      !CBS_get_asn1_uint64(&kdf_params, &length) || !CBS_get_asn1(&kdf_params, &prf, CBS_ASN1_SEQUENCE) ||
      !CBS_get_asn1(&prf, &prf_oid, CBS_ASN1_OBJECT) || !Is(prf_oid, kHmacSha256) ||
      !CBS_get_asn1(&params, &scheme, CBS_ASN1_SEQUENCE) || !CBS_get_asn1(&scheme, &scheme_oid, CBS_ASN1_OBJECT) ||
      !Is(scheme_oid, kAes256Cbc) || !CBS_get_asn1(&scheme, &iv_tail, CBS_ASN1_OCTETSTRING) || length != 32 ||
      rounds == 0 || rounds > kMaxRounds) {
    return std::nullopt;
  }
  // NSS takes the 16 bytes of the whole octet string, its tag and length included, as the IV.
  std::array<uint8_t, 16> iv = {CBS_ASN1_OCTETSTRING, 14};
  const base::span<const uint8_t> tail = SpanOf(iv_tail);
  if (tail.size() == 14) {
    base::span(iv).last<14>().copy_from(tail);
  } else if (tail.size() == 16) {
    base::span(iv).copy_from(tail);
  } else {
    return std::nullopt;
  }
  const std::array<uint8_t, SHA_DIGEST_LENGTH> password = SaltedPassword(global_salt);
  std::array<uint8_t, 32> key;
  if (!PKCS5_PBKDF2_HMAC(base::as_chars(base::span(password)).data(), password.size(), CBS_data(&salt), CBS_len(&salt),
                         static_cast<uint32_t>(rounds), EVP_sha256(), key.size(), key.data())) {
    return std::nullopt;
  }
  std::optional<std::string> out = Decrypt(EVP_aes_256_cbc(), key, iv, sealed);
  OPENSSL_cleanse(key.data(), key.size());
  return out;
}

std::optional<std::string> OpenPbeSha1(CBS params, base::span<const uint8_t> sealed, base::span<const uint8_t> global_salt) {
  CBS salt;
  uint64_t rounds = 0;
  if (!CBS_get_asn1(&params, &salt, CBS_ASN1_OCTETSTRING) || !CBS_get_asn1_uint64(&params, &rounds) ||
      CBS_len(&salt) > SHA_DIGEST_LENGTH) {
    return std::nullopt;
  }
  const base::span<const uint8_t> entry = SpanOf(salt);
  const auto hmac = [](base::span<const uint8_t> key, base::span<const uint8_t> a, base::span<const uint8_t> b) {
    std::string text(base::as_string_view(a));
    text += base::as_string_view(b);
    std::array<uint8_t, SHA_DIGEST_LENGTH> out;
    unsigned size = 0;
    HMAC(EVP_sha1(), key.data(), key.size(), base::as_byte_span(text).data(), text.size(), out.data(), &size);
    return out;
  };
  const std::array<uint8_t, SHA_DIGEST_LENGTH> password = SaltedPassword(global_salt);
  std::string joined(base::as_string_view(base::span(password)));
  joined += base::as_string_view(entry);
  std::array<uint8_t, SHA_DIGEST_LENGTH> mixed;
  SHA1(base::as_byte_span(joined).data(), joined.size(), mixed.data());
  // The entry's salt filled up with zeros.
  std::array<uint8_t, SHA_DIGEST_LENGTH> padded = {};
  base::span(padded).first(entry.size()).copy_from(entry);
  const auto k1 = hmac(mixed, padded, entry);
  const auto step = hmac(mixed, padded, {});
  const auto k2 = hmac(mixed, step, entry);
  std::array<uint8_t, SHA_DIGEST_LENGTH * 2> key;
  base::span(key).first<SHA_DIGEST_LENGTH>().copy_from(k1);
  base::span(key).last<SHA_DIGEST_LENGTH>().copy_from(k2);
  std::optional<std::string> out =
      Decrypt(EVP_des_ede3_cbc(), base::span(key).first<24>(), base::span(key).last<8>(), sealed);
  OPENSSL_cleanse(key.data(), key.size());
  return out;
}

struct CopiedKeys {
  base::ScopedTempDir dir;
  sql::Database db{sql::Database::Tag("CluModel")};
};

std::unique_ptr<CopiedKeys> OpenKeys(const base::FilePath& profile, const base::FilePath& temp_root) {
  const base::FilePath file = profile.Append("key4.db");
  auto keys = std::make_unique<CopiedKeys>();
  if (temp_root.empty() || !base::PathExists(file) || base::IsLink(file) || !base::CreateDirectory(temp_root) ||
      !keys->dir.CreateUniqueTempDirUnderPath(temp_root)) {
    return nullptr;
  }
  const base::FilePath copy = keys->dir.GetPath().Append("key4.db");
  if (!CopyImportDatabase(file, copy)) {
    return nullptr;
  }
  keys->db.set_error_callback(base::BindRepeating([](int, sql::Statement*) {}));
  return keys->db.Open(copy) ? std::move(keys) : nullptr;
}

std::string BlobText(sql::Statement& s, int column) {
  return std::string(base::as_string_view(s.ColumnBlob(column)));
}

// The profile's keys; `locked` when a primary password seals them.
FirefoxKeys ReadKeys(const base::FilePath& profile, const base::FilePath& temp_root, bool* locked) {
  FirefoxKeys keys;
  std::unique_ptr<CopiedKeys> store = OpenKeys(profile, temp_root);
  if (!store) {
    return keys;
  }
  sql::Statement check(store->db.GetUniqueStatement("SELECT item1, item2 FROM metaData WHERE id = 'password'"));
  if (!check.is_valid() || !check.Step()) {
    return keys;
  }
  const std::string salt = BlobText(check, 0);
  const std::string sealed = BlobText(check, 1);
  const std::optional<std::string> opened = OpenFirefoxPbe(base::as_byte_span(sealed), base::as_byte_span(salt));
  if (opened != kPasswordCheck) {
    *locked = true;
    return keys;
  }
  sql::Statement s(store->db.GetUniqueStatement("SELECT a11, a102 FROM nssPrivate"));
  while (s.is_valid() && s.Step()) {
    const std::string value = BlobText(s, 0);
    if (std::optional<std::string> key = OpenFirefoxPbe(base::as_byte_span(value), base::as_byte_span(salt))) {
      keys.Add(BlobText(s, 1), std::move(*key));
    }
  }
  return keys;
}

}  // namespace

FirefoxKeys::FirefoxKeys() = default;
FirefoxKeys::FirefoxKeys(FirefoxKeys&&) = default;
FirefoxKeys& FirefoxKeys::operator=(FirefoxKeys&&) = default;
FirefoxKeys::~FirefoxKeys() {
  for (auto& [id, key] : keys_) {
    Wipe(key);
  }
}

void FirefoxKeys::Add(std::string id, std::string key) {
  keys_.insert_or_assign(std::move(id), std::move(key));
}

const std::string* FirefoxKeys::Find(std::string_view id) const {
  const auto it = keys_.find(id);
  return it == keys_.end() ? nullptr : &it->second;
}

bool HasFirefoxLogins(const base::FilePath& profile) {
  return base::PathExists(profile.Append("logins.json")) && base::PathExists(profile.Append("key4.db"));
}

std::optional<std::string> OpenFirefoxPbe(base::span<const uint8_t> der, base::span<const uint8_t> global_salt) {
  CBS in, outer, algorithm, oid, params, sealed;
  CBS_init(&in, der.data(), der.size());
  if (!CBS_get_asn1(&in, &outer, CBS_ASN1_SEQUENCE) || !CBS_get_asn1(&outer, &algorithm, CBS_ASN1_SEQUENCE) ||
      !CBS_get_asn1(&algorithm, &oid, CBS_ASN1_OBJECT) || !CBS_get_asn1(&algorithm, &params, CBS_ASN1_SEQUENCE) ||
      !CBS_get_asn1(&outer, &sealed, CBS_ASN1_OCTETSTRING)) {
    return std::nullopt;
  }
  if (Is(oid, kPbes2)) {
    return OpenPbes2(params, SpanOf(sealed), global_salt);
  }
  return Is(oid, kPbeSha1TripleDes) ? OpenPbeSha1(params, SpanOf(sealed), global_salt) : std::nullopt;
}

std::optional<std::string> OpenFirefoxValue(base::span<const uint8_t> der, const FirefoxKeys& keys) {
  CBS in, outer, id, algorithm, oid, iv, sealed;
  CBS_init(&in, der.data(), der.size());
  if (!CBS_get_asn1(&in, &outer, CBS_ASN1_SEQUENCE) || !CBS_get_asn1(&outer, &id, CBS_ASN1_OCTETSTRING) ||
      !CBS_get_asn1(&outer, &algorithm, CBS_ASN1_SEQUENCE) || !CBS_get_asn1(&algorithm, &oid, CBS_ASN1_OBJECT) ||
      !CBS_get_asn1(&algorithm, &iv, CBS_ASN1_OCTETSTRING) || !CBS_get_asn1(&outer, &sealed, CBS_ASN1_OCTETSTRING)) {
    return std::nullopt;
  }
  const std::string* key = keys.Find(base::as_string_view(SpanOf(id)));
  if (!key) {
    return std::nullopt;
  }
  if (Is(oid, kAes256Cbc)) {
    return Decrypt(EVP_aes_256_cbc(), base::as_byte_span(*key), SpanOf(iv), SpanOf(sealed));
  }
  // An older key is stored with more bytes than the cipher takes.
  if (Is(oid, kTripleDesCbc) && key->size() >= 24) {
    return Decrypt(EVP_des_ede3_cbc(), base::as_byte_span(*key).first<24>(), SpanOf(iv), SpanOf(sealed));
  }
  return std::nullopt;
}

std::vector<SidebarLogin> ParseFirefoxLogins(std::string_view json, const FirefoxKeys& keys, SidebarSecretsSkips* skips) {
  std::vector<SidebarLogin> out;
  const std::optional<base::Value> data = base::JSONReader::Read(json, base::JSON_PARSE_RFC, kMaxImportJsonDepth);
  const base::ListValue* list = data && data->is_dict() ? data->GetDict().FindList("logins") : nullptr;
  if (!list) {
    return out;
  }
  const auto text = [](const base::DictValue& row, const char* key) {
    const std::string* value = row.FindString(key);
    return value ? *value : std::string();
  };
  const auto open = [&](const base::DictValue& row, const char* key) -> std::optional<std::string> {
    const std::optional<std::vector<uint8_t>> der = base::Base64Decode(text(row, key));
    return der ? OpenFirefoxValue(*der, keys) : std::nullopt;
  };
  for (const base::Value& value : *list) {
    const base::DictValue* row = value.GetIfDict();
    if (!row) {
      ++skips->bad_rows;
      continue;
    }
    // The file also keeps the browser's own accounts, at an address that isn't a page.
    const GURL url(text(*row, "hostname"));
    if (url.is_valid() && !url.SchemeIsHTTPOrHTTPS()) {
      continue;
    }
    if (!url.is_valid()) {
      ++skips->bad_rows;
      continue;
    }
    if (out.size() >= kMaxSidebarLogins) {
      ++skips->over_cap;
      continue;
    }
    std::optional<std::string> username = open(*row, "encryptedUsername");
    std::optional<std::string> password = open(*row, "encryptedPassword");
    if (!username || !password) {
      if (password) {
        Wipe(*password);
      }
      ++skips->undecryptable;
      continue;
    }
    SidebarLogin login;
    login.origin_url = url.GetWithEmptyPath().spec();
    login.signon_realm = login.origin_url;
    if (const std::string realm = text(*row, "httpRealm"); !realm.empty()) {
      login.signon_realm += realm;
    }
    if (const GURL action(text(*row, "formSubmitURL")); action.is_valid() && action.SchemeIsHTTPOrHTTPS()) {
      login.action_url = action.spec();
    }
    login.username_element = text(*row, "usernameField");
    login.password_element = text(*row, "passwordField");
    login.username = std::move(*username);
    login.password = std::move(*password);
    const double created = row->FindDouble("timeCreated").value_or(0);
    if (created > 0 && created < static_cast<double>(int64_t{1} << 52)) {
      login.date_created = ToChromeTime(static_cast<int64_t>(created));
    }
    out.push_back(std::move(login));
  }
  return out;
}

FirefoxLogins ReadFirefoxLogins(const base::FilePath& profile,
                                const base::FilePath& temp_root,
                                SidebarSecretsSkips* skips) {
  FirefoxLogins read;
  std::string json;
  if (!HasFirefoxLogins(profile) || base::IsLink(profile.Append("logins.json")) ||
      !base::ReadFileToStringWithMaxSize(profile.Append("logins.json"), &json, kMaxLoginsBytes)) {
    return read;
  }
  const FirefoxKeys keys = ReadKeys(profile, temp_root, &read.locked);
  if (!read.locked) {
    read.logins = ParseFirefoxLogins(json, keys, skips);
  }
  return read;
}

}  // namespace clu
