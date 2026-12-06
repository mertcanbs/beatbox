#include <beatbox/version.h>

#include <catch2/catch_test_macros.hpp>

TEST_CASE("core library links and reports a version") { CHECK_FALSE(beatbox::version().empty()); }
