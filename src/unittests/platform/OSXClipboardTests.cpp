/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 Chris Rizzitello <sithlord48@gmail.com>
 * SPDX-FileCopyrightText: (C) 2012 - 2016 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2011 Nick Bolton
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "OSXClipboardTests.h"

#include "common/ClipboardFiles.h"
#include "platform/ClipboardImageUtils.h"
#include "platform/OSXClipboard.h"
#include "platform/OSXClipboardUTF8Converter.h"

#include <QBuffer>
#include <QColor>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QTemporaryDir>

void OSXClipboardTests::open()
{
  OSXClipboard clipboard;
  QVERIFY(clipboard.open(0));
  QVERIFY(clipboard.empty());
  clipboard.close();
}

void OSXClipboardTests::singleFormat()
{
  using enum IClipboard::Format;

  OSXClipboard clipboard;
  QVERIFY(clipboard.empty());
  clipboard.add(Text, m_testString);
  QVERIFY(clipboard.has(Text));
  QCOMPARE(clipboard.get(Text), m_testString);
}

void OSXClipboardTests::formatConvert_UTF8()
{
  OSXClipboardUTF8Converter converter;
  QCOMPARE(IClipboard::Format::Text, converter.getFormat());
  QCOMPARE(converter.getOSXFormat(), CFSTR("public.utf8-plain-text"));
  QCOMPARE(converter.fromIClipboard("test data\n"), "test data\r");
  QCOMPARE(converter.toIClipboard("test data\r"), "test data\n");
}

void OSXClipboardTests::pngImageRoundTrip()
{
  using enum IClipboard::Format;

  QImage srcImg(64, 48, QImage::Format_ARGB32);
  srcImg.fill(Qt::transparent);
  for (int y = 0; y < 48; ++y) {
    for (int x = 0; x < 64; ++x) {
      if (x >= 8 && x < 56 && y >= 8 && y < 40) {
        srcImg.setPixelColor(x, y, QColor(x * 3, y * 4, 180, 220));
      }
    }
  }

  QByteArray pngBytes;
  QBuffer buf(&pngBytes);
  QVERIFY(buf.open(QIODevice::WriteOnly));
  QVERIFY(srcImg.save(&buf, "PNG"));
  const std::string pngStr(pngBytes.constData(), static_cast<size_t>(pngBytes.size()));
  QVERIFY(deskflow::clipboard::isPngData(pngStr));

  // Verify cross-platform PNG <-> Win32 DIB helper roundtrip
  const std::string dib = deskflow::clipboard::pngToDib(pngStr);
  QVERIFY(!dib.empty());
  const std::string roundTripPng = deskflow::clipboard::dibToPng(dib);
  QVERIFY(deskflow::clipboard::isPngData(roundTripPng));
  QImage decodedFromDib;
  QVERIFY(decodedFromDib.loadFromData(
      reinterpret_cast<const uchar *>(roundTripPng.data()), static_cast<int>(roundTripPng.size()), "PNG"
  ));
  QCOMPARE(decodedFromDib.size(), QSize(64, 48));

  // Verify live macOS pasteboard PNG roundtrip
  OSXClipboard clipboard;
  QVERIFY(clipboard.open(0));
  QVERIFY(clipboard.empty());
  clipboard.add(Image, pngStr);
  clipboard.close();

  QVERIFY(clipboard.open(0));
  QVERIFY(clipboard.has(Image));
  const std::string readBack = clipboard.get(Image);
  clipboard.close();

  QVERIFY(deskflow::clipboard::isPngData(readBack));
  QImage decoded;
  QVERIFY(
      decoded.loadFromData(reinterpret_cast<const uchar *>(readBack.data()), static_cast<int>(readBack.size()), "PNG")
  );
  QCOMPARE(decoded.size(), QSize(64, 48));
  QCOMPARE(decoded.pixelColor(20, 20), srcImg.pixelColor(20, 20));
  QCOMPARE(decoded.pixelColor(0, 0).alpha(), 0);
}

void OSXClipboardTests::filesRoundTrip()
{
  using deskflow::clipboard::ClipboardFiles;
  using enum IClipboard::Format;

  QTemporaryDir tempDir;
  QVERIFY(tempDir.isValid());

  const QString pdfPath = tempDir.filePath(QStringLiteral("测试文档.pdf"));
  const QString docxPath = tempDir.filePath(QStringLiteral("方案.docx"));
  const QByteArray pdfData("%PDF-1.7 macOS pasteboard file test");
  const QByteArray docxData("PK\x03\x04docx payload for pasteboard", 32);

  {
    QFile f1(pdfPath);
    QVERIFY(f1.open(QIODevice::WriteOnly));
    QCOMPARE(f1.write(pdfData), pdfData.size());
    QFile f2(docxPath);
    QVERIFY(f2.open(QIODevice::WriteOnly));
    QCOMPARE(f2.write(docxData), docxData.size());
  }

  const std::string packed = ClipboardFiles::packFiles({pdfPath, docxPath}, 1024 * 1024);
  QVERIFY(!packed.empty());

  OSXClipboard clipboard;
  QVERIFY(clipboard.open(0));
  QVERIFY(clipboard.empty());
  clipboard.add(Files, packed);
  clipboard.close();

  // Verify self-write does not trigger echo in synchronize()
  QVERIFY(!clipboard.synchronize());

  QVERIFY(clipboard.open(0));
  QVERIFY(clipboard.has(Files));
  QVERIFY(!clipboard.has(Image));
  QVERIFY(!clipboard.has(Bitmap));
  const std::string readBackPacked = clipboard.get(Files);
  clipboard.close();

  QTemporaryDir unpackDir;
  QVERIFY(unpackDir.isValid());
  const QStringList unpacked = ClipboardFiles::unpackToStaging(readBackPacked, unpackDir.path());
  QCOMPARE(unpacked.size(), 2);
  QCOMPARE(QFileInfo(unpacked.at(0)).fileName(), QStringLiteral("测试文档.pdf"));
  QCOMPARE(QFileInfo(unpacked.at(1)).fileName(), QStringLiteral("方案.docx"));

  QFile outPdf(unpacked.at(0));
  QVERIFY(outPdf.open(QIODevice::ReadOnly));
  QCOMPARE(outPdf.readAll(), pdfData);

  QFile outDocx(unpacked.at(1));
  QVERIFY(outDocx.open(QIODevice::ReadOnly));
  QCOMPARE(outDocx.readAll(), docxData);
}

QTEST_MAIN(OSXClipboardTests)
