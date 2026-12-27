/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "common/ClipboardFiles.h"

#include "common/Settings.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QStandardPaths>
#include <QUuid>
#include <QtDebug>

#include <algorithm>
#include <cstring>
#include <limits>

namespace deskflow::clipboard {

namespace {

constexpr char kMagic[4] = {'D', 'F', 'F', '1'};
constexpr uint8_t kEntryFile = 0;
constexpr uint8_t kEntryDirectory = 1;
constexpr qsizetype kMaxRetainedStagingDirs = 8;
constexpr qint64 kMinStagingRetentionSecs = 30 * 60; // 30 minutes

void appendUInt32BE(std::string &out, uint32_t value)
{
  out.push_back(static_cast<char>((value >> 24) & 0xff));
  out.push_back(static_cast<char>((value >> 16) & 0xff));
  out.push_back(static_cast<char>((value >> 8) & 0xff));
  out.push_back(static_cast<char>(value & 0xff));
}

void appendUInt64BE(std::string &out, uint64_t value)
{
  for (int shift = 56; shift >= 0; shift -= 8) {
    out.push_back(static_cast<char>((value >> shift) & 0xff));
  }
}

bool readUInt32BE(std::string_view buf, size_t &offset, uint32_t &out)
{
  if (buf.size() - offset < 4) {
    return false;
  }
  const auto *p = reinterpret_cast<const unsigned char *>(buf.data() + offset);
  out = (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) | (static_cast<uint32_t>(p[2]) << 8) |
        static_cast<uint32_t>(p[3]);
  offset += 4;
  return true;
}

bool readUInt64BE(std::string_view buf, size_t &offset, uint64_t &out)
{
  if (buf.size() - offset < 8) {
    return false;
  }
  const auto *p = reinterpret_cast<const unsigned char *>(buf.data() + offset);
  uint64_t value = 0;
  for (int i = 0; i < 8; ++i) {
    value = (value << 8) | static_cast<uint64_t>(p[i]);
  }
  out = value;
  offset += 8;
  return true;
}

bool validateAndSanitizeRelativePath(const QString &rawPath, QString &sanitizedPath)
{
  if (rawPath.isEmpty() || rawPath.startsWith(QLatin1Char('/')) || rawPath.endsWith(QLatin1Char('/'))) {
    return false;
  }
  if (rawPath.contains(QLatin1Char('\\')) || rawPath.contains(QLatin1Char('\0'))) {
    return false;
  }

  const QStringList segments = rawPath.split(QLatin1Char('/'));
  if (segments.isEmpty()) {
    return false;
  }

  QStringList cleanSegments;
  cleanSegments.reserve(segments.size());
  for (const QString &seg : segments) {
    if (seg.isEmpty() || seg == QLatin1String(".") || seg == QLatin1String("..")) {
      return false;
    }
    if (seg.size() >= 2 && seg[1] == QLatin1Char(':')) {
      return false;
    }
    const QString cleaned = ClipboardFiles::sanitizeSegment(seg);
    if (cleaned.isEmpty() || cleaned == QLatin1String(".") || cleaned == QLatin1String("..")) {
      return false;
    }
    cleanSegments.append(cleaned);
  }

  sanitizedPath = cleanSegments.join(QLatin1Char('/'));
  return !sanitizedPath.isEmpty();
}

QString deduplicateName(const QString &name, QSet<QString> &usedLowerNames)
{
  if (!usedLowerNames.contains(name.toLower())) {
    usedLowerNames.insert(name.toLower());
    return name;
  }

  const qsizetype dotPos = name.lastIndexOf(QLatin1Char('.'));
  const bool hasExt = dotPos > 0 && dotPos < name.size() - 1;
  const QString base = hasExt ? name.left(dotPos) : name;
  const QString ext = hasExt ? name.mid(dotPos) : QString();

  for (int index = 2; index < 10000; ++index) {
    const QString candidate = QStringLiteral("%1 (%2)%3").arg(base).arg(index).arg(ext);
    if (!usedLowerNames.contains(candidate.toLower())) {
      usedLowerNames.insert(candidate.toLower());
      return candidate;
    }
  }
  return name;
}

struct PlannedItem
{
  QString sourcePath;
  QString relativePath;
  bool isDirectory = false;
  uint64_t expectedSize = 0;
};

bool collectDirectory(
    const QString &dirPath, const QString &relPrefix, uint64_t maxBytes, QList<PlannedItem> &planned,
    uint64_t &totalContentBytes, uint64_t &estimatedWireBytes
)
{
  if (planned.size() >= static_cast<qsizetype>(ClipboardFiles::kMaxFileCount)) {
    qWarning("clipboard files: entry count exceeds limit (%u)", ClipboardFiles::kMaxFileCount);
    return false;
  }

  const QDir dir(dirPath);
  const QFileInfoList children = dir.entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden);

  bool addedAnyChild = false;
  for (const QFileInfo &child : children) {
    if (child.isSymLink()) {
      continue;
    }
    const QString childName = child.fileName();
    if (childName == QLatin1String(".DS_Store")) {
      continue;
    }
    const QString cleanName = ClipboardFiles::sanitizeSegment(childName);
    if (cleanName.isEmpty() || cleanName == QLatin1String(".") || cleanName == QLatin1String("..")) {
      continue;
    }
    const QString childRel = relPrefix + QLatin1Char('/') + cleanName;

    if (child.isDir()) {
      addedAnyChild = true;
      if (!collectDirectory(child.filePath(), childRel, maxBytes, planned, totalContentBytes, estimatedWireBytes)) {
        return false;
      }
    } else if (child.isFile()) {
      addedAnyChild = true;
      if (planned.size() >= static_cast<qsizetype>(ClipboardFiles::kMaxFileCount)) {
        qWarning("clipboard files: entry count exceeds limit (%u)", ClipboardFiles::kMaxFileCount);
        return false;
      }
      const qint64 fileSize = child.size();
      if (fileSize < 0) {
        return false;
      }
      const auto uSize = static_cast<uint64_t>(fileSize);
      const uint64_t pathLen = static_cast<uint64_t>(childRel.toUtf8().size());
      const uint64_t entryWire = 1ULL + 4ULL + pathLen + 8ULL + uSize;
      if (uSize > maxBytes || totalContentBytes > maxBytes - uSize || estimatedWireBytes > maxBytes - entryWire ||
          estimatedWireBytes + entryWire > std::numeric_limits<uint32_t>::max() - 64ULL) {
        qWarning("clipboard files: total size exceeds limit (%llu bytes)", static_cast<unsigned long long>(maxBytes));
        return false;
      }
      totalContentBytes += uSize;
      estimatedWireBytes += entryWire;
      planned.append(PlannedItem{child.filePath(), childRel, false, uSize});
    }
  }

  if (!addedAnyChild) {
    const uint64_t pathLen = static_cast<uint64_t>(relPrefix.toUtf8().size());
    const uint64_t entryWire = 1ULL + 4ULL + pathLen + 8ULL;
    if (estimatedWireBytes > maxBytes - entryWire) {
      return false;
    }
    estimatedWireBytes += entryWire;
    planned.append(PlannedItem{QString(), relPrefix, true, 0});
  }

  return true;
}

void pruneOldStagingDirs(const QString &stagingRoot)
{
  const QDir root(stagingRoot);
  QFileInfoList dirs = root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
  if (dirs.size() <= kMaxRetainedStagingDirs) {
    return;
  }

  const QDateTime now = QDateTime::currentDateTimeUtc();
  for (qsizetype i = kMaxRetainedStagingDirs; i < dirs.size(); ++i) {
    const QFileInfo &info = dirs.at(i);
    if (info.lastModified().toUTC().secsTo(now) < kMinStagingRetentionSecs) {
      continue;
    }
    QDir oldDir(info.absoluteFilePath());
    oldDir.removeRecursively();
  }
}

} // namespace

uint64_t ClipboardFiles::configuredMaxBytes()
{
  const uint64_t mib = Settings::value(Settings::Server::ClipboardSize).toULongLong();
  if (mib == 0) {
    return 0;
  }
  const uint64_t bytes = mib * 1024ULL * 1024ULL;
  return std::min<uint64_t>(bytes, kHardMaxBytes);
}

QString ClipboardFiles::defaultStagingRoot()
{
  return QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
      .filePath(QStringLiteral("DeskflowClipboard"));
}

QString ClipboardFiles::sanitizeSegment(const QString &segment)
{
  QString out;
  out.reserve(segment.size());
  for (const QChar ch : segment) {
    const ushort code = ch.unicode();
    if (code < 0x20 || ch == QLatin1Char('<') || ch == QLatin1Char('>') || ch == QLatin1Char(':') ||
        ch == QLatin1Char('"') || ch == QLatin1Char('/') || ch == QLatin1Char('\\') || ch == QLatin1Char('|') ||
        ch == QLatin1Char('?') || ch == QLatin1Char('*')) {
      out.append(QLatin1Char('_'));
    } else {
      out.append(ch);
    }
  }
  while (out.endsWith(QLatin1Char(' ')) || out.endsWith(QLatin1Char('.'))) {
    out.chop(1);
  }
  return out;
}

bool ClipboardFiles::hasValidLocalPaths(const QStringList &localPaths)
{
  for (const QString &path : localPaths) {
    if (!path.isEmpty() && QFileInfo::exists(path)) {
      return true;
    }
  }
  return false;
}

std::string ClipboardFiles::packFiles(const QStringList &localPaths, uint64_t maxBytes)
{
  if (localPaths.isEmpty() || maxBytes == 0) {
    return {};
  }

  const uint64_t effectiveMaxBytes = std::min<uint64_t>(maxBytes, kHardMaxBytes);
  QList<PlannedItem> planned;
  QSet<QString> usedTopNames;
  uint64_t totalContentBytes = 0;
  uint64_t estimatedWireBytes = 8; // magic + entryCount

  for (const QString &rawPath : localPaths) {
    if (rawPath.isEmpty()) {
      continue;
    }
    const QFileInfo info(rawPath);
    if (!info.exists()) {
      continue;
    }

    QString baseName = sanitizeSegment(info.fileName());
    if (baseName.isEmpty() || baseName == QLatin1String(".") || baseName == QLatin1String("..")) {
      continue;
    }
    baseName = deduplicateName(baseName, usedTopNames);

    if (info.isDir()) {
      if (info.isSymLink()) {
        continue;
      }
      if (!collectDirectory(
              info.filePath(), baseName, effectiveMaxBytes, planned, totalContentBytes, estimatedWireBytes
          )) {
        return {};
      }
    } else if (info.isFile()) {
      if (planned.size() >= static_cast<qsizetype>(kMaxFileCount)) {
        qWarning("clipboard files: entry count exceeds limit (%u)", kMaxFileCount);
        return {};
      }
      const qint64 fileSize = info.size();
      if (fileSize < 0) {
        return {};
      }
      const auto uSize = static_cast<uint64_t>(fileSize);
      const uint64_t pathLen = static_cast<uint64_t>(baseName.toUtf8().size());
      const uint64_t entryWire = 1ULL + 4ULL + pathLen + 8ULL + uSize;
      if (uSize > effectiveMaxBytes || totalContentBytes > effectiveMaxBytes - uSize ||
          estimatedWireBytes > effectiveMaxBytes - entryWire ||
          estimatedWireBytes + entryWire > std::numeric_limits<uint32_t>::max() - 64ULL) {
        qWarning(
            "clipboard files: total size exceeds limit (%llu bytes)", static_cast<unsigned long long>(effectiveMaxBytes)
        );
        return {};
      }
      totalContentBytes += uSize;
      estimatedWireBytes += entryWire;
      planned.append(PlannedItem{info.filePath(), baseName, false, uSize});
    }
  }

  if (planned.isEmpty()) {
    return {};
  }

  QList<FileEntry> entries;
  entries.reserve(planned.size());
  uint64_t actualTotalBytes = 8;
  for (const PlannedItem &item : planned) {
    FileEntry entry;
    entry.relativePath = item.relativePath;
    entry.isDirectory = item.isDirectory;
    if (!item.isDirectory) {
      QFile file(item.sourcePath);
      if (!file.open(QIODevice::ReadOnly)) {
        qWarning("clipboard files: failed to open '%s'", qPrintable(item.sourcePath));
        return {};
      }
      entry.content = file.readAll();
      if (file.error() != QFile::NoError) {
        qWarning("clipboard files: failed to read '%s'", qPrintable(item.sourcePath));
        return {};
      }
    }
    const uint64_t entryWire = 1ULL + 4ULL + static_cast<uint64_t>(entry.relativePath.toUtf8().size()) + 8ULL +
                               static_cast<uint64_t>(entry.content.size());
    if (entryWire > effectiveMaxBytes || actualTotalBytes > effectiveMaxBytes - entryWire) {
      qWarning("clipboard files: actual read size exceeds limit");
      return {};
    }
    actualTotalBytes += entryWire;
    entries.append(std::move(entry));
  }

  return encodeEntries(entries, effectiveMaxBytes);
}

std::string ClipboardFiles::encodeEntries(const QList<FileEntry> &entries, uint64_t maxBytes)
{
  if (entries.isEmpty() || entries.size() > static_cast<qsizetype>(kMaxFileCount) || maxBytes == 0) {
    return {};
  }

  const uint64_t effectiveMaxBytes = std::min<uint64_t>(maxBytes, kHardMaxBytes);
  QList<QByteArray> encodedPaths;
  encodedPaths.reserve(entries.size());

  uint64_t totalSize = 8; // magic + count
  for (const FileEntry &entry : entries) {
    QString cleanRel;
    if (!validateAndSanitizeRelativePath(entry.relativePath, cleanRel)) {
      return {};
    }
    const QByteArray utf8Path = cleanRel.toUtf8();
    const uint64_t contentLen = entry.isDirectory ? 0ULL : static_cast<uint64_t>(entry.content.size());
    const uint64_t entrySize = 1ULL + 4ULL + static_cast<uint64_t>(utf8Path.size()) + 8ULL + contentLen;
    if (entrySize > effectiveMaxBytes || totalSize > effectiveMaxBytes - entrySize ||
        totalSize + entrySize > std::numeric_limits<uint32_t>::max() - 64ULL) {
      return {};
    }
    totalSize += entrySize;
    encodedPaths.append(utf8Path);
  }

  std::string out;
  out.reserve(static_cast<size_t>(totalSize));
  out.append(kMagic, sizeof(kMagic));
  appendUInt32BE(out, static_cast<uint32_t>(entries.size()));

  for (qsizetype i = 0; i < entries.size(); ++i) {
    const FileEntry &entry = entries.at(i);
    const QByteArray &utf8Path = encodedPaths.at(i);
    out.push_back(static_cast<char>(entry.isDirectory ? kEntryDirectory : kEntryFile));
    appendUInt32BE(out, static_cast<uint32_t>(utf8Path.size()));
    out.append(utf8Path.constData(), static_cast<size_t>(utf8Path.size()));
    if (entry.isDirectory) {
      appendUInt64BE(out, 0ULL);
    } else {
      appendUInt64BE(out, static_cast<uint64_t>(entry.content.size()));
      if (!entry.content.isEmpty()) {
        out.append(entry.content.constData(), static_cast<size_t>(entry.content.size()));
      }
    }
  }

  return out;
}

bool ClipboardFiles::decodeEntries(std::string_view payload, QList<FileEntry> &outEntries)
{
  outEntries.clear();
  if (payload.size() < 8 || std::memcmp(payload.data(), kMagic, sizeof(kMagic)) != 0) {
    return false;
  }

  size_t offset = 4;
  uint32_t count = 0;
  if (!readUInt32BE(payload, offset, count) || count == 0 || count > kMaxFileCount) {
    return false;
  }

  outEntries.reserve(static_cast<qsizetype>(count));
  for (uint32_t i = 0; i < count; ++i) {
    if (offset >= payload.size()) {
      outEntries.clear();
      return false;
    }
    const auto type = static_cast<uint8_t>(payload[offset++]);
    if (type != kEntryFile && type != kEntryDirectory) {
      outEntries.clear();
      return false;
    }

    uint32_t pathLen = 0;
    if (!readUInt32BE(payload, offset, pathLen) || pathLen == 0 || pathLen > payload.size() - offset) {
      outEntries.clear();
      return false;
    }
    const QString rawPath = QString::fromUtf8(payload.data() + offset, static_cast<qsizetype>(pathLen));
    offset += pathLen;

    QString cleanRel;
    if (!validateAndSanitizeRelativePath(rawPath, cleanRel)) {
      outEntries.clear();
      return false;
    }

    uint64_t contentLen = 0;
    if (!readUInt64BE(payload, offset, contentLen) || contentLen > static_cast<uint64_t>(payload.size() - offset)) {
      outEntries.clear();
      return false;
    }
    if (type == kEntryDirectory && contentLen != 0) {
      outEntries.clear();
      return false;
    }

    FileEntry entry;
    entry.relativePath = cleanRel;
    entry.isDirectory = (type == kEntryDirectory);
    if (contentLen > 0) {
      if (contentLen > static_cast<uint64_t>(std::numeric_limits<qsizetype>::max())) {
        outEntries.clear();
        return false;
      }
      entry.content = QByteArray(payload.data() + offset, static_cast<qsizetype>(contentLen));
      offset += static_cast<size_t>(contentLen);
    }
    outEntries.append(std::move(entry));
  }

  if (offset != payload.size()) {
    outEntries.clear();
    return false;
  }
  return true;
}

QStringList ClipboardFiles::unpackToStaging(std::string_view payload, const QString &stagingRoot)
{
  QList<FileEntry> entries;
  if (!decodeEntries(payload, entries) || entries.isEmpty()) {
    return {};
  }

  QDir rootDir(stagingRoot);
  if (!rootDir.exists() && !rootDir.mkpath(QStringLiteral("."))) {
    qWarning("clipboard files: failed to create staging root '%s'", qPrintable(stagingRoot));
    return {};
  }

  pruneOldStagingDirs(stagingRoot);

  const QString uuidShort = QUuid::createUuid().toString(QUuid::Id128).left(8);
  const QString transferName =
      QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd_HHmmsszzz")) + QLatin1Char('_') + uuidShort;
  if (!rootDir.mkpath(transferName)) {
    qWarning("clipboard files: failed to create transfer dir '%s'", qPrintable(transferName));
    return {};
  }

  const QString transferDirPath = QDir::cleanPath(rootDir.filePath(transferName));
  const QString transferPrefix = transferDirPath + QLatin1Char('/');
  const QDir transferDir(transferDirPath);

  QStringList topLevelPaths;
  QSet<QString> seenTopNames;

  for (const FileEntry &entry : entries) {
    const QString targetPath = QDir::cleanPath(transferDir.filePath(entry.relativePath));
    if (!targetPath.startsWith(transferPrefix)) {
      qWarning("clipboard files: rejected unsafe target path '%s'", qPrintable(entry.relativePath));
      QDir(transferDirPath).removeRecursively();
      return {};
    }

    const qsizetype slashIdx = entry.relativePath.indexOf(QLatin1Char('/'));
    const QString topName = (slashIdx > 0) ? entry.relativePath.left(slashIdx) : entry.relativePath;
    if (!seenTopNames.contains(topName)) {
      seenTopNames.insert(topName);
      topLevelPaths.append(QDir::cleanPath(transferDir.filePath(topName)));
    }

    if (entry.isDirectory) {
      if (!QDir().mkpath(targetPath)) {
        qWarning("clipboard files: failed to create directory '%s'", qPrintable(targetPath));
        QDir(transferDirPath).removeRecursively();
        return {};
      }
    } else {
      const QFileInfo targetInfo(targetPath);
      if (!QDir().mkpath(targetInfo.absolutePath())) {
        qWarning("clipboard files: failed to create parent directory for '%s'", qPrintable(targetPath));
        QDir(transferDirPath).removeRecursively();
        return {};
      }
      QFile outFile(targetPath);
      if (!outFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        qWarning("clipboard files: failed to create file '%s'", qPrintable(targetPath));
        QDir(transferDirPath).removeRecursively();
        return {};
      }
      if (!entry.content.isEmpty() && outFile.write(entry.content) != entry.content.size()) {
        qWarning("clipboard files: short write for file '%s'", qPrintable(targetPath));
        outFile.close();
        QDir(transferDirPath).removeRecursively();
        return {};
      }
      outFile.close();
    }
  }

  return topLevelPaths;
}

} // namespace deskflow::clipboard
