// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_sidebar_icon_file.h"

#include <array>
#include <cstdint>

#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "clu/browser/importer/clu_import_detect.h"
#include "third_party/boringssl/src/include/openssl/md5.h"

namespace clu {

namespace {

constexpr size_t kMaxIconBytes = 256 * 1024;
constexpr std::string_view kPngSignature = "\x89PNG\r\n\x1a\n";

}  // namespace

std::string Md5Name(std::string_view text) {
  std::array<uint8_t, MD5_DIGEST_LENGTH> digest;
  const base::span<const uint8_t> bytes = base::as_byte_span(text);
  MD5(bytes.data(), bytes.size(), digest.data());
  return base::HexEncodeLower(digest);
}

base::FilePath SidebarIconPath(const base::FilePath& root, std::string_view key) {
  constexpr std::string_view kItem = "item:";
  constexpr std::string_view kArchive = "archive:";
  std::string_view folder;
  if (key.starts_with(kItem)) {
    folder = "SidebarItemsFaviconCache";
    key.remove_prefix(kItem.size());
  } else if (key.starts_with(kArchive)) {
    folder = "ArchiveItemsFaviconCache";
    key.remove_prefix(kArchive.size());
  }
  if (root.empty() || folder.empty() || key.empty()) {
    return base::FilePath();
  }
  return SidebarFilePath(root).DirName().Append(folder).Append(Md5Name(key));
}

std::string ReadSidebarIcon(const base::FilePath& root, std::string_view key) {
  const base::FilePath path = SidebarIconPath(root, key);
  std::string bytes;
  if (path.empty() || base::IsLink(path) || base::IsLink(path.DirName()) || base::DirectoryExists(path) ||
      !base::ReadFileToStringWithMaxSize(path, &bytes, kMaxIconBytes) || !bytes.starts_with(kPngSignature)) {
    return std::string();
  }
  return bytes;
}

}  // namespace clu
