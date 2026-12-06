#pragma once

namespace beatbox::test {

// Counts global operator new and delete calls made on this thread while alive (this test binary replaces them).
// Wrap audio-thread calls in it to prove they do not allocate or free.
class AllocationCounter {
public:
    AllocationCounter() noexcept;
    ~AllocationCounter();
    AllocationCounter(const AllocationCounter&) = delete;
    AllocationCounter& operator=(const AllocationCounter&) = delete;

    int count() const noexcept;

private:
    int start;
};

}
