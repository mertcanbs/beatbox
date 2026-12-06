#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <memory>

namespace beatbox {

// Hands shared immutable objects from one publisher thread to the audio thread without locks, and without the audio
// thread ever touching a reference count or freeing memory. Each published object rides in a heap Holder that keeps
// it alive; the audio thread passes Holders it has finished with back through `retired`, and the publisher deletes
// them on its next publish (or on destruction).
template <typename T> class RtHandoff {
public:
    RtHandoff() = default;
    RtHandoff(const RtHandoff&) = delete;
    RtHandoff& operator=(const RtHandoff&) = delete;

    // Audio thread stopped.
    ~RtHandoff() {
        collect();
        delete pending.load();
        delete live;
    }

    // Publisher thread only (one thread).
    void publish(std::shared_ptr<const T> next) {
        collect();
        // A Holder still pending was never seen by the audio thread: the exchange takes it back atomically.
        delete pending.exchange(new Holder{std::move(next)}, std::memory_order_acq_rel);
    }

    // Audio thread only. The returned object (null before the first publish) stays valid until the next acquire().
    const T* acquire() noexcept {
        if (pending.load(std::memory_order_relaxed) != nullptr) {
            if (Holder* next = pending.exchange(nullptr, std::memory_order_acq_rel)) {
                if (live != nullptr)
                    retire(live);
                live = next;
            }
        }
        return live != nullptr ? live->get() : nullptr;
    }

private:
    using Holder = std::shared_ptr<const T>;

    void collect() {
        for (auto& slot : retired)
            delete slot.exchange(nullptr, std::memory_order_acquire);
    }

    // At most two Holders are retired between two publishes, so four slots never fill.
    void retire(Holder* holder) noexcept {
        for (auto& slot : retired) {
            Holder* expected = nullptr;
            if (slot.compare_exchange_strong(expected, holder, std::memory_order_release, std::memory_order_relaxed))
                return;
        }
        jassertfalse; // leaks rather than frees on the audio thread
    }

    std::atomic<Holder*> pending{nullptr};
    Holder* live = nullptr; // audio thread
    std::array<std::atomic<Holder*>, 4> retired{};
};

}
