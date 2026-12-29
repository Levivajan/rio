// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_sidebar_tweaks.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>
#include <string_view>
#include <tuple>
#include <utility>

#include "base/files/file_enumerator.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/json/json_reader.h"
#include "base/memory/raw_span.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/values.h"
#include "clu/browser/site/clu_site_key.h"
#include "third_party/leveldatabase/env_chromium.h"
#include "third_party/leveldatabase/src/include/leveldb/db.h"
#include "third_party/leveldatabase/src/include/leveldb/iterator.h"
#include "url/gurl.h"

namespace clu {

namespace {

constexpr size_t kMaxTweaks = 500;
constexpr size_t kMaxDocumentBytes = 4 * 1024 * 1024;
// A cache past this is not copied.
constexpr int64_t kMaxCacheBytes = int64_t{512} * 1024 * 1024;

// The key of every document of the collection: the table's name, then the path's parts, each ended by 0 1.
constexpr char kDocumentPrefixText[] =
    "\x85"
    "remote_document\x00\x01\xBE"
    "boosts\x00\x01\xBE";
constexpr std::string_view kDocumentPrefix(kDocumentPrefixText, sizeof(kDocumentPrefixText) - 1);

base::FilePath CacheDir(const base::FilePath& root) {
  return root.Append("Library/Application Support/firestore/Arc/bcny-arc-server/main");
}

std::optional<uint64_t> TakeVarint(base::span<const uint8_t>& in) {
  uint64_t value = 0;
  for (int shift = 0; shift < 64 && !in.empty(); shift += 7) {
    const uint8_t byte = in.front();
    in = in.subspan(1u);
    value |= static_cast<uint64_t>(byte & 0x7F) << shift;
    if (!(byte & 0x80)) {
      return value;
    }
  }
  return std::nullopt;
}

struct Field {
  uint64_t number = 0;
  base::raw_span<const uint8_t> bytes;
};

// The length-delimited fields of a message; the others are stepped over, and the first damaged one ends it.
std::vector<Field> Fields(base::span<const uint8_t> in) {
  std::vector<Field> out;
  while (!in.empty()) {
    const std::optional<uint64_t> tag = TakeVarint(in);
    if (!tag) {
      break;
    }
    uint64_t size = 0;
    switch (*tag & 7) {
      case 0:
        if (!TakeVarint(in)) {
          return out;
        }
        continue;
      case 1:
        size = 8;
        break;
      case 2:
        if (const std::optional<uint64_t> length = TakeVarint(in)) {
          size = *length;
          break;
        }
        return out;
      case 5:
        size = 4;
        break;
      default:
        return out;
    }
    if (size > in.size()) {
      break;
    }
    if ((*tag & 7) == 2) {
      out.push_back({*tag >> 3, in.first(static_cast<size_t>(size))});
    }
    in = in.subspan(static_cast<size_t>(size));
  }
  return out;
}

std::optional<base::span<const uint8_t>> FirstField(base::span<const uint8_t> in, uint64_t number) {
  for (const Field& field : Fields(in)) {
    if (field.number == number) {
      return field.bytes;
    }
  }
  return std::nullopt;
}

std::string Text(const base::DictValue& dict, std::string_view key) {
  const std::string* value = dict.FindString(key);
  return value ? *value : std::string();
}

std::string FieldOf(const std::map<std::string, std::string>& fields, const char* key) {
  const auto it = fields.find(key);
  return it == fields.end() ? std::string() : it->second;
}

std::optional<double> Number(const base::DictValue* dict, std::string_view key) {
  const std::optional<double> value = dict ? dict->FindDouble(key) : std::nullopt;
  return value && std::isfinite(*value) ? value : std::nullopt;
}

void AddCss(std::string& css, std::string_view rule) {
  if (!css.empty()) {
    css += "\n";
  }
  css += rule;
}

// A closed copy of the cache: LevelDB's files are written once or appended to, so a copy taken while the other browser
// runs opens as after a crash.
bool CopyCache(const base::FilePath& from, const base::FilePath& to) {
  if (!base::DirectoryExists(from) || base::IsLink(from) || base::ComputeDirectorySize(from) > kMaxCacheBytes ||
      !base::CreateDirectory(to)) {
    return false;
  }
  base::FileEnumerator files(from, /*recursive=*/false, base::FileEnumerator::FILES);
  for (base::FilePath file = files.Next(); !file.empty(); file = files.Next()) {
    const std::string name = file.BaseName().value();
    // One that went away meanwhile was compacted into another.
    if (name != "LOCK" && !name.starts_with("LOG") && !base::IsLink(file)) {
      base::CopyFile(file, to.Append(name));
    }
  }
  return true;
}

}  // namespace

std::map<std::string, std::string> DocumentStrings(base::span<const uint8_t> bytes) {
  // MaybeDocument.document (2), Document.fields (2): key (1), value (2) with string_value (17).
  std::map<std::string, std::string> out;
  const std::optional<base::span<const uint8_t>> document = FirstField(bytes, 2);
  if (!document) {
    return out;
  }
  for (const Field& entry : Fields(*document)) {
    if (entry.number != 2) {
      continue;
    }
    const std::optional<base::span<const uint8_t>> key = FirstField(entry.bytes, 1);
    const std::optional<base::span<const uint8_t>> value = FirstField(entry.bytes, 2);
    const std::optional<base::span<const uint8_t>> text = value ? FirstField(*value, 17) : std::nullopt;
    if (key && text) {
      out.insert_or_assign(std::string(base::as_string_view(*key)), std::string(base::as_string_view(*text)));
    }
  }
  return out;
}

std::optional<SiteTweak> TweakFromFields(const std::map<std::string, std::string>& fields) {
  std::string host = FieldOf(fields, "hostPattern");
  if (host.starts_with("*.")) {
    host = host.substr(2);
  }
  if (host.empty() || host.find_first_of("/*@: ") != std::string::npos) {
    return std::nullopt;
  }
  const std::optional<std::string> site = SiteKey(GURL("https://" + host + "/"));
  const std::optional<base::Value> json = base::JSONReader::Read(FieldOf(fields, "data"), base::JSON_PARSE_RFC);
  if (!site || !json || !json->is_dict()) {
    return std::nullopt;
  }
  const base::DictValue& data = json->GetDict();

  SiteTweak tweak;
  tweak.site = *site;
  TweakControls controls;
  if (const base::DictValue* font = data.FindDict("font")) {
    const std::string family = Text(*font, "family");
    if (IsTweakFont(family)) {
      controls.font_family = family;
    } else if (!family.empty() && family.size() <= 100 && family.find_first_of("\"\\{};\n\r<") == std::string::npos) {
      AddCss(tweak.css, base::StrCat({"body, body * { font-family: \"", family, "\", sans-serif !important; }"}));
    }
  }
  if (const std::string text = Text(data, "textTransform");
      text == "uppercase" || text == "lowercase" || text == "capitalize") {
    AddCss(tweak.css, base::StrCat({"body, body * { text-transform: ", text, " !important; }"}));
  }
  if (const std::string css = Text(data, "css"); !base::ContainsOnlyChars(css, base::kWhitespaceASCII)) {
    AddCss(tweak.css, css);
  }
  if (const std::string js = Text(data, "js"); !base::ContainsOnlyChars(js, base::kWhitespaceASCII)) {
    tweak.js = js;
  }
  if (const std::optional<double> percent = Number(data.FindDict("textZoom"), "level"); percent && *percent > 0) {
    controls.font_scale = *percent / 100;
  }
  const base::DictValue* wheel = data.FindDictByDottedPath("colorScheme.colorWheelDriven._0");
  if (wheel) {
    controls.invert = wheel->FindBool("invertLightness").value_or(false);
    // Each slider is stored only once it moved: brightness from -1 to 1, contrast from 0 to 1, both even in the middle.
    const base::DictValue* sliders = wheel->FindDict("advancedSettings");
    if (const std::optional<double> v = Number(sliders, "lightnessShift")) {
      controls.brightness = 1 + *v / 2;
    }
    if (const std::optional<double> v = Number(sliders, "preservedLightness")) {
      controls.contrast = 0.5 + *v;
    }
  }
  controls = ClampControls(base::Value(ControlsToValue(controls)));
  if (!IsDefaultControls(controls)) {
    tweak.controls = std::move(controls);
  }
  if (const base::ListValue* zaps = data.FindList("zaps")) {
    for (const base::Value& zap : *zaps) {
      if (zap.is_string()) {
        AppendZap(tweak.zaps, Zap{.selector = zap.GetString()});
      }
    }
  }
  if (IsEmptyTweak(tweak) || !IsTweakCodeSizeOk(tweak.css, tweak.js)) {
    return std::nullopt;
  }
  tweak.enabled = FieldOf(fields, "isActive") == "true" && tweak.js.empty();
  return tweak;
}

std::vector<SiteTweak> ReadSidebarTweaks(const base::FilePath& root, const base::FilePath& temp_root) {
  std::vector<SiteTweak> out;
  base::ScopedTempDir copy;
  if (root.empty() || temp_root.empty() || !base::DirectoryExists(CacheDir(root)) || !base::CreateDirectory(temp_root) ||
      !copy.CreateUniqueTempDirUnderPath(temp_root) || !CopyCache(CacheDir(root), copy.GetPath().Append("cache"))) {
    return out;
  }
  leveldb_env::Options options;
  options.create_if_missing = false;
  std::unique_ptr<leveldb::DB> db;
  if (!leveldb_env::OpenDB(options, copy.GetPath().Append("cache").AsUTF8Unsafe(), &db).ok()) {
    return out;
  }
  // On first, then the last changed (ISO 8601, so the text sorts by date).
  std::vector<std::tuple<bool, std::string, SiteTweak>> found;
  const leveldb::Slice prefix(kDocumentPrefix.data(), kDocumentPrefix.size());
  std::unique_ptr<leveldb::Iterator> it(db->NewIterator(leveldb::ReadOptions()));
  for (it->Seek(prefix); it->Valid() && it->key().starts_with(prefix) && found.size() < kMaxTweaks; it->Next()) {
    const std::string value = it->value().ToString();
    if (value.size() > kMaxDocumentBytes) {
      continue;
    }
    const std::map<std::string, std::string> fields = DocumentStrings(base::as_byte_span(value));
    if (std::optional<SiteTweak> tweak = TweakFromFields(fields)) {
      found.emplace_back(FieldOf(fields, "isActive") == "true", FieldOf(fields, "lastModified"), *std::move(tweak));
    }
  }
  it.reset();
  db.reset();
  std::ranges::stable_sort(found, [](const auto& a, const auto& b) {
    return std::tie(std::get<0>(a), std::get<1>(a)) > std::tie(std::get<0>(b), std::get<1>(b));
  });
  std::set<std::string> sites;
  for (auto& [on, changed, tweak] : found) {
    if (sites.insert(tweak.site).second) {
      out.push_back(std::move(tweak));
    }
  }
  return out;
}

}  // namespace clu
