#import "mtl_internal.h"

#include <memory>

namespace d3d9metal::mtl {

void FrameRing::Init(id<MTLCommandQueue> queue, bool serial) {
    m_queue = queue;
    m_serial = serial;
    m_slots = dispatch_semaphore_create(kFramesInFlight);
}

id<MTLCommandBuffer> FrameRing::Current() {
    if (m_current == nil) {
        dispatch_semaphore_wait(m_slots, DISPATCH_TIME_FOREVER);
        MTLCommandBufferDescriptor* descriptor = [MTLCommandBufferDescriptor new];
        descriptor.errorOptions = MTLCommandBufferErrorOptionEncoderExecutionStatus;
        // The retire lists are what keeps resources alive, so that a mistake in them shows up and is not hidden.
        descriptor.retainedReferences = NO;
        m_current = [m_queue commandBufferWithDescriptor:descriptor];
        m_current.label = [NSString stringWithFormat:@"frame %llu", (unsigned long long)m_index];
    }
    return m_current;
}

void FrameRing::Retire(id object) {
    if (object != nil) {
        m_retired.push_back(object);
    }
}

void FrameRing::Commit() {
    if (m_current == nil) {
        return;
    }
    auto retired = std::make_shared<std::vector<id>>(std::move(m_retired));
    m_retired.clear();
    dispatch_semaphore_t slots = m_slots;
    uint64_t index = m_index;
    [m_current addCompletedHandler:^(id<MTLCommandBuffer> finished) {
      if (finished.error != nil) {
          Log("command buffer of frame %llu failed: %s", (unsigned long long)index,
              finished.error.localizedDescription.UTF8String);
          NSArray* infos = finished.error.userInfo[MTLCommandBufferEncoderInfoErrorKey];
          for (id<MTLCommandBufferEncoderInfo> info in infos) {
              Log("  encoder %s: state %ld", info.label.UTF8String, (long)info.errorState);
              for (NSString* signpost in info.debugSignposts) {
                  Log("    %s", signpost.UTF8String);
              }
          }
      }
      retired->clear();
      dispatch_semaphore_signal(slots);
    }];
    [m_current commit];
    m_last = m_current;
    m_current = nil;
    m_index++;
    if (m_serial) {
        [m_last waitUntilCompleted];
    }
}

void FrameRing::WaitIdle() {
    Commit();
    if (m_last != nil) {
        [m_last waitUntilCompleted];
    }
}

}  // namespace d3d9metal::mtl
