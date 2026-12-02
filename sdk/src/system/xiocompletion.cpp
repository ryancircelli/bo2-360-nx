/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2022 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 *
 * @modified    Tom Clay, 2026 - Adapted for ReXGlue runtime
 */

#include <rex/stream.h>
#include <rex/system/xiocompletion.h>

namespace rex::system {

XIOCompletion::XIOCompletion(KernelState* kernel_state) : XObject(kernel_state, kObjectType) {
  notification_semaphore_ = rex::thread::Semaphore::Create(0, kMaxNotifications);
  assert_not_null(notification_semaphore_);
}

XIOCompletion::~XIOCompletion() = default;

void XIOCompletion::QueueNotification(IONotification& notification) {
  std::unique_lock<std::mutex> lock(notification_lock_);

  notifications_.push(notification);
  notification_semaphore_->Release(1, nullptr);
}

bool XIOCompletion::WaitForNotification(uint64_t wait_ticks, IONotification* notify) {
  auto ms = std::chrono::milliseconds(TimeoutTicksToMs(wait_ticks));
  auto res = rex::thread::Wait(notification_semaphore_.get(), false, ms);
  if (res == rex::thread::WaitResult::kSuccess) {
    std::unique_lock<std::mutex> lock(notification_lock_);
    assert_false(notifications_.empty());

    std::memcpy(notify, &notifications_.front(), sizeof(IONotification));
    notifications_.pop();

    return true;
  }

  return false;
}

// The semaphore count always equals the queue length (one Release per push), so only the queue is kept.
bool XIOCompletion::Save(stream::ByteStream* stream) {
  if (!SaveObject(stream)) return false;
  std::lock_guard<std::mutex> lock(notification_lock_);
  auto q = notifications_;
  stream->Write<uint32_t>(uint32_t(q.size()));
  for (; !q.empty(); q.pop()) stream->Write(&q.front(), sizeof(IONotification));
  return true;
}

object_ref<XIOCompletion> XIOCompletion::Restore(KernelState* kernel_state, stream::ByteStream* stream) {
  auto io = new XIOCompletion(nullptr);
  io->kernel_state_ = kernel_state;
  if (!io->RestoreObject(stream)) return nullptr;
  uint32_t n = stream->Read<uint32_t>();
  for (uint32_t i = 0; i < n; ++i) {
    IONotification note;
    stream->Read(&note, sizeof note);
    io->notifications_.push(note);
  }
  io->notification_semaphore_ = rex::thread::Semaphore::Create(n, kMaxNotifications);
  return object_ref<XIOCompletion>(io);
}

}  // namespace rex::system
