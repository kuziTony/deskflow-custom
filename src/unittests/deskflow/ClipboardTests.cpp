/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 Chris Rizzitello <sithlord48@gmail.com>
 * SPDX-FileCopyrightText: (C) 2012 - 2016 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2011 Nick Bolton
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "ClipboardTests.h"

#include "common/ClipboardFiles.h"
#include "deskflow/Clipboard.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

void ClipboardTests::initTestCase()
{
  m_log.setFilter(LogLevel::Level::Verbose);
}

void ClipboardTests::basicFunction()
{
  Clipboard clipboard;

  std::string actual = clipboard.marshall();
  // seems to return "\0\0\0\0" but EXPECT_EQ can't assert this,
  // so instead, just assert that first char is '\0'.
  QCOMPARE((int)actual[0], 0);

  QVERIFY(clipboard.open(0));
  QVERIFY(clipboard.empty());
  QCOMPARE(clipboard.getTime(), 0);

  clipboard.close();

  QVERIFY(clipboard.open(1));
  QCOMPARE(clipboard.getTime(), 0);
}

void ClipboardTests::basicText()
{
  using enum IClipboard::Format;

  Clipboard clipboard;
  QVERIFY(clipboard.open(0));
  QVERIFY(!clipboard.has(Text));
  QCOMPARE(clipboard.get(Text), "");

  clipboard.add(Text, kTestString1);
  QVERIFY(clipboard.has(Text));
  QCOMPARE(clipboard.get(Text), kTestString1);

  std::string actual = clipboard.marshall();
  // string contains other data, but 8th char should be kText.
  QCOMPARE(static_cast<char>(Text), actual.at(7));
  QCOMPARE((int)actual[11], kTestString1.length());

  // // marshall closes the clipboard
  QVERIFY(clipboard.open(0));
  QVERIFY(clipboard.empty());

  clipboard.add(Text, kTestString2);
  QCOMPARE(clipboard.get(Text), kTestString2);
  clipboard.close();
}

void ClipboardTests::longerText()
{
  std::string text;
  text.append("Deskflow is Free and Open Source Software that lets you ");
  text.append("easily share your mouse and keyboard between multiple ");
  text.append("computers, where each computer has it's own display. No ");
  text.append("special hardware is required, all you need is a local area ");
  text.append("network. Deskflow is supported on Windows, Mac OS X and Linux.");

  Clipboard clipboard;
  clipboard.open(0);
  clipboard.add(IClipboard::Format::Text, text);
  clipboard.close();

  std::string actual = clipboard.marshall();

  // 4 asserts here, but that's ok because we're really just asserting 1
  // thing. the 32-bit size value is split into 4 chars. if the size is 287
  // (31 more than the 8-bit max size), the last char "rolls over" to 31
  // (this is caused by a bit-wise & on 0xff and 8-bit truncation). each
  // char before the last stores a bit-shifted version of the number, each
  // 1 more power than the last, which is done by bit-shifting [0] by 24,
  // [1] by 16, [2] by 8 ([3] is not bit-shifted).
  qInfo() << actual;
  QCOMPARE(actual[8], 0);   // 287 >> 24 = 287 / (256^3) = 0
  QCOMPARE(actual[9], 0);   // 287 >> 16 = 287 / (256^2) = 0
  QCOMPARE(actual[10], 1);  // 287 >> 8 = 287 / (256^1) = 1(.121)
  QCOMPARE(actual[11], 31); // 287 - 256 = 31
}

void ClipboardTests::htmlText()
{
  Clipboard clipboard;
  clipboard.open(0);
  clipboard.add(IClipboard::Format::HTML, kTestString1);
  clipboard.close();

  std::string actual = clipboard.marshall();

  // string contains other data, but 8th char should be kHTML.
  QCOMPARE(static_cast<int>(IClipboard::Format::HTML), static_cast<int>(actual.at(7)));
}

void ClipboardTests::dualText()
{
  Clipboard clipboard;
  clipboard.open(0);
  clipboard.add(IClipboard::Format::Text, kTestString1);
  clipboard.add(IClipboard::Format::HTML, kTestString2);
  clipboard.close();

  std::string actual = clipboard.marshall();

  // the number of formats is stored inside the first 4 chars.
  // the writeUInt32 function right-aligns numbers in 4 chars,
  // so if you right align 2, it will be "\0\0\0\2" in a string.
  // we assert that the char at the 4th index is 2 (the number of
  // formats that we've added).
  QCOMPARE((int)actual[3], 2);
}

void ClipboardTests::marshalText()
{
  Clipboard clipboard;
  clipboard.open(0);
  clipboard.add(IClipboard::Format::Text, kTestString1);
  clipboard.close();

  std::string actual = clipboard.marshall();
  // string contains other data, but should end in the string we added.
  QCOMPARE(actual.substr(12), kTestString1);
}

void ClipboardTests::unMarshalText()
{
  Clipboard clipboard;
  std::string data;
  data += (char)0;
  data += (char)0;
  data += (char)0;
  data += (char)0; // 0 formats added
  clipboard.unmarshall(data, 0);
  clipboard.open(0);

  QVERIFY(!clipboard.has(IClipboard::Format::Text));
  clipboard.close();
}

void ClipboardTests::unMarshalLongerText()
{
  Clipboard clipboard;

  std::string text;
  text.append("Deskflow is Free and Open Source Software that lets you ");
  text.append("easily share your mouse and keyboard between multiple ");
  text.append("computers, where each computer has it's own display. No ");
  text.append("special hardware is required, all you need is a local area ");
  text.append("network. Deskflow is supported on Windows, Mac OS X and Linux.");

  std::string data;
  data += (char)0;
  data += (char)0;
  data += (char)0;
  data += (char)1; // 1 format added
  data += (char)0;
  data += (char)0;
  data += (char)0;
  data += (char)IClipboard::Format::Text;
  data += (char)0;  // 287 >> 24 = 287 / (256^3) = 0
  data += (char)0;  // 287 >> 16 = 287 / (256^2) = 0
  data += (char)1;  // 287 >> 8 = 287 / (256^1) = 1(.121)
  data += (char)31; // 287 - 256 = 31
  data += text;

  clipboard.unmarshall(data, 0);
  clipboard.open(0);
  QCOMPARE(clipboard.get(IClipboard::Format::Text), text);
  clipboard.close();
}

void ClipboardTests::unMarshalTextAndHtml()
{
  Clipboard clipboard;
  std::string data;
  data += (char)0;
  data += (char)0;
  data += (char)0;
  data += (char)2; // 2 formats added
  data += (char)0;
  data += (char)0;
  data += (char)0;
  data += (char)IClipboard::Format::Text;
  data += (char)0;
  data += (char)0;
  data += (char)0;
  data += (char)14;
  data += kTestString1;
  data += (char)0;
  data += (char)0;
  data += (char)0;
  data += (char)IClipboard::Format::HTML;
  data += (char)0;
  data += (char)0;
  data += (char)0;
  data += (char)10;
  data += kTestString2;

  clipboard.unmarshall(data, 0);
  clipboard.open(0);
  QCOMPARE(clipboard.get(IClipboard::Format::Text), kTestString1);
  QCOMPARE(clipboard.get(IClipboard::Format::HTML), kTestString2);
  clipboard.close();
}

void ClipboardTests::equalClipboards()
{
  Clipboard clipboard1;
  clipboard1.open(0);
  clipboard1.add(IClipboard::Format::Text, kTestString1);
  clipboard1.close();

  Clipboard clipboard2;
  Clipboard::copy(&clipboard2, &clipboard1);

  clipboard2.open(0);
  QCOMPARE(clipboard2.get(IClipboard::Format::Text), kTestString1);
  clipboard2.close();
}

void ClipboardTests::imageFormatSuppressesBitmap()
{
  using enum IClipboard::Format;

  const std::string fakePng("\x89PNG\r\n\x1a\nfake-png-body", 21);
  const std::string fakeBmp("fake-uncompressed-bmp-data");

  Clipboard src;
  src.open(0);
  src.add(Text, kTestString1);
  src.add(Bitmap, fakeBmp);
  src.add(Image, fakePng);
  src.close();

  // Marshall should include Text + Image, suppressing redundant Bitmap
  const std::string wire = src.marshall();
  Clipboard dst;
  dst.unmarshall(wire, 0);
  dst.open(0);
  QVERIFY(dst.has(Text));
  QCOMPARE(dst.get(Text), kTestString1);
  QVERIFY(dst.has(Image));
  QCOMPARE(dst.get(Image), fakePng);
  QVERIFY(!dst.has(Bitmap));
  dst.close();

  // Legacy Bitmap-only clipboard must still marshall/unmarshall normally
  Clipboard legacySrc;
  legacySrc.open(0);
  legacySrc.add(Bitmap, fakeBmp);
  legacySrc.close();

  Clipboard legacyDst;
  legacyDst.unmarshall(legacySrc.marshall(), 0);
  legacyDst.open(0);
  QVERIFY(legacyDst.has(Bitmap));
  QCOMPARE(legacyDst.get(Bitmap), fakeBmp);
  QVERIFY(!legacyDst.has(Image));
  legacyDst.close();
}

void ClipboardTests::filesFormatSuppressesOtherFormats()
{
  using enum IClipboard::Format;

  const std::string fakeFiles("DFF1fake-file-payload");

  Clipboard src;
  src.open(0);
  src.add(Text, "report.pdf");
  src.add(Bitmap, "finder-icon-bmp");
  src.add(Image, "\x89PNG\r\n\x1a\nfinder-icon-png");
  src.add(Files, fakeFiles);
  src.close();

  Clipboard copied;
  QVERIFY(Clipboard::copy(&copied, &src));
  copied.open(0);
  QVERIFY(copied.has(Files));
  QCOMPARE(copied.get(Files), fakeFiles);
  QVERIFY(!copied.has(Text));
  QVERIFY(!copied.has(Bitmap));
  QVERIFY(!copied.has(Image));
  copied.close();

  Clipboard unmarshalled;
  unmarshalled.unmarshall(src.marshall(), 0);
  unmarshalled.open(0);
  QVERIFY(unmarshalled.has(Files));
  QCOMPARE(unmarshalled.get(Files), fakeFiles);
  QVERIFY(!unmarshalled.has(Text));
  QVERIFY(!unmarshalled.has(Bitmap));
  QVERIFY(!unmarshalled.has(Image));
  unmarshalled.close();
}

void ClipboardTests::clipboardFilesPackUnpackAndSecurity()
{
  using deskflow::clipboard::ClipboardFiles;
  using deskflow::clipboard::FileEntry;

  QTemporaryDir srcDir;
  QTemporaryDir stageDir;
  QVERIFY(srcDir.isValid());
  QVERIFY(stageDir.isValid());

  const QString pdfPath = srcDir.filePath(QStringLiteral("项目报告.pdf"));
  const QString docxPath = srcDir.filePath(QStringLiteral("合同.docx"));
  const QString subDirPath = srcDir.filePath(QStringLiteral("附件目录"));
  QVERIFY(QDir().mkpath(subDirPath));
  const QString nestedPath = QDir(subDirPath).filePath(QStringLiteral("预算表.xlsx"));

  const QByteArray pdfBytes("%PDF-1.7 sample pdf content 1234567890");
  const QByteArray docxBytes("PK\x03\x04sample docx archive content", 31);
  const QByteArray xlsxBytes("PK\x03\x04sample xlsx archive content", 31);

  auto writeBytes = [](const QString &path, const QByteArray &bytes) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
      return false;
    }
    return f.write(bytes) == bytes.size();
  };
  QVERIFY(writeBytes(pdfPath, pdfBytes));
  QVERIFY(writeBytes(docxPath, docxBytes));
  QVERIFY(writeBytes(nestedPath, xlsxBytes));

  const QStringList inputPaths{pdfPath, docxPath, subDirPath};
  QVERIFY(ClipboardFiles::hasValidLocalPaths(inputPaths));

  // Limit enforcement: tiny maxBytes should abort without packing
  QVERIFY(ClipboardFiles::packFiles(inputPaths, 16).empty());

  const std::string packed = ClipboardFiles::packFiles(inputPaths, 1024 * 1024);
  QVERIFY(!packed.empty());

  const QStringList stagedTop = ClipboardFiles::unpackToStaging(packed, stageDir.path());
  QCOMPARE(stagedTop.size(), 3);
  QCOMPARE(QFileInfo(stagedTop.at(0)).fileName(), QStringLiteral("项目报告.pdf"));
  QCOMPARE(QFileInfo(stagedTop.at(1)).fileName(), QStringLiteral("合同.docx"));
  QCOMPARE(QFileInfo(stagedTop.at(2)).fileName(), QStringLiteral("附件目录"));

  QFile outPdf(stagedTop.at(0));
  QVERIFY(outPdf.open(QIODevice::ReadOnly));
  QCOMPARE(outPdf.readAll(), pdfBytes);

  QFile outDocx(stagedTop.at(1));
  QVERIFY(outDocx.open(QIODevice::ReadOnly));
  QCOMPARE(outDocx.readAll(), docxBytes);

  QFile outXlsx(QDir(stagedTop.at(2)).filePath(QStringLiteral("预算表.xlsx")));
  QVERIFY(outXlsx.open(QIODevice::ReadOnly));
  QCOMPARE(outXlsx.readAll(), xlsxBytes);

  // Path traversal defense: craft a raw DFF1 payload containing "../escape.txt"
  std::string malicious;
  malicious.append("DFF1", 4);
  malicious.append("\x00\x00\x00\x01", 4); // 1 entry
  malicious.push_back('\x00');             // regular file
  const std::string badPath = "../escape.txt";
  malicious.push_back(0);
  malicious.push_back(0);
  malicious.push_back(0);
  malicious.push_back(static_cast<char>(badPath.size()));
  malicious.append(badPath);
  malicious.append("\x00\x00\x00\x00\x00\x00\x00\x04", 8);
  malicious.append("evil", 4);

  QList<FileEntry> decoded;
  QVERIFY(!ClipboardFiles::decodeEntries(malicious, decoded));
  QVERIFY(ClipboardFiles::unpackToStaging(malicious, stageDir.path()).isEmpty());
}

QTEST_MAIN(ClipboardTests)
