/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "platform/MSWindowsClipboardImageDIBConverter.h"

#include "platform/ClipboardImageUtils.h"
#include "platform/MSWindowsClipboardBitmapConverter.h"

#include <cstring>

IClipboard::Format MSWindowsClipboardImageDIBConverter::getFormat() const
{
  return IClipboard::Format::Image;
}

UINT MSWindowsClipboardImageDIBConverter::getWin32Format() const
{
  return CF_DIB;
}

HANDLE MSWindowsClipboardImageDIBConverter::fromIClipboard(const std::string &data) const
{
  const std::string dib = deskflow::clipboard::pngToDib(data);
  if (dib.empty()) {
    return nullptr;
  }

  HGLOBAL gData = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, dib.size());
  if (gData != nullptr) {
    void *dst = GlobalLock(gData);
    if (dst != nullptr) {
      std::memcpy(dst, dib.data(), dib.size());
      GlobalUnlock(gData);
    } else {
      GlobalFree(gData);
      gData = nullptr;
    }
  }
  return gData;
}

std::string MSWindowsClipboardImageDIBConverter::toIClipboard(HANDLE data) const
{
  if (data == nullptr) {
    return {};
  }

  const MSWindowsClipboardBitmapConverter bmpConverter;
  const std::string dib = bmpConverter.toIClipboard(data);
  if (dib.empty()) {
    return {};
  }

  return deskflow::clipboard::dibToPng(dib);
}
