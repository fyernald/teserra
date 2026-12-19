#pragma once

// Dialogue (docs/architecture/ecs.md#dialogue, #682): a conversation as a JSON file of nodes, and a runner
// that walks it. A node is a line a speaker says, a choice the player makes, a variable that is set, or a
// branch on a condition; conditions and `{name}` in the text read a Variables, and a conversation's effects
// write it, so what was said is there for the quest log and the next conversation. The runner knows nothing
// of a screen: a UI shows state() and calls advance() or choose().
//
//   {"version": 1, "start": "greet", "nodes": {
//     "greet": {"type": "line", "speaker": "Elder", "text": "Welcome, {name}.", "next": "ask"},
//     "ask":   {"type": "choice", "options": [
//                {"text": "I need work", "next": "work"},
//                {"text": "Pay the toll", "next": "paid",
//                 "if": {"var": "gold", "op": ">=", "value": 10}}]},
//     "paid":  {"type": "set", "var": "gold", "add": -10, "next": "work"},
//     "work":  {"type": "set", "var": "metElder", "value": true, "next": "bye"},
//     "bye":   {"type": "end"}}}
//
//   Variables vars;
//   const Result<DialogueDef> def = DialogueDef::parse(text);
//   DialogueRunner runner{std::make_shared<DialogueDef>(*def)};
//   runner.start(vars);
//   while (runner.state().kind != DialogueState::Kind::Ended) { show(runner.state()); ... runner.advance(); }
//
// Needs the assets module (JSON).

#include <teserra/assets/asset_registry.hpp>
#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/variables.hpp>

#include <array>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::scene {

inline constexpr i64 kDialogueFileVersion = 1;

/// A condition on variables: a comparison, or all, any or the negation of others.
struct DialogueCondition {
    enum class Kind : u8 {
        Compare,
        All,
        Any,
        Not
    };
    Kind kind = Kind::Compare;
    std::string variable;
    CompareOp op = CompareOp::Equal;
    Variables::Value value{false};
    std::vector<DialogueCondition> children;

    [[nodiscard]] bool evaluate(const Variables& variables) const;
};

struct DialogueOption {
    std::string text;
    /// The node it leads to, as an index into DialogueDef::nodes(); kDialogueEnd ends the conversation.
    u32 next = 0;
    std::optional<DialogueCondition> condition;
};

inline constexpr u32 kDialogueEnd = 0xFFFFFFFFU;

struct DialogueNode {
    enum class Type : u8 {
        Line,
        Choice,
        Set,
        Branch,
        End
    };
    Type type = Type::End;
    std::string id;
    /// Line: who talks and what is said (`{name}` is replaced by a variable).
    std::string speaker;
    std::string text;
    /// Line and Set: the node that follows. Branch: where the condition leads, and where it does not.
    u32 next = kDialogueEnd;
    u32 otherwise = kDialogueEnd;
    std::vector<DialogueOption> options;
    /// Set: the variable, and either a value to put in it or a number to add to it.
    std::string variable;
    Variables::Value value{false};
    bool add = false;
    std::optional<DialogueCondition> condition;
};

/// A parsed conversation, shared by the runners that walk it.
class DialogueDef {
public:
    /// Reads a dialogue file. Errors, with the node named: not a JSON object, an unknown version or node
    /// type, a missing start, a `next` that names no node, a condition or an option that is malformed.
    [[nodiscard]] static Result<DialogueDef> parse(std::string_view json);

    [[nodiscard]] const std::vector<DialogueNode>& nodes() const noexcept { return m_nodes; }
    [[nodiscard]] u32 start() const noexcept { return m_start; }
    /// The index of the node called `id`, or kDialogueEnd.
    [[nodiscard]] u32 find(std::string_view id) const noexcept;

private:
    std::vector<DialogueNode> m_nodes;
    u32 m_start = kDialogueEnd;
};

/// A dialogue file as an asset (#849): the parsed conversation, so that the registry loads it, reloads it
/// when the file changes and `version()` tells that it did. Make a DialogueRunner from `definition`; a runner
/// that already walks the old definition finishes it, and the next one walks the new.
struct DialogueFile {
    /// The conversation, shared with the runners that walk it.
    std::shared_ptr<const DialogueDef> definition;
};

/// Loads dialogue files (`.tdialogue`) as DialogueFile assets. Registered by registerSceneAssetLoaders().
class DialogueFileLoader final : public assets::AssetLoader<DialogueFile> {
public:
    /// The name of the asset type in logs.
    [[nodiscard]] std::string_view typeName() const override { return "DialogueFile"; }
    /// The file extensions it loads: `tdialogue`.
    [[nodiscard]] std::span<const std::string_view> extensions() const override { return kExtensions; }
    /// Parses a dialogue file; an error names the node that is wrong.
    [[nodiscard]] Result<DialogueFile> load(assets::AssetLoadContext& context,
                                            std::span<const std::byte> bytes) override;
    /// Hot reload: a changed file replaces the definition; a file that is not a good dialogue leaves the old.
    [[nodiscard]] Result<void> reload(assets::AssetLoadContext& context, std::span<const std::byte> bytes,
                                      DialogueFile& asset) override;

private:
    static constexpr std::array<std::string_view, 1> kExtensions{"tdialogue"};
};

/// What a UI shows now.
struct DialogueState {
    enum class Kind : u8 {
        Line,
        Choices,
        Ended
    };
    struct Choice {
        std::string text;
        /// The option of the node it is, which choose() takes as its position among the visible ones.
        u32 option = 0;
    };
    Kind kind = Kind::Ended;
    /// Line: the speaker and the text, with the variables put in.
    std::string speaker;
    std::string text;
    /// Choices: the options whose condition holds, in the order of the file.
    std::vector<Choice> choices;
    /// The node that is shown, for a debug view; kDialogueEnd when ended.
    u32 node = kDialogueEnd;
};

/// Walks a DialogueDef: set nodes write the variables and branches read them as the walk passes, and the walk
/// stops at the next line or choice, or at the end.
class DialogueRunner {
public:
    explicit DialogueRunner(std::shared_ptr<const DialogueDef> def)
        : m_def(std::move(def)) {}

    /// Starts from the first node on `variables`, which must outlive the walk. Returns the state it stops in.
    const DialogueState& start(Variables& variables);
    /// A line is over: moves on to the next node. Nothing at a choice or at the end.
    const DialogueState& advance();
    /// Takes the `visible`-th of the choices that are shown. Nothing, and false, for a position that is not
    /// one or when the state is not a choice.
    bool choose(usize visible);
    [[nodiscard]] const DialogueState& state() const noexcept { return m_state; }
    [[nodiscard]] bool ended() const noexcept { return m_state.kind == DialogueState::Kind::Ended; }
    /// The conversation this runner walks: its nodes, for a debug view.
    [[nodiscard]] const DialogueDef& definition() const noexcept { return *m_def; }

private:
    void settle(u32 node);

    std::shared_ptr<const DialogueDef> m_def;
    Variables* m_variables = nullptr;
    DialogueState m_state;
};

} // namespace teserra::scene
