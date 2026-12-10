#include "runtime_snapshot.h"

void RuntimeSnapshotMailbox::begin() {
  fishQueue_ = xQueueCreateStatic(1, sizeof(FishCommand), fishStorage_, &fishControl_);
  queue_ = xQueueCreateStatic(1, sizeof(RuntimeSnapshot), queueStorage_, &queueControl_);
}

void RuntimeSnapshotMailbox::publish(const RuntimeSnapshot& snapshot) {
  if (queue_) xQueueOverwrite(queue_, &snapshot);
  if (snapshot.fishRequestId && snapshot.fishRequestId == completedFish_) { completedFish_ = 0; fishBusy_.store(false); }
}

bool RuntimeSnapshotMailbox::queueFish(const FishCommand& request) {
  bool expected = false;
  if (!fishQueue_ || !fishBusy_.compare_exchange_strong(expected, true)) return false;
  if (xQueueSend(fishQueue_, &request, 0) == pdTRUE) return true;
  fishBusy_.store(false); return false;
}
bool RuntimeSnapshotMailbox::takeFish(FishCommand& request) {
  if (!fishQueue_ || xQueueReceive(fishQueue_, &request, 0) != pdTRUE) return false;
  completedFish_ = request.requestId; return true;
}

bool RuntimeSnapshotMailbox::read(RuntimeSnapshot& snapshot) const {
  return queue_ && xQueuePeek(queue_, &snapshot, 0) == pdTRUE;
}
