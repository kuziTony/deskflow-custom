/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "platform/OSXClipboardPasteboard.h"

#include "base/Log.h"
#include "common/ClipboardFiles.h"
#include "platform/ClipboardImageUtils.h"

#import <Cocoa/Cocoa.h>

#include <QBuffer>
#include <QByteArray>
#include <QImage>
#include <QString>
#include <QStringList>

namespace deskflow::platform {

namespace {

QStringList extractLocalFilePaths(NSPasteboard *pboard)
{
  QStringList paths;
  if (pboard == nil) {
    return paths;
  }

  NSDictionary *options = @{NSPasteboardURLReadingFileURLsOnlyKey : @YES};
  NSArray *urls = [pboard readObjectsForClasses:@[ [NSURL class] ] options:options];
  for (id obj in urls) {
    if (![obj isKindOfClass:[NSURL class]]) {
      continue;
    }
    NSURL *fileUrl = [(NSURL *)obj filePathURL];
    if (fileUrl == nil) {
      fileUrl = (NSURL *)obj;
    }
    NSString *nsPath = [fileUrl path];
    if (nsPath != nil && [nsPath length] > 0) {
      paths.append(QString::fromUtf8([nsPath UTF8String]));
    }
  }

  if (paths.isEmpty()) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    id plist = [pboard propertyListForType:NSFilenamesPboardType];
#pragma clang diagnostic pop
    if ([plist isKindOfClass:[NSArray class]]) {
      for (id item in (NSArray *)plist) {
        if ([item isKindOfClass:[NSString class]]) {
          NSString *nsPath = (NSString *)item;
          if ([nsPath length] > 0) {
            paths.append(QString::fromUtf8([nsPath UTF8String]));
          }
        }
      }
    }
  }

  return paths;
}

std::string encodeBitmapRepToPng(NSBitmapImageRep *rep)
{
  if (rep == nil) {
    return {};
  }
  NSData *pngData = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
  if (pngData == nil || [pngData length] == 0) {
    return {};
  }
  return std::string(static_cast<const char *>([pngData bytes]), static_cast<size_t>([pngData length]));
}

NSBitmapImageRep *pickLargestBitmapRep(NSArray<NSImageRep *> *reps)
{
  NSBitmapImageRep *best = nil;
  NSInteger bestArea = 0;
  for (NSImageRep *rep in reps) {
    if ([rep isKindOfClass:[NSBitmapImageRep class]]) {
      auto *bitmapRep = static_cast<NSBitmapImageRep *>(rep);
      const NSInteger area = bitmapRep.pixelsWide * bitmapRep.pixelsHigh;
      if (best == nil || area > bestArea) {
        best = bitmapRep;
        bestArea = area;
      }
    }
  }
  return best;
}

std::string decodeViaQImageToPng(NSData *rawData)
{
  if (rawData == nil || [rawData length] == 0) {
    return {};
  }
  QImage image;
  if (!image.loadFromData(static_cast<const uchar *>([rawData bytes]), static_cast<int>([rawData length])) ||
      image.isNull()) {
    return {};
  }
  QByteArray png;
  QBuffer buf(&png);
  if (!buf.open(QIODevice::WriteOnly) || !image.save(&buf, "PNG")) {
    return {};
  }
  return std::string(png.constData(), static_cast<size_t>(png.size()));
}

} // namespace

long osxPasteboardChangeCount()
{
  @autoreleasepool {
    return static_cast<long>([[NSPasteboard generalPasteboard] changeCount]);
  }
}

bool osxPasteboardHasFiles()
{
  @autoreleasepool {
    const QStringList paths = extractLocalFilePaths([NSPasteboard generalPasteboard]);
    return clipboard::ClipboardFiles::hasValidLocalPaths(paths);
  }
}

std::string osxPasteboardReadFiles()
{
  @autoreleasepool {
    const QStringList paths = extractLocalFilePaths([NSPasteboard generalPasteboard]);
    return clipboard::ClipboardFiles::packFiles(paths);
  }
}

bool osxPasteboardWriteFiles(const std::string &payload)
{
  @autoreleasepool {
    const QStringList stagedPaths = clipboard::ClipboardFiles::unpackToStaging(payload);
    if (stagedPaths.isEmpty()) {
      LOG_WARN("osxPasteboardWriteFiles: failed to unpack clipboard files");
      return false;
    }

    NSMutableArray<NSURL *> *urls = [NSMutableArray arrayWithCapacity:static_cast<NSUInteger>(stagedPaths.size())];
    for (const QString &path : stagedPaths) {
      const QByteArray utf8 = path.toUtf8();
      NSString *nsPath = [[NSString alloc] initWithBytes:utf8.constData()
                                                  length:static_cast<NSUInteger>(utf8.size())
                                                encoding:NSUTF8StringEncoding];
      if (nsPath != nil) {
        NSURL *url = [NSURL fileURLWithPath:nsPath];
        if (url != nil) {
          [urls addObject:url];
        }
      }
    }

    if ([urls count] == 0) {
      return false;
    }

    NSPasteboard *pboard = [NSPasteboard generalPasteboard];
    [pboard clearContents];
    const BOOL ok = [pboard writeObjects:urls];
    LOG_DEBUG("osxPasteboardWriteFiles: wrote %lu file URL(s) (ok=%d)", static_cast<unsigned long>([urls count]), ok);
    return ok == YES;
  }
}

bool osxPasteboardHasImage()
{
  @autoreleasepool {
    NSPasteboard *pboard = [NSPasteboard generalPasteboard];
    if (pboard == nil) {
      return false;
    }
    if (clipboard::ClipboardFiles::hasValidLocalPaths(extractLocalFilePaths(pboard))) {
      return false;
    }

    NSArray<NSPasteboardType> *imageTypes = @[
      NSPasteboardTypePNG,
      NSPasteboardTypeTIFF,
      @"public.jpeg",
      @"org.webmproject.webp",
      @"com.compuserve.gif",
      @"com.microsoft.bmp",
    ];
    if ([pboard availableTypeFromArray:imageTypes] != nil) {
      return true;
    }

    for (NSPasteboardItem *item in [pboard pasteboardItems]) {
      if ([item availableTypeFromArray:imageTypes] != nil) {
        return true;
      }
    }

    return [NSBitmapImageRep canInitWithPasteboard:pboard] == YES;
  }
}

std::string osxPasteboardReadImageAsPng()
{
  @autoreleasepool {
    NSPasteboard *pboard = [NSPasteboard generalPasteboard];
    if (pboard == nil || clipboard::ClipboardFiles::hasValidLocalPaths(extractLocalFilePaths(pboard))) {
      return {};
    }

    // Fast path: direct PNG bytes already on the pasteboard (0 ms re-encode)
    for (NSPasteboardItem *item in [pboard pasteboardItems]) {
      NSData *pngData = [item dataForType:NSPasteboardTypePNG];
      if (pngData != nil && [pngData length] > 8) {
        std::string_view view(static_cast<const char *>([pngData bytes]), static_cast<size_t>([pngData length]));
        if (clipboard::isPngData(view)) {
          return std::string(view);
        }
      }
    }

    // Try direct encoded image flavors across all pasteboard items
    NSArray<NSPasteboardType> *fallbackTypes = @[
      NSPasteboardTypeTIFF,
      @"public.jpeg",
      @"com.microsoft.bmp",
      @"org.webmproject.webp",
      @"com.compuserve.gif",
    ];
    for (NSPasteboardType type in fallbackTypes) {
      for (NSPasteboardItem *item in [pboard pasteboardItems]) {
        NSData *raw = [item dataForType:type];
        if (raw == nil || [raw length] == 0) {
          continue;
        }
        NSArray<NSImageRep *> *reps = [NSBitmapImageRep imageRepsWithData:raw];
        if (NSBitmapImageRep *best = pickLargestBitmapRep(reps); best != nil) {
          std::string png = encodeBitmapRepToPng(best);
          if (!png.empty()) {
            return png;
          }
        }
        std::string qPng = decodeViaQImageToPng(raw);
        if (!qPng.empty()) {
          return qPng;
        }
      }
    }

    // Final Cocoa NSImage fallback (preserves highest-res bitmap rep for Retina images)
    NSImage *image = [[NSImage alloc] initWithPasteboard:pboard];
    if (image != nil) {
      NSData *tiffData = [image TIFFRepresentation];
      if (tiffData != nil) {
        NSArray<NSImageRep *> *reps = [NSBitmapImageRep imageRepsWithData:tiffData];
        if (NSBitmapImageRep *best = pickLargestBitmapRep(reps); best != nil) {
          return encodeBitmapRepToPng(best);
        }
      }
    }

    return {};
  }
}

bool osxPasteboardWritePngImage(PasteboardRef carbonBoard, const std::string &pngBytes)
{
  if (carbonBoard == nullptr || !clipboard::isPngData(pngBytes)) {
    return false;
  }

  @autoreleasepool {
    CFDataRef pngRef = CFDataCreate(
        kCFAllocatorDefault, reinterpret_cast<const UInt8 *>(pngBytes.data()), static_cast<CFIndex>(pngBytes.size())
    );
    if (pngRef == nullptr) {
      return false;
    }

    const OSStatus pngErr = PasteboardPutItemFlavor(
        carbonBoard, reinterpret_cast<PasteboardItemID>(1), CFSTR("public.png"), pngRef, kPasteboardFlavorNoFlags
    );
    CFRelease(pngRef);

    // Also provide public.tiff for legacy Cocoa/Carbon apps
    NSData *nsPng = [NSData dataWithBytes:pngBytes.data() length:static_cast<NSUInteger>(pngBytes.size())];
    NSBitmapImageRep *rep = [NSBitmapImageRep imageRepWithData:nsPng];
    if (rep != nil) {
      NSData *tiffData = [rep TIFFRepresentation];
      if (tiffData != nil && [tiffData length] > 0) {
        CFDataRef tiffRef = CFDataCreate(
            kCFAllocatorDefault, static_cast<const UInt8 *>([tiffData bytes]), static_cast<CFIndex>([tiffData length])
        );
        if (tiffRef != nullptr) {
          PasteboardPutItemFlavor(
              carbonBoard, reinterpret_cast<PasteboardItemID>(1), CFSTR("public.tiff"), tiffRef,
              kPasteboardFlavorNoFlags
          );
          CFRelease(tiffRef);
        }
      }
    }

    return pngErr == noErr;
  }
}

} // namespace deskflow::platform
