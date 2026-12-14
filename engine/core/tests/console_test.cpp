// The console (#623): lines become typed calls, variables are read and set within their range, cheats are
// gated, and names complete.

#include <teserra/core/console.hpp>

#include <teserra/test/assert.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <utility>
#include <vector>

using namespace teserra;
using Catch::Approx;

TEST_CASE("Console: a command gets its arguments parsed to the types of its parameters", "[core][console]") {
    Console console;
    i32 gold = 0;
    f32 speed = 0.0F;
    bool flag = false;
    std::string name;
    console.addCommand("give", "gives gold", [&](i32 amount) { gold += amount; });
    console.addCommand("dash", "sets the dash speed", [&](f32 value) { speed = value; });
    console.addCommand("flag", "sets a flag", [&](bool value) { flag = value; });
    console.addCommand("name", "names the hero", [&](std::string value) { name = std::move(value); });

    CHECK(console.execute("give 50").ok);
    CHECK(console.execute("give -20").ok);
    CHECK(gold == 30);
    CHECK(console.execute("dash 2.5").ok);
    CHECK(speed == Approx(2.5F));
    CHECK(console.execute("flag on").ok);
    CHECK(flag);
    CHECK(console.execute("flag FALSE").ok);
    CHECK_FALSE(flag);
    CHECK(console.execute("name Ada").ok);
    CHECK(name == "Ada");
}

TEST_CASE("Console: a command may take several parameters, string_view ones, and return its output",
          "[core][console]") {
    Console console;
    console.addCommand("spawn", "spawns things", [](u32 count, std::string_view what, f32 x) {
        return std::format("{} {} at {}", count, what, x);
    });
    console.addCommand("ping", "answers", [] { return std::string("pong"); });
    console.addCommand("fail", "always refuses", [] { return ConsoleResult{.ok = false, .output = "no"}; });

    const ConsoleResult spawned = console.execute("spawn 3 goblin 1.5");
    CHECK(spawned.ok);
    CHECK(spawned.output == "3 goblin at 1.5");
    CHECK(console.execute("ping").output == "pong");
    const ConsoleResult failed = console.execute("fail");
    CHECK_FALSE(failed.ok);
    CHECK(failed.output == "no");
}

TEST_CASE("Console: a wrong count or a bad word prints the usage and calls nothing", "[core][console]") {
    Console console;
    int calls = 0;
    console.addCommand("spawn", "spawns things", [&](u32, std::string_view, f32) { ++calls; });

    const ConsoleResult tooFew = console.execute("spawn 3 goblin");
    CHECK_FALSE(tooFew.ok);
    CHECK(tooFew.output == "usage: spawn <int> <text> <float>");
    CHECK_FALSE(console.execute("spawn 3 goblin 1 2").ok);
    CHECK_FALSE(console.execute("spawn -3 goblin 1").ok);  // not an unsigned number
    CHECK_FALSE(console.execute("spawn 3x goblin 1").ok);  // not all of the word
    CHECK_FALSE(console.execute("spawn 3 goblin nan").ok); // not a finite float
    CHECK(calls == 0);
    CHECK(console.execute("spawn 3 goblin 1").ok);
    CHECK(calls == 1);
}

TEST_CASE("Console: quotes keep spaces in a word, comments and empty lines do nothing", "[core][console]") {
    Console console;
    std::vector<std::string> said;
    console.addCommand("say", "says a line", [&](std::string text) { said.push_back(std::move(text)); });

    CHECK(console.execute("say \"hello there\"").ok);
    CHECK(console.execute("say \"a \\\"quoted\\\" word\"").ok);
    CHECK(console.execute("   say   spaced   ").ok);
    CHECK(console.execute("").ok);
    CHECK(console.execute("   ").ok);
    CHECK(console.execute("# say nothing").ok);
    CHECK(console.execute("// say nothing").ok);

    CHECK(said == std::vector<std::string>{"hello there", "a \"quoted\" word", "spaced"});
    const ConsoleResult open = console.execute("say \"never closed");
    CHECK_FALSE(open.ok);
    CHECK(open.output == "a quote is not closed");
}

TEST_CASE("Console: an unknown name is refused", "[core][console]") {
    Console console;

    const ConsoleResult result = console.execute("nothing 1");

    CHECK_FALSE(result.ok);
    CHECK(result.output == "unknown command 'nothing'; type 'list' to see them");
}

TEST_CASE("Console: a variable is read by its name and set by its name and a value", "[core][console]") {
    Console console;
    bool lighting = true;
    i32 lives = 3;
    f32 timeScale = 1.0F;
    std::string title = "Teserra";
    console.addVariable("render.lighting", "turns the lights on and off", lighting);
    console.addVariable("player.lives", "lives left", lives, 0, 9);
    console.addVariable("time.scale", "game speed", timeScale, 0.0F, 4.0F);
    console.addVariable("game.title", "the window title", title);

    CHECK(console.execute("render.lighting").output == "render.lighting = true");
    CHECK(console.execute("render.lighting off").ok);
    CHECK_FALSE(lighting);
    CHECK(console.execute("set player.lives 5").output == "player.lives = 5");
    CHECK(lives == 5);
    CHECK(console.execute("time.scale 0.5").ok);
    CHECK(timeScale == Approx(0.5F));
    CHECK(console.execute("game.title \"My Game\"").ok);
    CHECK(title == "My Game");
    CHECK(console.execute("get game.title").output == "game.title = My Game");
    CHECK(console.valueOf("player.lives") == "5");
}

TEST_CASE("Console: a number is clamped to its range, a bad value changes nothing", "[core][console]") {
    Console console;
    i32 lives = 3;
    f32 timeScale = 1.0F;
    console.addVariable("player.lives", "lives left", lives, 0, 9);
    console.addVariable("time.scale", "game speed", timeScale, 0.0F, 4.0F);

    CHECK(console.execute("player.lives 99").output == "player.lives = 9");
    CHECK(lives == 9);
    CHECK(console.execute("player.lives -4").output == "player.lives = 0");
    CHECK(console.execute("time.scale 10").ok);
    CHECK(timeScale == Approx(4.0F));

    const ConsoleResult bad = console.execute("player.lives many");
    CHECK_FALSE(bad.ok);
    CHECK(bad.output == "'many' is not a value of 'player.lives'");
    CHECK(lives == 0);
    CHECK_FALSE(console.execute("player.lives 1 2").ok);
}

TEST_CASE("Console: a read-only variable can be read but not set", "[core][console]") {
    Console console;
    i32 frame = 12;
    console.addVariable("frame", "the frame number", frame, 0, 1000000, {.readOnly = true});

    CHECK(console.execute("frame").output == "frame = 12");
    const ConsoleResult result = console.execute("frame 5");
    CHECK_FALSE(result.ok);
    CHECK(result.output == "'frame' is read-only");
    CHECK(frame == 12);
}

TEST_CASE("Console: a cheat is refused while cheats are off", "[core][console]") {
    Console console;
    i32 gold = 0;
    bool god = false;
    console.addCommand("give", "gives gold", [&](i32 amount) { gold += amount; }, {.cheat = true});
    console.addVariable("god", "no damage", god, {.cheat = true});

    CHECK_FALSE(console.cheatsEnabled());
    const ConsoleResult refused = console.execute("give 100");
    CHECK_FALSE(refused.ok);
    CHECK(refused.output == "'give' is a cheat; cheats are off");
    CHECK_FALSE(console.execute("god on").ok);
    CHECK(gold == 0);
    CHECK_FALSE(god);

    console.setCheatsEnabled(true);
    CHECK(console.execute("give 100").ok);
    CHECK(console.execute("god on").ok);
    CHECK(gold == 100);
    CHECK(god);
}

TEST_CASE("Console: names complete to the matching ones, cheats only while they are on", "[core][console]") {
    Console console;
    bool lighting = true;
    bool bloom = true;
    bool debug = false;
    console.addVariable("render.lighting", "lights", lighting);
    console.addVariable("render.bloom", "bloom", bloom);
    console.addVariable("render.debug", "cheat", debug, {.cheat = true});
    console.addCommand("quit", "quits", [] {});

    CHECK(console.complete("render.") == std::vector<std::string>{"render.bloom", "render.lighting"});
    CHECK(console.complete("q") == std::vector<std::string>{"quit"});
    CHECK(console.complete("zzz").empty());
    console.setCheatsEnabled(true);
    CHECK(console.complete("render.d") == std::vector<std::string>{"render.debug"});

    const std::vector<std::string> matches = console.complete("render.");
    CHECK(Console::commonPrefix(matches) == "render.");
    const std::vector<std::string> two{"render.bounds", "render.boxes"};
    CHECK(Console::commonPrefix(two) == "render.bo");
    CHECK(Console::commonPrefix({}).empty());
}

TEST_CASE("Console: a script runs every line and reports the ones that failed", "[core][console]") {
    Console console;
    i32 lives = 3;
    console.addVariable("player.lives", "lives left", lives, 0, 9);
    console.addCommand("say", "says a line", [](std::string text) { return text; });

    const ConsoleResult result = console.executeScript(
        "# the settings\nplayer.lives 5\nnothing here\nsay hello\n\nplayer.lives many\n");

    CHECK_FALSE(result.ok);
    CHECK(lives == 5);
    CHECK(result.output == "player.lives = 5\n"
                           "line 3: unknown command 'nothing'; type 'list' to see them\n"
                           "hello\n"
                           "line 6: 'many' is not a value of 'player.lives'");
    CHECK(console.executeScript("player.lives 2\r\nplayer.lives 3").ok);
    CHECK(lives == 3);
}

TEST_CASE("Console: help, list, set and get are built in", "[core][console]") {
    Console console;
    i32 lives = 3;
    console.addVariable("player.lives", "lives left", lives, 0, 9);
    console.addCommand("give", "gives gold", [](i32) {});

    CHECK(console.execute("help give").output == "usage: give <int> - gives gold");
    CHECK(console.execute("help player.lives").output == "player.lives = 3 - lives left");
    CHECK_FALSE(console.execute("help nothing").ok);
    const ConsoleResult list = console.execute("list p");
    CHECK(list.output == "player.lives - lives left");
    CHECK(console.execute("list give").output == "give - gives gold");
    CHECK_FALSE(console.execute("set give 5").ok); // a command is not a variable
    CHECK_FALSE(console.execute("get give").ok);
    CHECK(console.has("help"));
    CHECK(console.help("give") == "gives gold");
}

#if TESERRA_ENABLE_ASSERTS
TEST_CASE("Console: a duplicate name asserts", "[core][console]") {
    Console console;
    bool value = false;
    console.addVariable("flag", "a flag", value);

    std::string message;
    if (const auto failure = test::captureAssert([&] { console.addVariable("flag", "again", value); })) {
        message = failure->message();
    }

    CHECK(message == "The console has 'flag' already");
}
#endif

TEST_CASE("Console: arguments complete to the names and values the console knows", "[core][console]") {
    Console console;
    bool shadows = false;
    i32 lives = 3;
    console.addVariable("render.shadows", "shadows", shadows);
    console.addVariable("render.scale", "scale", lives, 1, 9);
    console.addCommand("spawn", "spawns an enemy", [](const std::string&) {});
    console.addCommand("god", "no damage", [] {}, {.cheat = true});
    console.setArgumentValues("spawn", 0, {"goblin", "golem", "bat"});

    const auto complete = [&](std::vector<std::string> words) { return console.completeArguments(words); };
    using Words = std::vector<std::string>;
    CHECK(complete({"spawn", "go"}) == Words{"goblin", "golem"});
    CHECK(complete({"spawn", ""}) == Words{"bat", "goblin", "golem"});
    CHECK(complete({"spawn", "x"}).empty());
    CHECK(complete({"spawn", "goblin", ""}).empty());               // no values for a second argument
    CHECK(complete({"render.shadows", "o"}) == Words{"off", "on"}); // a boolean variable
    CHECK(complete({"render.scale", ""}).empty());                  // a number has no values
    CHECK(complete({"set", "render.s"}) == Words{"render.scale", "render.shadows"});
    CHECK(complete({"set", "render.shadows", "t"}) == Words{"true"});
    CHECK(complete({"set", "render.scale", ""}).empty());
    CHECK(complete({"get", "ren"}) == Words{"render.scale", "render.shadows"});
    CHECK(complete({"help", "sp"}) == Words{"spawn"});
    CHECK(complete({"spawn"}).empty()); // the name itself is completed by complete()
    CHECK(complete({"nothing", ""}).empty());
    // Cheats stay out until they are on.
    CHECK(complete({"get", "go"}).empty());
    console.setCheatsEnabled(true);
    CHECK(complete({"get", "go"}) == Words{"god"});
}
