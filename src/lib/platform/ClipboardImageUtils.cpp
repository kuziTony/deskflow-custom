/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "platform/ClipboardImageUtils.h"

#include "base/Log.h"

#include <QBuffer>
#include <QByteArray>
#include <QImage>
#include <QPainter>
#include <QtEndian>

#include <cstring>

namespace deskflow::clipboard {

namespace {

constexpr size_t kBmpFileHeaderSize = 14;
constexpr quint32 kInfoHeaderSize = 40;
constexpr quint32 kBiBitfields = 3;
constexpr quint32 kBiAlphaBitfields = 6;
constexpr unsigned char kPngMagic[8] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};

quint32 computeDibPixelOffset(const quint8 *dib, size_t dibSize)
{
  if (dibSize < 12) {
    return 0;
  }
  const auto biSize = qFromLittleEndian<quint32>(dib);
  if (biSize < 12 || biSize > dibSize) {
    return 0;
  }
  quint32 pixelOffset = biSize;
  if (biSize >= kInfoHeaderSize && dibSize >= kInfoHeaderSize) {
    const auto biBitCount = qFromLittleEndian<quint16>(dib + 14);
    const auto biCompression = qFromLittleEndian<quint32>(dib + 16);
    if (biSize == kInfoHeaderSize) {
      if (biCompression == kBiBitfields) {
        pixelOffset += 12;
      } else if (biCompression == kBiAlphaBitfields) {
        pixelOffset += 16;
      }
    }
    if (biBitCount > 0 && biBitCount <= 8) {
      const auto biClrUsed = qFromLittleEndian<quint32>(dib + 32);
      const quint32 numColors = (biClrUsed != 0) ? biClrUsed : (1u << biBitCount);
      pixelOffset += numColors * 4u;
    }
  }
  return pixelOffset;
}

} // namespace

bool isPngData(std::string_view data)
{
  return data.size() > sizeof(kPngMagic) && std::memcmp(data.data(), kPngMagic, sizeof(kPngMagic)) == 0;
}

std::string dibToPng(std::string_view dib)
{
  if (dib.size() < 12) {
    return {};
  }

  const auto *raw = reinterpret_cast<const quint8 *>(dib.data());
  quint32 pixelOffset = computeDibPixelOffset(raw, dib.size());
  if (pixelOffset == 0) {
    pixelOffset = kInfoHeaderSize;
  }

  quint8 header[kBmpFileHeaderSize] = {};
  header[0] = 'B';
  header[1] = 'M';
  qToLittleEndian<quint32>(static_cast<quint32>(kBmpFileHeaderSize + dib.size()), header + 2);
  qToLittleEndian<quint32>(static_cast<quint32>(kBmpFileHeaderSize + pixelOffset), header + 10);

  QByteArray bmp;
  bmp.reserve(static_cast<qsizetype>(kBmpFileHeaderSize + dib.size()));
  bmp.append(reinterpret_cast<const char *>(header), static_cast<qsizetype>(kBmpFileHeaderSize));
  bmp.append(dib.data(), static_cast<qsizetype>(dib.size()));

  QImage image;
  if (!image.loadFromData(bmp, "BMP") || image.isNull()) {
    LOG_DEBUG("dibToPng: failed to decode DIB as BMP (size=%zu)", dib.size());
    return {};
  }

  QByteArray png;
  QBuffer buf(&png);
  if (!buf.open(QIODevice::WriteOnly) || !image.save(&buf, "PNG")) {
    LOG_DEBUG("dibToPng: failed to encode image as PNG");
    return {};
  }
  return std::string(png.constData(), static_cast<size_t>(png.size()));
}

std::string pngToDib(std::string_view png)
{
  if (!isPngData(png)) {
    return {};
  }

  QImage image;
  if (!image.loadFromData(reinterpret_cast<const uchar *>(png.data()), static_cast<int>(png.size()), "PNG") ||
      image.isNull()) {
    LOG_DEBUG("pngToDib: failed to decode PNG (size=%zu)", png.size());
    return {};
  }

  QImage opaque(image.size(), QImage::Format_RGB888);
  if (image.hasAlphaChannel()) {
    opaque.fill(Qt::white);
    QPainter painter(&opaque);
    painter.drawImage(0, 0, image);
  } else {
    opaque = image.convertToFormat(QImage::Format_RGB888);
  }

  QByteArray bmp;
  QBuffer buf(&bmp);
  if (!buf.open(QIODevice::WriteOnly) || !opaque.save(&buf, "BMP") ||
      bmp.size() <= static_cast<qsizetype>(kBmpFileHeaderSize)) {
    LOG_DEBUG("pngToDib: failed to encode image as BMP");
    return {};
  }

  return std::string(bmp.constData() + kBmpFileHeaderSize, static_cast<size_t>(bmp.size()) - kBmpFileHeaderSize);
}

} // namespace deskflow::clipboard
