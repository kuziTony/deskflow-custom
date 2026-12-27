/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "platform/MSWindowsClipboardFilesConverter.h"

#include "common/ClipboardFiles.h"

#include <QDir>
#include <QString>
#include <QStringList>

#include <ShlObj.h>

#include <cstring>
#include <string>

IClipboard::Format MSWindowsClipboardFilesConverter::getFormat() const
{
  return IClipboard::Format::Files;
}

UINT MSWindowsClipboardFilesConverter::getWin32Format() const
{
  return CF_HDROP;
}

HANDLE MSWindowsClipboardFilesConverter::fromIClipboard(const std::string &data) const
{
  const QStringList stagedPaths = deskflow::clipboard::ClipboardFiles::unpackToStaging(data);
  if (stagedPaths.isEmpty()) {
    return nullptr;
  }

  std::wstring wideList;
  for (const QString &path : stagedPaths) {
    const QString nativePath = QDir::toNativeSeparators(path);
    wideList.append(nativePath.toStdWString());
    wideList.push_back(L'\0');
  }
  wideList.push_back(L'\0'); // double-null terminator required by DROPFILES

  const size_t payloadBytes = wideList.size() * sizeof(wchar_t);
  const size_t totalBytes = sizeof(DROPFILES) + payloadBytes;
  HGLOBAL gData = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE | GMEM_ZEROINIT, totalBytes);
  if (gData == nullptr) {
    return nullptr;
  }

  auto *raw = static_cast<char *>(GlobalLock(gData));
  if (raw == nullptr) {
    GlobalFree(gData);
    return nullptr;
  }

  auto *dropFiles = reinterpret_cast<DROPFILES *>(raw);
  dropFiles->pFiles = static_cast<DWORD>(sizeof(DROPFILES));
  dropFiles->fWide = TRUE;
  std::memcpy(raw + sizeof(DROPFILES), wideList.data(), payloadBytes);

  GlobalUnlock(gData);
  return gData;
}

std::string MSWindowsClipboardFilesConverter::toIClipboard(HANDLE data) const
{
  if (data == nullptr) {
    return {};
  }

  const void *locked = GlobalLock(data);
  if (locked == nullptr) {
    return {};
  }
  const SIZE_T totalBytes = GlobalSize(data);

  QStringList paths;
  if (totalBytes > sizeof(DROPFILES)) {
    const auto *dropFiles = static_cast<const DROPFILES *>(locked);
    if (dropFiles->pFiles >= sizeof(DROPFILES) && dropFiles->pFiles < totalBytes) {
      const auto *base = static_cast<const char *>(locked) + dropFiles->pFiles;
      const size_t remainingBytes = static_cast<size_t>(totalBytes) - static_cast<size_t>(dropFiles->pFiles);

      if (dropFiles->fWide) {
        const auto *wptr = reinterpret_cast<const wchar_t *>(base);
        const size_t maxChars = remainingBytes / sizeof(wchar_t);
        size_t pos = 0;
        while (pos < maxChars && wptr[pos] != L'\0') {
          size_t len = 0;
          while (pos + len < maxChars && wptr[pos + len] != L'\0') {
            ++len;
          }
          if (len > 0) {
            paths.append(QString::fromWCharArray(wptr + pos, static_cast<qsizetype>(len)));
          }
          pos += len + 1;
        }
      } else {
        size_t pos = 0;
        while (pos < remainingBytes && base[pos] != '\0') {
          size_t len = 0;
          while (pos + len < remainingBytes && base[pos + len] != '\0') {
            ++len;
          }
          if (len > 0) {
            paths.append(QString::fromLocal8Bit(base + pos, static_cast<qsizetype>(len)));
          }
          pos += len + 1;
        }
      }
    }
  }

  GlobalUnlock(data);

  if (paths.isEmpty()) {
    return {};
  }
  return deskflow::clipboard::ClipboardFiles::packFiles(paths);
}
