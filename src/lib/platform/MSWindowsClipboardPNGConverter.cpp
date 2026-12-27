/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "platform/MSWindowsClipboardPNGConverter.h"

#include "platform/ClipboardImageUtils.h"

#include <cstring>

IClipboard::Format MSWindowsClipboardPNGConverter::getFormat() const
{
  return IClipboard::Format::Image;
}

UINT MSWindowsClipboardPNGConverter::getWin32Format() const
{
  static const UINT s_pngFormat = RegisterClipboardFormat(TEXT("PNG"));
  return s_pngFormat;
}

HANDLE MSWindowsClipboardPNGConverter::fromIClipboard(const std::string &data) const
{
  if (!deskflow::clipboard::isPngData(data)) {
    return nullptr;
  }

  HGLOBAL gData = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, data.size());
  if (gData != nullptr) {
    void *dst = GlobalLock(gData);
    if (dst != nullptr) {
      std::memcpy(dst, data.data(), data.size());
      GlobalUnlock(gData);
    } else {
      GlobalFree(gData);
      gData = nullptr;
    }
  }
  return gData;
}

std::string MSWindowsClipboardPNGConverter::toIClipboard(HANDLE data) const
{
  if (data == nullptr) {
    return {};
  }

  const void *src = GlobalLock(data);
  if (src == nullptr) {
    return {};
  }
  const SIZE_T srcSize = GlobalSize(data);
  std::string result;
  if (srcSize > 0) {
    const std::string_view view(static_cast<const char *>(src), static_cast<size_t>(srcSize));
    if (deskflow::clipboard::isPngData(view)) {
      result.assign(view.data(), view.size());
    }
  }
  GlobalUnlock(data);
  return result;
}
