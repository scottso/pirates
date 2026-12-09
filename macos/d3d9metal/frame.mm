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
        // The uploads go first in the queue: enqueued now, filled during the frame, committed with it.
        m_uploads = [m_queue commandBufferWithDescriptor:descriptor];
        m_uploads.label = [NSString stringWithFormat:@"uploads %llu", (unsigned long long)m_index];
        [m_uploads enqueue];
        m_current = [m_queue commandBufferWithDescriptor:descriptor];
        m_current.label = [NSString stringWithFormat:@"frame %llu", (unsigned long long)m_index];
        [m_current enqueue];
    }
    return m_current;
}

id<MTLBlitCommandEncoder> FrameRing::Uploads() {
    Current();
    if (m_uploadBlit == nil) {
        m_uploadBlit = [m_uploads blitCommandEncoder];
        m_uploadBlit.label = @"uploads";
    }
    return m_uploadBlit;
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
    if (m_uploadBlit != nil) {
        [m_uploadBlit endEncoding];
        m_uploadBlit = nil;
    }
    auto retired = std::make_shared<std::vector<id>>(std::move(m_retired));
    m_retired.clear();
    dispatch_semaphore_t slots = m_slots;
    uint64_t index = m_index;
    auto completed = m_completed;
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
      completed->store(index + 1);
      dispatch_semaphore_signal(slots);
    }];
    [m_uploads commit];
    [m_current commit];
    m_last = m_current;
    m_current = nil;
    m_uploads = nil;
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

void* UploadRing::Alloc(Device* d, size_t size, size_t align, id<MTLBuffer>* buffer, size_t* offset) {
    d->frames.Current();  // starts the frame, which makes its slot free
    if (m_frame != d->frames.Index()) {
        m_frame = d->frames.Index();
        Slot& fresh = m_slots[m_frame % kFramesInFlight];
        fresh.chunk = 0;
        fresh.cursor = 0;
    }
    Slot& slot = m_slots[m_frame % kFramesInFlight];
    for (;;) {
        if (slot.chunk < slot.chunks.size()) {
            Chunk& chunk = slot.chunks[slot.chunk];
            size_t at = (slot.cursor + align - 1) / align * align;
            if (at + size <= chunk.size) {
                slot.cursor = at + size;
                *buffer = chunk.buffer;
                *offset = at;
                return (uint8_t*)chunk.buffer.contents + at;
            }
            slot.chunk++;
            slot.cursor = 0;
            continue;
        }
        size_t chunkSize = std::max<size_t>(size + align, 8u << 20);
        id<MTLBuffer> made = [d->device newBufferWithLength:chunkSize options:MTLResourceStorageModeShared];
        made.label = @"upload ring";
        slot.chunks.push_back({made, chunkSize});
        // slot.chunk now indexes the new chunk (every earlier one was passed over).
    }
}

}  // namespace d3d9metal::mtl
