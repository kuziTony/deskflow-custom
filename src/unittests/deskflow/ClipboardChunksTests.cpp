/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 Chris Rizzitello <sithlord48@gmail.com>
 * SPDX-FileCopyrightText: (C) 2015 - 2016 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "ClipboardChunksTests.h"

#include "MockEventQueue.h"
#include "deskflow/ClipboardChunk.h"
#include "deskflow/ClipboardChunkSender.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/ProtocolUtil.h"
#include "io/IStream.h"

#include <algorithm>
#include <cstring>
#include <deque>

namespace {

class MemoryStream : public deskflow::IStream
{
public:
  void push(const std::string &bytes)
  {
    m_queue.push_back(bytes);
  }

  void close() override
  {
    m_queue.clear();
    m_inputShutdown = true;
  }

  uint32_t read(void *buffer, uint32_t n) override
  {
    if (m_inputShutdown || m_queue.empty() || n == 0) {
      return 0;
    }

    auto &front = m_queue.front();
    const size_t take = std::min(static_cast<size_t>(n), front.size());
    if (buffer != nullptr) {
      std::memcpy(buffer, front.data(), take);
    }

    front.erase(0, take);
    if (front.empty()) {
      m_queue.pop_front();
    }

    return static_cast<uint32_t>(take);
  }

  void write(const void *, uint32_t) override
  {
  }

  void flush() override
  {
  }

  void shutdownInput() override
  {
    close();
  }

  void shutdownOutput() override
  {
  }

  void *getEventTarget() const override
  {
    return const_cast<MemoryStream *>(this);
  }

  bool isReady() const override
  {
    return !m_inputShutdown && !m_queue.empty();
  }

  uint32_t getSize() const override
  {
    size_t total = 0;
    for (const auto &chunk : m_queue) {
      total += chunk.size();
    }
    return static_cast<uint32_t>(std::min<size_t>(total, UINT32_MAX));
  }

private:
  std::deque<std::string> m_queue;
  bool m_inputShutdown = false;
};

class BufferWriteStream : public deskflow::IStream
{
public:
  const std::string &str() const
  {
    return m_buffer;
  }

  void close() override
  {
    m_outputShutdown = true;
  }

  uint32_t read(void *, uint32_t) override
  {
    return 0;
  }

  void write(const void *buffer, uint32_t n) override
  {
    if (!m_outputShutdown && n != 0) {
      m_buffer.append(static_cast<const char *>(buffer), n);
    }
  }

  void flush() override
  {
  }

  void shutdownInput() override
  {
  }

  void shutdownOutput() override
  {
    m_outputShutdown = true;
  }

  void *getEventTarget() const override
  {
    return const_cast<BufferWriteStream *>(this);
  }

  bool isReady() const override
  {
    return false;
  }

  uint32_t getSize() const override
  {
    return 0;
  }

private:
  std::string m_buffer;
  bool m_outputShutdown = false;
};

std::string encodeClipboardMsg(ClipboardID id, uint32_t seq, uint8_t mark, const std::string &data)
{
  BufferWriteStream stream;
  auto payload = data;
  ProtocolUtil::writef(&stream, kMsgDClipboard + 4, id, seq, mark, &payload);
  return stream.str();
}

} // namespace

void ClipboardChunksTests::initTestCase()
{
  m_log.setFilter(LogLevel::Level::Debug);
}

void ClipboardChunksTests::startFormatData()
{
  ClipboardID id = 0;
  uint32_t sequence = 0;
  std::string mockDataSize("10");
  ClipboardChunk *chunk = ClipboardChunk::start(id, sequence, mockDataSize);
  uint32_t temp_m_chunk;
  memcpy(&temp_m_chunk, &(chunk->m_chunk[1]), 4);

  QCOMPARE(chunk->m_chunk[0], id);
  QCOMPARE(temp_m_chunk, sequence);
  QCOMPARE(chunk->m_chunk[5], ChunkType::DataStart);
  QCOMPARE(chunk->m_chunk[6], '1');
  QCOMPARE(chunk->m_chunk[7], '0');
  QCOMPARE(chunk->m_chunk[8], '\0');
  delete chunk;
}

void ClipboardChunksTests::formatDataChunk()
{
  ClipboardID id = 0;
  uint32_t sequence = 1;
  uint32_t temp_m_chunk;
  std::string mockData("mock data");
  ClipboardChunk *chunk = ClipboardChunk::data(id, sequence, mockData);
  memcpy(&temp_m_chunk, &chunk->m_chunk[1], 4);

  QCOMPARE(chunk->m_chunk[0], id);
  QCOMPARE(temp_m_chunk, sequence);
  QCOMPARE(chunk->m_chunk[5], ChunkType::DataChunk);
  QCOMPARE(chunk->m_chunk[6], 'm');
  QCOMPARE(chunk->m_chunk[7], 'o');
  QCOMPARE(chunk->m_chunk[8], 'c');
  QCOMPARE(chunk->m_chunk[9], 'k');
  QCOMPARE(chunk->m_chunk[10], ' ');
  QCOMPARE(chunk->m_chunk[11], 'd');
  QCOMPARE(chunk->m_chunk[12], 'a');
  QCOMPARE(chunk->m_chunk[13], 't');
  QCOMPARE(chunk->m_chunk[14], 'a');
  QCOMPARE(chunk->m_chunk[15], '\0');

  delete chunk;
}

void ClipboardChunksTests::endFormatData()
{
  ClipboardID id = 1;
  uint32_t sequence = 1;
  uint32_t temp_m_chunk;
  ClipboardChunk *chunk = ClipboardChunk::end(id, sequence);
  memcpy(&temp_m_chunk, &chunk->m_chunk[1], 4);

  QCOMPARE(chunk->m_chunk[0], id);
  QCOMPARE(temp_m_chunk, sequence);
  QCOMPARE(chunk->m_chunk[5], ChunkType::DataEnd);
  QCOMPARE(chunk->m_chunk[6], '\0');

  delete chunk;
}

void ClipboardChunksTests::assembleAllowsDataAtExpectedSizeAndLimit()
{
  MemoryStream stream;
  stream.push(encodeClipboardMsg(0, 7, ChunkType::DataStart, "4"));
  stream.push(encodeClipboardMsg(0, 7, ChunkType::DataChunk, "AB"));
  stream.push(encodeClipboardMsg(0, 7, ChunkType::DataChunk, "CD"));
  stream.push(encodeClipboardMsg(0, 7, ChunkType::DataEnd, ""));

  std::string cached;
  ClipboardID id = kClipboardEnd;
  uint32_t seq = 0;
  ClipboardChunkAssemblyState state;

  QCOMPARE(ClipboardChunk::assemble(&stream, cached, id, seq, state, 4), TransferState::Started);
  QCOMPARE(ClipboardChunk::assemble(&stream, cached, id, seq, state, 4), TransferState::InProgress);
  QCOMPARE(ClipboardChunk::assemble(&stream, cached, id, seq, state, 4), TransferState::InProgress);
  QCOMPARE(ClipboardChunk::assemble(&stream, cached, id, seq, state, 4), TransferState::Finished);

  QCOMPARE(cached, std::string("ABCD"));
  QCOMPARE(id, static_cast<ClipboardID>(0));
  QCOMPARE(seq, static_cast<uint32_t>(7));
  QCOMPARE(ClipboardChunk::getExpectedSize(state), static_cast<size_t>(4));
  QVERIFY(!state.active);
}

void ClipboardChunksTests::assembleRejectsDataBeyondExpectedSize()
{
  MemoryStream stream;
  stream.push(encodeClipboardMsg(0, 7, ChunkType::DataStart, "1"));
  stream.push(encodeClipboardMsg(0, 7, ChunkType::DataChunk, "AA"));

  std::string cached;
  ClipboardID id = kClipboardEnd;
  uint32_t seq = 0;
  ClipboardChunkAssemblyState state;

  QCOMPARE(ClipboardChunk::assemble(&stream, cached, id, seq, state, 1024), TransferState::Started);
  QCOMPARE(ClipboardChunk::assemble(&stream, cached, id, seq, state, 1024), TransferState::Error);
  QVERIFY(cached.empty());
  QCOMPARE(ClipboardChunk::getExpectedSize(state), static_cast<size_t>(0));
  QVERIFY(!state.active);
}

void ClipboardChunksTests::assembleRefusesExpectedSizeBeyondLimit()
{
  MemoryStream stream;
  stream.push(encodeClipboardMsg(0, 7, ChunkType::DataStart, "8"));

  std::string cached;
  ClipboardID id = kClipboardEnd;
  uint32_t seq = 0;
  ClipboardChunkAssemblyState state;

  QCOMPARE(ClipboardChunk::assemble(&stream, cached, id, seq, state, 4), TransferState::Oversize);
  QVERIFY(cached.empty());
}

void ClipboardChunksTests::assembleDiscardsOversizeTransferThenAcceptsNext()
{
  MemoryStream stream;
  stream.push(encodeClipboardMsg(0, 7, ChunkType::DataStart, "8"));
  stream.push(encodeClipboardMsg(0, 7, ChunkType::DataChunk, "ABCD"));
  stream.push(encodeClipboardMsg(0, 7, ChunkType::DataChunk, "EFGH"));
  stream.push(encodeClipboardMsg(0, 7, ChunkType::DataEnd, ""));
  stream.push(encodeClipboardMsg(0, 8, ChunkType::DataStart, "4"));
  stream.push(encodeClipboardMsg(0, 8, ChunkType::DataChunk, "WXYZ"));
  stream.push(encodeClipboardMsg(0, 8, ChunkType::DataEnd, ""));

  std::string cached;
  ClipboardID id = kClipboardEnd;
  uint32_t seq = 0;
  ClipboardChunkAssemblyState state;

  QCOMPARE(ClipboardChunk::assemble(&stream, cached, id, seq, state, 4), TransferState::Oversize);
  QCOMPARE(ClipboardChunk::assemble(&stream, cached, id, seq, state, 4), TransferState::Oversize);
  QCOMPARE(ClipboardChunk::assemble(&stream, cached, id, seq, state, 4), TransferState::Oversize);
  QVERIFY(cached.empty());
  QCOMPARE(ClipboardChunk::assemble(&stream, cached, id, seq, state, 4), TransferState::Oversize);
  QVERIFY(cached.empty());
  QVERIFY(!state.active);

  QCOMPARE(ClipboardChunk::assemble(&stream, cached, id, seq, state, 4), TransferState::Started);
  QCOMPARE(ClipboardChunk::assemble(&stream, cached, id, seq, state, 4), TransferState::InProgress);
  QCOMPARE(ClipboardChunk::assemble(&stream, cached, id, seq, state, 4), TransferState::Finished);
  QCOMPARE(cached, std::string("WXYZ"));
  QCOMPARE(seq, static_cast<uint32_t>(8));
}

void ClipboardChunksTests::assembleAcceptsStartDuringOversizeTransfer()
{
  MemoryStream stream;
  stream.push(encodeClipboardMsg(0, 7, ChunkType::DataStart, "8"));
  stream.push(encodeClipboardMsg(0, 7, ChunkType::DataChunk, "ABCD"));
  stream.push(encodeClipboardMsg(0, 8, ChunkType::DataStart, "4"));
  stream.push(encodeClipboardMsg(0, 8, ChunkType::DataChunk, "WXYZ"));
  stream.push(encodeClipboardMsg(0, 8, ChunkType::DataEnd, ""));

  std::string cached;
  ClipboardID id = kClipboardEnd;
  uint32_t seq = 0;
  ClipboardChunkAssemblyState state;

  QCOMPARE(ClipboardChunk::assemble(&stream, cached, id, seq, state, 4), TransferState::Oversize);
  QCOMPARE(ClipboardChunk::assemble(&stream, cached, id, seq, state, 4), TransferState::Oversize);
  QCOMPARE(ClipboardChunk::assemble(&stream, cached, id, seq, state, 4), TransferState::Started);
  QCOMPARE(ClipboardChunk::assemble(&stream, cached, id, seq, state, 4), TransferState::InProgress);
  QCOMPARE(ClipboardChunk::assemble(&stream, cached, id, seq, state, 4), TransferState::Finished);
  QCOMPARE(cached, std::string("WXYZ"));
}

void ClipboardChunksTests::pacedSenderStreamsMultiChunkPayload()
{
  // Create a 400 KiB payload spanning multiple 128 KiB chunks
  std::string payload(400 * 1024, '\0');
  for (size_t i = 0; i < payload.size(); ++i) {
    payload[i] = static_cast<char>((i * 31 + 17) & 0xff);
  }

  BufferWriteStream writeStream;
  MockEventQueue events;
  ClipboardChunkSender sender(&writeStream, &events);
  sender.send(0, 7, payload);
  QVERIFY(!sender.hasPending());

  MemoryStream readStream;
  readStream.push(writeStream.str());

  ClipboardChunkAssemblyState state;
  std::string assembled;
  ClipboardID id = 99;
  uint32_t seq = 0;
  int chunkCount = 0;
  TransferState lastState = TransferState::Error;

  while (readStream.isReady()) {
    char code[4] = {};
    QCOMPARE(readStream.read(code, 4), 4u);
    QCOMPARE(std::memcmp(code, "DCLP", 4), 0);
    lastState = ClipboardChunk::assemble(&readStream, assembled, id, seq, state, 1024 * 1024);
    if (lastState == TransferState::InProgress) {
      ++chunkCount;
    }
  }

  QCOMPARE(lastState, TransferState::Finished);
  QCOMPARE(id, static_cast<ClipboardID>(0));
  QCOMPARE(seq, 7u);
  QVERIFY(chunkCount >= 4);
  QCOMPARE(assembled, payload);
}

void ClipboardChunksTests::pacedSenderSupersedesInFlightTransfer()
{
  class PacedTimerEventQueue : public MockEventQueue
  {
  public:
    EventQueueTimer *newTimer(double, void *) override
    {
      return reinterpret_cast<EventQueueTimer *>(0x1);
    }
  };

  class BackpressuredWriteStream : public BufferWriteStream
  {
  public:
    uint32_t getOutputSize() const override
    {
      return simulatedBacklog;
    }

    uint32_t simulatedBacklog = 0;
  };

  BackpressuredWriteStream writeStream;
  writeStream.simulatedBacklog = ClipboardChunkSender::kMaxOutputBacklog;
  PacedTimerEventQueue events;
  ClipboardChunkSender sender(&writeStream, &events);

  std::string oldPayload(300 * 1024, 'A');
  std::string newPayload(200 * 1024, 'B');

  // Start old transfer while backpressured: should pause mid-flight
  sender.send(0, 1, oldPayload);
  QVERIFY(sender.hasPending());

  // Supersede with new transfer on the same ClipboardID and relieve backpressure
  writeStream.simulatedBacklog = 0;
  sender.send(0, 2, newPayload);
  while (sender.hasPending()) {
    sender.pump();
  }

  MemoryStream readStream;
  readStream.push(writeStream.str());

  ClipboardChunkAssemblyState state;
  std::string assembled;
  ClipboardID id = 99;
  uint32_t seq = 0;
  TransferState lastState = TransferState::Error;

  while (readStream.isReady()) {
    char code[4] = {};
    QCOMPARE(readStream.read(code, 4), 4u);
    QCOMPARE(std::memcmp(code, "DCLP", 4), 0);
    lastState = ClipboardChunk::assemble(&readStream, assembled, id, seq, state, 1024 * 1024);
  }

  QCOMPARE(lastState, TransferState::Finished);
  QCOMPARE(seq, 2u);
  QCOMPARE(assembled, newPayload);
}

QTEST_MAIN(ClipboardChunksTests)
