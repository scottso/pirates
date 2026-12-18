#import "mtl_internal.h"

#include <QuartzCore/QuartzCore.h>

#include <algorithm>
#include <map>
#include <memory>
#include <mutex>

namespace d3d9metal::mtl {

// PIRATES_D3D9METAL_FRAMETIME: per frame index, the GPU start and end (seconds, CACurrentMediaTime's clock) of each of its
// command buffers (uploads, frame), and the times of the Presents.
struct FrameRing::FrameTimes {
    std::mutex lock;
    std::map<uint64_t, std::vector<std::pair<double, double>>> gpu;  // index -> GPU start, end of each of its command buffers
    std::vector<std::pair<uint64_t, double>> presents;  // index, CPU time of the Present
    std::string csv;
};

static bool FrameTimeEnabled() {
    static const bool on = getenv("PIRATES_D3D9METAL_FRAMETIME") != nullptr;
    return on;
}

void FrameRing::MarkPresent(uint64_t index) {
    if (m_times == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> guard(m_times->lock);
    m_times->presents.push_back({index, CACurrentMediaTime()});
}

static double Percentile(std::vector<double> v, double p) {
    if (v.empty()) {
        return 0;
    }
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, (size_t)(p * (v.size() - 1) + 0.5))];
}

void FrameRing::ReportFrameTimes() {
    if (m_times == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> guard(m_times->lock);
    FILE* csv = m_times->csv.empty() ? nullptr : fopen(m_times->csv.c_str(), "w");
    if (csv != nullptr) {
        fprintf(csv, "t_s,cpu_ms,gpu_ms\n");
    }
    std::vector<double> cpu, gpu;
    double t0 = m_times->presents.empty() ? 0 : m_times->presents[0].second;
    for (size_t i = 1; i < m_times->presents.size(); i++) {
        auto [index, when] = m_times->presents[i];
        uint64_t from = m_times->presents[i - 1].first + 1;
        // GPU busy time: the union of the command-buffer intervals of the frames since the previous Present.
        std::vector<std::pair<double, double>> spans;
        for (auto it = m_times->gpu.lower_bound(from); it != m_times->gpu.end() && it->first <= index; ++it) {
            spans.insert(spans.end(), it->second.begin(), it->second.end());
        }
        std::sort(spans.begin(), spans.end());
        double busy = 0, reach = 0;
        for (auto& span : spans) {
            double start = std::max(span.first, reach);
            if (span.second > start) {
                busy += span.second - start;
                reach = span.second;
            }
        }
        double cpuMs = (when - m_times->presents[i - 1].second) * 1000.0;
        double gpuMs = busy * 1000.0;
        cpu.push_back(cpuMs);
        if (!spans.empty()) {
            gpu.push_back(gpuMs);  // frames with no recorded command buffer are left out of the GPU percentiles
        }
        if (csv != nullptr) {
            if (spans.empty()) {
                fprintf(csv, "%.4f,%.4f,\n", when - t0, cpuMs);
            } else {
                fprintf(csv, "%.4f,%.4f,%.4f\n", when - t0, cpuMs, gpuMs);
            }
        }
    }
    if (csv != nullptr) {
        fclose(csv);
    }
    double total = m_times->presents.size() > 1 ? m_times->presents.back().second - t0 : 0;
    Log("frame times: %zu frames in %.1f s (%.1f fps); CPU ms median %.2f p95 %.2f; GPU busy ms median %.2f p95 %.2f (%zu frames)",
        cpu.size(), total, total > 0 ? cpu.size() / total : 0.0, Percentile(cpu, 0.5), Percentile(cpu, 0.95),
        Percentile(gpu, 0.5), Percentile(gpu, 0.95), gpu.size());
}

void FrameRing::Init(id<MTLCommandQueue> queue, bool serial) {
    m_queue = queue;
    m_serial = serial;
    m_slots = dispatch_semaphore_create(kFramesInFlight);
    if (FrameTimeEnabled()) {
        m_times = std::make_shared<FrameTimes>();
        const char* value = getenv("PIRATES_D3D9METAL_FRAMETIME");
        if (value[0] != '\0' && strcmp(value, "1") != 0) {
            m_times->csv = value;
        }
    }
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
    auto times = m_times;
    id<MTLCommandBuffer> uploads = times != nullptr ? m_uploads : nil;  // only the diagnostic needs it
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
      if (times != nullptr) {
          std::lock_guard<std::mutex> guard(times->lock);
          auto& spans = times->gpu[index];  // (the Present's command buffer adds its own)
          spans.push_back({uploads.GPUStartTime, uploads.GPUEndTime});
          spans.push_back({finished.GPUStartTime, finished.GPUEndTime});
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

void FrameRing::CommitPresent(id<MTLCommandBuffer> commands, uint64_t index) {
    auto times = m_times;
    if (times != nullptr) {
        // The present pass is part of its frame's GPU time (the frame's own command buffers have recorded theirs by now:
        // they complete before this one).
        [commands addCompletedHandler:^(id<MTLCommandBuffer> finished) {
          std::lock_guard<std::mutex> guard(times->lock);
          times->gpu[index].push_back({finished.GPUStartTime, finished.GPUEndTime});
        }];
    }
    [commands commit];
    m_last = commands;
    if (m_serial) {
        [commands waitUntilCompleted];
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
        // The frame that last used this slot has completed on the GPU (Current() waited for its semaphore), so a chunk
        // can be freed here. The first chunk always stays; the later ones go when the last kIdleResets resets did not
        // reach them.
        size_t used = std::max<size_t>(1, fresh.chunk + (fresh.cursor > 0 ? 1 : 0));
        if (fresh.chunks.size() > used) {
            if (++fresh.idle >= kIdleResets) {
                Log("upload ring: %zu idle chunk(s) freed from slot %zu", fresh.chunks.size() - used, (size_t)(m_frame % kFramesInFlight));
                fresh.chunks.resize(used);
                fresh.idle = 0;
            }
        } else {
            fresh.idle = 0;
        }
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
