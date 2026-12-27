/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <Carbon/Carbon.h>

#include <string>

namespace deskflow::platform {

long osxPasteboardChangeCount();

bool osxPasteboardHasFiles();
std::string osxPasteboardReadFiles();
bool osxPasteboardWriteFiles(const std::string &payload);

bool osxPasteboardHasImage();
std::string osxPasteboardReadImageAsPng();
bool osxPasteboardWritePngImage(PasteboardRef carbonBoard, const std::string &pngBytes);

} // namespace deskflow::platform
