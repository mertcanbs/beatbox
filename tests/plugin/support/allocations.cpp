#include "plugin/support/allocations.h"

#include <cstdlib>
#include <new>

namespace {

thread_local int depth = 0;
thread_local int calls = 0;

void* allocate(std::size_t size) {
    if (depth > 0)
        ++calls;
    if (void* p = std::malloc(size > 0 ? size : 1))
        return p;
    throw std::bad_alloc();
}

void release(void* p) noexcept {
    if (p != nullptr && depth > 0)
        ++calls;
    std::free(p);
}

}

// The nothrow and array forms of the standard library forward to these. Aligned forms are not counted.
void* operator new(std::size_t size) { return allocate(size); }
void* operator new[](std::size_t size) { return allocate(size); }
void operator delete(void* p) noexcept { release(p); }
void operator delete[](void* p) noexcept { release(p); }
void operator delete(void* p, std::size_t) noexcept { release(p); }
void operator delete[](void* p, std::size_t) noexcept { release(p); }

namespace beatbox::test {

AllocationCounter::AllocationCounter() noexcept : start(calls) { ++depth; }

AllocationCounter::~AllocationCounter() { --depth; }

int AllocationCounter::count() const noexcept { return calls - start; }

}
