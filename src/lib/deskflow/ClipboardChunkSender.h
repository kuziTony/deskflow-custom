/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/ClipboardTypes.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>

class EventQueueTimer;
class IEventQueue;

namespace deskflow {
class IStream;
}

//! Backpressure-paced sender for large clipboard payloads (images & files)
class ClipboardChunkSender
{
public:
  static constexpr size_t kChunkSize = 128 * 1024;          // 128 KiB per DCLP chunk
  static constexpr uint32_t kMaxOutputBacklog = 256 * 1024; // 256 KiB socket output cap
  static constexpr double kTickIntervalSec = 0.002;         // 2 ms pacing tick while active

  ClipboardChunkSender(deskflow::IStream *stream, IEventQueue *events);
  ClipboardChunkSender(const ClipboardChunkSender &) = delete;
  ClipboardChunkSender &operator=(const ClipboardChunkSender &) = delete;
  ~ClipboardChunkSender();

  //! Enqueue a clipboard payload; supersedes any pending or in-flight transfer for the same ClipboardID
  void send(ClipboardID id, uint32_t sequence, std::string data);

  //! Cancel all pending transfers and stop pacing timer
  void clear();

  //! True while one or more transfers still have chunks waiting to be sent
  bool hasPending() const
  {
    return !m_queue.empty();
  }

  //! Advance queued transfers respecting output buffer backpressure
  void pump();

private:
  struct PendingTransfer
  {
    ClipboardID id = 0;
    uint32_t sequence = 0;
    std::string data;
    size_t offset = 0;
    bool started = false;
    bool sentData = false;
    bool finished = false;
  };

  void startTimer();
  void stopTimer();
  void sendNextStep(PendingTransfer &transfer);

  deskflow::IStream *m_stream = nullptr;
  IEventQueue *m_events = nullptr;
  EventQueueTimer *m_timer = nullptr;
  std::deque<PendingTransfer> m_queue;
};
