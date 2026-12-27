/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2012 - 2016 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2004 Chris Schoeneman
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/IClipboard.h"

#include "base/Log.h"

#include <assert.h>
#include <limits>
#include <vector>

//
// IClipboard
//

void IClipboard::unmarshall(IClipboard *clipboard, const std::string_view &data, Time time)
{
  assert(clipboard != nullptr);

  const char *index = data.data();
  const char *const end = index + data.size();

  if (clipboard->open(time)) {
    // clear existing data
    clipboard->empty();

    if (end - index < 4) {
      LOG_ERR("clipboard unmarshall: truncated header");
      clipboard->close();
      return;
    }
    // read the number of formats
    const uint32_t numFormats = readUInt32(index);
    index += 4;

    // read each format
    for (uint32_t i = 0; i < numFormats; ++i) {
      // need 8 bytes for format id + payload size
      if (end - index < 8) {
        LOG_ERR("clipboard unmarshall: truncated format header at %u/%u", i, numFormats);
        break;
      }
      // get the format id
      auto format = static_cast<IClipboard::Format>(readUInt32(index));
      index += 4;

      // get the size of the format data
      uint32_t size = readUInt32(index);
      index += 4;

      // peer-supplied size must not exceed remaining buffer
      if (size > static_cast<uint32_t>(end - index)) {
        LOG_ERR("clipboard unmarshall: payload size %u exceeds remaining %zd", size, end - index);
        break;
      }

      // save the data if it's a known format.  if either the client
      // or server supports more clipboard formats than the other
      // then one of them will get a format >= TotalFormats here.
      if (format < IClipboard::Format::TotalFormats) {
        clipboard->add(format, std::string(index, size));
      }
      index += size;
    }

    // done
    clipboard->close();
  }
}

std::string IClipboard::marshall(const IClipboard *clipboard)
{
  // return data format:
  // 4 bytes => number of formats included
  // 4 bytes => format enum
  // 4 bytes => clipboard data size n
  // n bytes => clipboard data
  // back to the second 4 bytes if there is another format

  assert(clipboard != nullptr);

  std::string data;
  static const auto totalClipboardFormats = static_cast<size_t>(Format::TotalFormats);
  std::vector<std::string> formatData(totalClipboardFormats);
  std::vector<bool> includeFormat(totalClipboardFormats, false);

  // FIXME -- use current time
  if (clipboard->open(0)) {
    const auto filesIdx = static_cast<size_t>(Format::Files);
    const auto imageIdx = static_cast<size_t>(Format::Image);
    const auto bitmapIdx = static_cast<size_t>(Format::Bitmap);

    if (clipboard->has(Format::Files)) {
      formatData[filesIdx] = clipboard->get(Format::Files);
      if (!formatData[filesIdx].empty()) {
        includeFormat[filesIdx] = true;
      }
    } else {
      bool hasValidImage = false;
      if (clipboard->has(Format::Image)) {
        formatData[imageIdx] = clipboard->get(Format::Image);
        hasValidImage = !formatData[imageIdx].empty();
        includeFormat[imageIdx] = hasValidImage;
      }

      for (size_t format = 0; format != totalClipboardFormats; ++format) {
        if (format == filesIdx || format == imageIdx) {
          continue;
        }
        if (format == bitmapIdx && hasValidImage) {
          continue;
        }
        const auto eFormat = static_cast<IClipboard::Format>(format);
        if (clipboard->has(eFormat)) {
          formatData[format] = clipboard->get(eFormat);
          includeFormat[format] = true;
        }
      }
    }

    // compute size of marshalled data with 64-bit overflow check
    uint64_t size = 4;
    uint32_t numFormats = 0;
    bool overflow = false;
    for (size_t format = 0; format != totalClipboardFormats; ++format) {
      if (includeFormat[format]) {
        const uint64_t payloadSize = formatData[format].size();
        if (payloadSize > std::numeric_limits<uint32_t>::max() - 8ULL ||
            size > std::numeric_limits<uint32_t>::max() - (8ULL + payloadSize)) {
          overflow = true;
          break;
        }
        ++numFormats;
        size += 8ULL + payloadSize;
      }
    }

    if (overflow) {
      LOG_ERR("clipboard marshall: payload exceeds 32-bit protocol limit");
      writeUInt32(&data, 0);
    } else {
      // allocate space
      data.reserve(static_cast<size_t>(size));

      // marshall the data
      writeUInt32(&data, numFormats);
      for (size_t format = 0; format != totalClipboardFormats; ++format) {
        if (includeFormat[format]) {
          writeUInt32(&data, static_cast<uint32_t>(format));
          writeUInt32(&data, static_cast<uint32_t>(formatData[format].size()));
          data += formatData[format];
        }
      }
    }
    clipboard->close();
  }

  return data;
}

bool IClipboard::copy(IClipboard *dst, const IClipboard *src)
{
  assert(dst != nullptr);
  assert(src != nullptr);

  return copy(dst, src, src->getTime());
}

bool IClipboard::copy(IClipboard *dst, const IClipboard *src, Time time)
{
  assert(dst != nullptr);
  assert(src != nullptr);

  bool success = false;
  if (src->open(time)) {
    if (dst->open(time)) {
      if (dst->empty()) {
        if (src->has(Format::Files)) {
          const std::string filesData = src->get(Format::Files);
          if (!filesData.empty()) {
            dst->add(Format::Files, filesData);
          }
        } else {
          bool hasValidImage = false;
          if (src->has(Format::Image)) {
            const std::string imageData = src->get(Format::Image);
            if (!imageData.empty()) {
              dst->add(Format::Image, imageData);
              hasValidImage = true;
            }
          }
          for (int32_t format = 0; format != static_cast<int>(Format::TotalFormats); ++format) {
            const auto eFormat = static_cast<IClipboard::Format>(format);
            if (eFormat == Format::Files || eFormat == Format::Image) {
              continue;
            }
            if (eFormat == Format::Bitmap && hasValidImage) {
              continue;
            }
            if (src->has(eFormat)) {
              dst->add(eFormat, src->get(eFormat));
            }
          }
        }
        success = true;
      }
      dst->close();
    }
    src->close();
  }

  return success;
}

uint32_t IClipboard::readUInt32(const char *buf)
{
  const auto *ubuf = reinterpret_cast<const unsigned char *>(buf);
  return (static_cast<uint32_t>(ubuf[0]) << 24) | (static_cast<uint32_t>(ubuf[1]) << 16) |
         (static_cast<uint32_t>(ubuf[2]) << 8) | static_cast<uint32_t>(ubuf[3]);
}

void IClipboard::writeUInt32(std::string *buf, uint32_t v)
{
  *buf += static_cast<uint8_t>((v >> 24) & 0xff);
  *buf += static_cast<uint8_t>((v >> 16) & 0xff);
  *buf += static_cast<uint8_t>((v >> 8) & 0xff);
  *buf += static_cast<uint8_t>(v & 0xff);
}
