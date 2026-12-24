// A program built only from an installed Teserra (#143). It uses modules without a window, and references the
// App so that the link needs every library of the package and every dependency they link (GLFW, the OpenGL
// loader, ImGui); the App itself runs only when asked, since test machines may have no display.
//
//   install_consumer [report]    writes its line to stdout, and to the file `report` with what became of it
//
// It ran twice in CI with exit code 0 and no output (#565, #992): the exit code tells a write that failed,
// and the report shows a line that was written and lost on its way to the test.

#include <teserra/audio/audio_engine.hpp>
#include <teserra/core/version.hpp>
#include <teserra/teserra.hpp>

#include <cerrno>
#include <cstdio>
#include <format>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

using namespace teserra;

namespace {

constexpr int kStdoutFailed = 2;
constexpr int kReportFailed = 3;

} // namespace

int main(int argc, char** argv) {
    ecs::World world;
    const ecs::Entity entity = world.create();
    world.add<scene::Transform>(entity, scene::Transform{.position = {1.0F, 2.0F, 0.0F}});

    auto audio = audio::AudioEngine::create({.output = audio::Output::Offline});
    if (!audio) {
        std::printf("audio failed\n");
        return 1;
    }
    const std::vector<f32> samples(480, 0.5F);
    (*audio)->play(*audio::AudioClip::create(48'000, 1, samples));
    std::vector<f32> mix(256);
    (*audio)->render(mix);

    if (argc > 1 && std::string_view{argv[1]} == "--window") {
        engine::App app{{.title = "Install consumer", .maxFrames = 1, .args = {argc, argv}}};
        return app.run();
    }
    const std::string line = std::format("Teserra {} from the installed package: {} entity, mixed {:.2f}\n",
                                         TESERRA_VERSION_STRING, world.entityCount(), mix[100]);
    errno = 0;
    const int printed = std::fputs(line.c_str(), stdout);
    const int flushed = std::fflush(stdout);
    const int error = errno;
    const bool written = printed >= 0 && flushed == 0;
    if (argc > 1) {
        std::ofstream report(argv[1]);
        report << line << std::format("stdout: fputs {}, fflush {}, errno {}\n", printed, flushed, error);
        report.close();
        if (!report) {
            return kReportFailed;
        }
    }
    return written ? 0 : kStdoutFailed;
}
