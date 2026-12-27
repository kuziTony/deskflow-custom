/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <string>
#include <string_view>

namespace deskflow::clipboard {

//! Return true iff data begins with the 8-byte PNG file signature
bool isPngData(std::string_view data);

//! Convert a Win32 DIB buffer (starting at BITMAPINFOHEADER/V4/V5, no 14-byte BM header) to PNG bytes
std::string dibToPng(std::string_view dib);

//! Convert PNG bytes to a canonical Win32 DIB buffer (no 14-byte BM header; transparent pixels composited on white)
std::string pngToDib(std::string_view png);

} // namespace deskflow::clipboard
