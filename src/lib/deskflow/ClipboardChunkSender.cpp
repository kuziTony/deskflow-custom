/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/ClipboardChunkSender.h"

#include "base/IEventQueue.h"
#include "base/Log.h"
#include "deskflow/ClipboardChunk.h"
#include "io/IStream.h"

#include <QString>

#include <algorithm>
#include <memory>

ClipboardChunkSender::ClipboardChunkSender(deskflow::IStream *stream, IEventQueue *events)
    : m_stream(stream),
      m_events(events)
{
}

ClipboardChunkSender::~ClipboardChunkSender()
{
  clear();
}

void ClipboardChunkSender::clear()
{
  m_queue.clear();
  stopTimer();
}

void ClipboardChunkSender::send(ClipboardID id, uint32_t sequence, std::string data)
{
  if (m_stream == nullptr) {
    return;
  }

  // Supersede any existing transfer for the same ClipboardID.
  // ClipboardChunk::assemble cleanly resets on receiving a fresh DataStart.
  m_queue.erase(
      std::remove_if(m_queue.begin(), m_queue.end(), [id](const PendingTransfer &t) { return t.id == id; }),
      m_queue.end()
  );

  PendingTransfer transfer;
  transfer.id = id;
  transfer.sequence = sequence;
  transfer.data = std::move(data);
  m_queue.push_back(std::move(transfer));

  pump();
}

void ClipboardChunkSender::pump()
{
  if (m_stream == nullptr) {
    clear();
    return;
  }

  // Small payloads (<= kChunkSize) flush immediately if the output buffer is not backlogged.
  // Large payloads send up to kMaxOutputBacklog bytes per pump tick so mouse/keyboard/keepalive
  // frames interleave with minimal latency.
  constexpr int kMaxStepsPerTick = 4;
  int steps = 0;

  while (!m_queue.empty()) {
    PendingTransfer &front = m_queue.front();
    const bool isSmall = front.data.size() <= kChunkSize;
    if (!isSmall && steps > 0 && m_stream->getOutputSize() >= kMaxOutputBacklog) {
      break;
    }
    if (!isSmall && steps >= kMaxStepsPerTick && m_timer != nullptr) {
      break;
    }

    sendNextStep(front);
    ++steps;

    if (front.finished) {
      LOG_DEBUG("sent clipboard %d size=%zu", front.id, front.data.size());
      m_queue.pop_front();
    }

    if (!isSmall && m_stream->getOutputSize() >= kMaxOutputBacklog) {
      break;
    }
  }

  if (m_queue.empty()) {
    stopTimer();
    return;
  }

  startTimer();

  // If the event queue does not support timers (e.g. MockEventQueue in unit tests),
  // flush remaining chunks synchronously.
  if (m_timer == nullptr) {
    while (!m_queue.empty()) {
      PendingTransfer &front = m_queue.front();
      sendNextStep(front);
      if (front.finished) {
        m_queue.pop_front();
      }
    }
  }
}

void ClipboardChunkSender::sendNextStep(PendingTransfer &transfer)
{
  if (!transfer.started) {
    const std::string dataSize = QString::number(transfer.data.size()).toStdString();
    std::unique_ptr<ClipboardChunk> startMsg(ClipboardChunk::start(transfer.id, transfer.sequence, dataSize));
    ClipboardChunk::send(m_stream, startMsg.get());
    transfer.started = true;
    transfer.offset = 0;
    return;
  }

  if (transfer.offset < transfer.data.size() || (transfer.data.empty() && !transfer.sentData)) {
    const size_t remaining = transfer.data.size() - transfer.offset;
    const size_t take = std::min<size_t>(remaining, kChunkSize);
    const std::string slice(transfer.data.data() + transfer.offset, take);
    std::unique_ptr<ClipboardChunk> dataMsg(ClipboardChunk::data(transfer.id, transfer.sequence, slice));
    ClipboardChunk::send(m_stream, dataMsg.get());
    transfer.offset += take;
    transfer.sentData = true;
    return;
  }

  std::unique_ptr<ClipboardChunk> endMsg(ClipboardChunk::end(transfer.id, transfer.sequence));
  ClipboardChunk::send(m_stream, endMsg.get());
  transfer.finished = true;
}

void ClipboardChunkSender::startTimer()
{
  if (m_timer != nullptr || m_events == nullptr) {
    return;
  }
  m_timer = m_events->newTimer(kTickIntervalSec, nullptr);
  if (m_timer != nullptr) {
    m_events->addHandler(EventTypes::Timer, m_timer, [this](const auto &) { pump(); });
  }
}

void ClipboardChunkSender::stopTimer()
{
  if (m_timer != nullptr && m_events != nullptr) {
    m_events->removeHandler(EventTypes::Timer, m_timer);
    m_events->deleteTimer(m_timer);
  }
  m_timer = nullptr;
}
