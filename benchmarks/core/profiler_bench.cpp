// Engine profiler overhead (#369, ADR-0030): 1 000 nested zone pairs with recording on and off, and
// endFrame() collecting them. Run the Release build: `teserra_core_bench "[profiler]"`.

#include <teserra/core/profile.hpp>
#include <teserra/core/profiler.hpp>
#include <teserra/core/types.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace teserra;

namespace {

void zones(int count) {
    for (int i = 0; i < count; ++i) {
        TESERRA_PROFILE_SCOPE("outer");
        {
            TESERRA_PROFILE_SCOPE("inner");
        }
    }
}

} // namespace

TEST_CASE("Profiler: zone overhead", "[!benchmark][core][profiler]") {
    Profiler& profiler = Profiler::instance();
    profiler.configure({});
    profiler.setRecording(true);
    BENCHMARK("2000 zones, recording, with endFrame()") {
        zones(1000);
        profiler.endFrame();
    };
    profiler.setRecording(false);
    BENCHMARK("2000 zones, not recording") {
        zones(1000);
    };
    profiler.setRecording(true);
}
