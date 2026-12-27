/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <string>
#include <string_view>

namespace deskflow::clipboard {

struct FileEntry
{
  QString relativePath;
  bool isDirectory = false;
  QByteArray content;
};

class ClipboardFiles
{
public:
  static constexpr uint32_t kMaxFileCount = 500;
  static constexpr uint64_t kHardMaxBytes = 1024ULL * 1024ULL * 1024ULL; // 1 GiB

  //! Configured maximum clipboard bytes (from Settings::Server::ClipboardSize MiB)
  static uint64_t configuredMaxBytes();

  //! True if at least one path in localPaths exists as a local file or directory
  static bool hasValidLocalPaths(const QStringList &localPaths);

  //! Package local files and directories into DFF1 binary wire format.
  //! Returns empty std::string if empty, unreadable, > kMaxFileCount, or total bytes > maxBytes.
  static std::string packFiles(const QStringList &localPaths, uint64_t maxBytes = configuredMaxBytes());

  //! Encode in-memory file entries into DFF1 binary wire format.
  static std::string encodeEntries(const QList<FileEntry> &entries, uint64_t maxBytes = kHardMaxBytes);

  //! Decode DFF1 binary wire format into validated FileEntry items.
  static bool decodeEntries(std::string_view payload, QList<FileEntry> &outEntries);

  //! Unpack DFF1 payload into a fresh per-transfer staging directory under stagingRoot
  //! and prune older staging directories. Returns clean absolute top-level paths.
  static QStringList unpackToStaging(std::string_view payload, const QString &stagingRoot = defaultStagingRoot());

  //! Default staging directory root: <TempLocation>/DeskflowClipboard
  static QString defaultStagingRoot();

  //! Sanitize a single filename/directory segment for cross-platform (macOS + Windows) safety
  static QString sanitizeSegment(const QString &segment);
};

} // namespace deskflow::clipboard
