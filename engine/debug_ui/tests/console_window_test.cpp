// The console window (#624): the history walk, Tab completion and the scrollback are plain code and tested
// without an ImGui context; the drawing is covered by the App's smoke run with the debug UI open.

#include <teserra/debug_ui/console_window.hpp>

#include <teserra/debug_ui/debug_ui.hpp>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <vector>

using namespace teserra;
using namespace teserra::debugui;

TEST_CASE("ConsoleHistory: up walks back through the lines and down returns to the draft",
          "[debug_ui][console]") {
    ConsoleHistory history;
    history.push("first");
    history.push("second");
    history.push("third");

    CHECK(history.previous("typing").value_or("<none>") == "third");
    CHECK(history.previous("typing").value_or("<none>") == "second");
    CHECK(history.previous("typing").value_or("<none>") == "first");
    CHECK_FALSE(history.previous("typing").has_value()); // the oldest
    CHECK(history.next().value_or("<none>") == "second");
    CHECK(history.next().value_or("<none>") == "third");
    CHECK(history.next().value_or("<none>") == "typing"); // past the newest: what was being typed
    CHECK_FALSE(history.next().has_value());              // the walk is over
}

TEST_CASE("ConsoleHistory: empty and repeated lines are not kept, and the walk starts over",
          "[debug_ui][console]") {
    ConsoleHistory history;
    CHECK_FALSE(history.previous("").has_value());

    history.push("one");
    history.push("");
    history.push("one");
    history.push("two");

    CHECK(history.lines().size() == 2);
    CHECK(history.previous("").value_or("<none>") == "two");
    history.push("three"); // running a line ends the walk
    CHECK(history.previous("").value_or("<none>") == "three");
}

TEST_CASE("ConsoleHistory: keeps the newest hundred lines", "[debug_ui][console]") {
    ConsoleHistory history;
    for (int line = 0; line < 150; ++line) {
        history.push("line " + std::to_string(line));
    }

    CHECK(history.lines().size() == ConsoleHistory::kCapacity);
    CHECK(history.lines().front() == "line 50");
    CHECK(history.lines().back() == "line 149");
}

TEST_CASE("completeConsoleInput: a single match completes with a space, several share their prefix",
          "[debug_ui][console]") {
    Console console;
    bool lighting = true;
    bool bloom = true;
    console.addVariable("render.lighting", "lights", lighting);
    console.addVariable("render.bloom", "bloom", bloom);
    console.addCommand("quit", "ends the run", [] {});

    const ConsoleCompletion single = completeConsoleInput(console, "qu");
    CHECK(single.text == "quit ");
    CHECK(single.candidates.empty());

    const ConsoleCompletion several = completeConsoleInput(console, "re");
    CHECK(several.text == "render.");
    CHECK(several.candidates == std::vector<std::string>{"render.bloom", "render.lighting"});

    const ConsoleCompletion narrowed = completeConsoleInput(console, "render.l");
    CHECK(narrowed.text == "render.lighting ");
}

TEST_CASE("completeConsoleInput: no match and the words after the name are left alone",
          "[debug_ui][console]") {
    Console console;
    console.addCommand("quit", "ends the run", [] {});

    CHECK(completeConsoleInput(console, "zzz").text == "zzz");
    CHECK(completeConsoleInput(console, "quit now").text == "quit now");
    CHECK(completeConsoleInput(console, "").candidates.size() >= 2); // quit, help, list, ...
}

TEST_CASE("ConsoleWindow: run echoes the line, prints the output and remembers the line",
          "[debug_ui][console]") {
    Console console;
    i32 lives = 3;
    console.addVariable("player.lives", "lives left", lives, 0, 9);
    ConsoleWindow window;

    const ConsoleResult result = window.run(console, "player.lives 5");
    static_cast<void>(window.run(console, "nothing"));

    CHECK(result.ok);
    CHECK(lives == 5);
    REQUIRE(window.lines().size() == 4);
    CHECK(window.lines()[0].text == "> player.lives 5");
    CHECK(window.lines()[1].text == "player.lives = 5");
    CHECK(window.lines()[1].ok);
    CHECK(window.lines()[2].text == "> nothing");
    CHECK_FALSE(window.lines()[3].ok); // the refusal is shown in red
    CHECK(window.history().lines().size() == 2);
}

TEST_CASE("ConsoleWindow: print splits lines and keeps the newest five hundred", "[debug_ui][console]") {
    ConsoleWindow window;

    window.print("one\ntwo\nthree");
    CHECK(window.lines().size() == 3);
    CHECK(window.lines()[1].text == "two");

    for (int line = 0; line < 600; ++line) {
        window.print("line " + std::to_string(line));
    }
    CHECK(window.lines().size() == ConsoleWindow::kMaxLines);
    CHECK(window.lines().back().text == "line 599");

    window.clear();
    CHECK(window.lines().empty());
}

TEST_CASE("ConsoleWindow: draws its scrollback and input line in an ImGui window", "[debug_ui][console]") {
    const std::unique_ptr<DebugUi> debugUi = *DebugUi::create();
    Console console;
    ConsoleWindow window;
    window.print("welcome");
    static_cast<void>(window.run(console, "nothing"));
    debugUi->addWindow("Console", [&] { window.draw(console); });

    for (int frame = 0; frame < 3; ++frame) {
        debugUi->beginFrame({800.0F, 600.0F}, Vec2{1.0F}, 1.0F / 60.0F);
        debugUi->drawWindows();
        debugUi->endFrame();
    }

    CHECK(debugUi->drawData()->TotalVtxCount > 0);
    CHECK(window.lines().size() == 3);
}

TEST_CASE("completeConsoleInput: the word after the name completes to the values of that argument",
          "[debug_ui][console]") {
    Console console;
    bool shadows = false;
    console.addVariable("render.shadows", "shadows", shadows);
    console.addCommand("spawn", "spawns an enemy", [](const std::string&) {});
    console.setArgumentValues("spawn", 0, {"goblin", "golem", "bat"});

    // One match completes the word and adds a space; several share their prefix and are listed.
    CHECK(completeConsoleInput(console, "spawn b").text == "spawn bat ");
    const ConsoleCompletion several = completeConsoleInput(console, "spawn g");
    CHECK(several.text == "spawn go");
    CHECK(several.candidates.size() == 2);
    // A line that ends with a space completes the next argument from nothing.
    const ConsoleCompletion all = completeConsoleInput(console, "spawn ");
    CHECK(all.candidates.size() == 3);
    CHECK(all.text == "spawn ");
    // A boolean variable, and the second argument of `set`.
    CHECK(completeConsoleInput(console, "render.shadows tr").text == "render.shadows true ");
    CHECK(completeConsoleInput(console, "set render.shadows o").candidates.size() == 2);
    CHECK(completeConsoleInput(console, "set render.sh").text == "set render.shadows ");
    // What it knows nothing about stays as typed.
    CHECK(completeConsoleInput(console, "spawn goblin extra").text == "spawn goblin extra");
}
