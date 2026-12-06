#include "plugin/support/allocations.h"

#include <catch2/catch_test_macros.hpp>

#include <new>

TEST_CASE("the allocation counter sees allocations and frees on its thread") {
    int counted = 0;
    {
        const beatbox::test::AllocationCounter counter;
        // Direct calls: the optimiser may drop a new-expression paired with its delete, but not these.
        void* p = ::operator new(64);
        ::operator delete(p);
        counted = counter.count();
    }
    CHECK(counted == 2);
}
