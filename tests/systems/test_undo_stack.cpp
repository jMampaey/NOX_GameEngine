#include <doctest/doctest.h>
#include "undo_stack.hpp"

#include <memory>
#include <string>

// ── UndoStack tests (Phase 20, Step 2) ─────────────────────────────────────
// Fake commands that set an int from `before` to `after`. No scene, no ImGui.

namespace {

struct World {
    int  value       = 0;
    bool failExecute = false; // the next Execute fails (e.g. the entity is gone)
    bool failUndo    = false;
};

class SetValue final : public ICommand {
public:
    SetValue(World& world, const int after, std::string label = "Set", const size_t bytes = 16)
        : m_world(world), m_before(world.value), m_after(after), m_label(std::move(label)), m_bytes(bytes) {}

    bool Execute() override {
        if (m_world.failExecute) return false;
        m_world.value = m_after;
        return true;
    }
    bool Undo() override {
        if (m_world.failUndo) return false;
        m_world.value = m_before;
        return true;
    }
    [[nodiscard]] std::string Label() const override { return m_label; }
    [[nodiscard]] size_t SizeBytes() const override { return m_bytes; }

    bool MergeWith(const ICommand& next) override {
        const auto* other = dynamic_cast<const SetValue*>(&next);
        if (!other || &other->m_world != &m_world) return false;
        m_after = other->m_after;
        m_bytes = other->m_bytes; // so the test can see the size being refreshed
        return true;
    }
    [[nodiscard]] bool IsNoOp() const override { return m_before == m_after; }

private:
    World&      m_world;
    int         m_before;
    int         m_after;
    std::string m_label;
    size_t      m_bytes;
};

// Never merges — to check a merge doesn't swallow other kinds of commands
class NoMerge final : public ICommand {
public:
    NoMerge(World& world, const int after) : m_world(world), m_before(world.value), m_after(after) {}
    bool Execute() override { m_world.value = m_after; return true; }
    bool Undo() override { m_world.value = m_before; return true; }
    [[nodiscard]] std::string Label() const override { return "NoMerge"; }
    [[nodiscard]] size_t SizeBytes() const override { return 8; }

private:
    World& m_world;
    int    m_before;
    int    m_after;
};

bool Set(UndoStack& stack, World& world, const int after, const char* label = "Set", const size_t bytes = 16) {
    return stack.Execute(std::make_unique<SetValue>(world, after, label, bytes));
}

} // namespace

TEST_SUITE("UndoStack - basics") {

    TEST_CASE("Execute applies and records; undo and redo walk back and forth in order") {
        World world;
        UndoStack stack;
        CHECK(Set(stack, world, 1, "One"));
        CHECK(Set(stack, world, 2, "Two"));
        CHECK(Set(stack, world, 3, "Three"));
        CHECK(world.value == 3);
        CHECK(stack.UndoCount() == 3);
        CHECK(stack.UndoLabel() == "Three");

        auto result = stack.Undo();
        CHECK(result.status == UndoStack::Status::Done);
        CHECK(result.label == "Three");
        CHECK(world.value == 2);
        stack.Undo();
        stack.Undo();
        CHECK(world.value == 0);
        CHECK_FALSE(stack.CanUndo());
        CHECK(stack.Undo().status == UndoStack::Status::Nothing);

        CHECK(stack.RedoLabel() == "One");
        stack.Redo();
        stack.Redo();
        CHECK(world.value == 2);
        result = stack.Redo();
        CHECK(result.label == "Three");
        CHECK(world.value == 3);
        CHECK(stack.Redo().status == UndoStack::Status::Nothing);
    }

    TEST_CASE("A new edit after an undo drops the redo branch") {
        World world;
        UndoStack stack;
        Set(stack, world, 1);
        Set(stack, world, 2);
        stack.Undo();
        CHECK(stack.RedoCount() == 1);

        Set(stack, world, 5);
        CHECK(stack.RedoCount() == 0);
        CHECK_FALSE(stack.CanRedo());
        CHECK(stack.TotalBytes() == 32); // the dropped step's bytes are gone too
        stack.Undo();
        CHECK(world.value == 1);
    }

    TEST_CASE("Null commands and commands whose Execute fails are not recorded") {
        World world;
        UndoStack stack;
        CHECK_FALSE(stack.Execute(nullptr));
        world.failExecute = true;
        CHECK_FALSE(Set(stack, world, 1));
        CHECK(world.value == 0);
        CHECK(stack.UndoCount() == 0);
        CHECK(stack.TotalBytes() == 0);
    }

    TEST_CASE("A step that can't be undone or redone is dropped and reported as Failed") {
        World world;
        UndoStack stack;
        Set(stack, world, 1, "One");
        Set(stack, world, 2, "Two");

        world.failUndo = true;
        const auto failed = stack.Undo();
        CHECK(failed.status == UndoStack::Status::Failed);
        CHECK(failed.label == "Two");
        CHECK(stack.UndoCount() == 1);
        CHECK(stack.RedoCount() == 0);
        CHECK(stack.TotalBytes() == 16);

        world.failUndo = false;
        CHECK(stack.Undo().status == UndoStack::Status::Done);
        CHECK(world.value == 0); // "One" still undid normally (from its own before-state)

        world.failExecute = true;
        CHECK(stack.Redo().status == UndoStack::Status::Failed);
        CHECK(stack.RedoCount() == 0);
        CHECK(stack.TotalBytes() == 0);
    }

    TEST_CASE("Clear forgets everything") {
        World world;
        UndoStack stack;
        Set(stack, world, 1);
        Set(stack, world, 2);
        stack.Undo();
        stack.BeginMerge(7);
        stack.Clear();
        CHECK_FALSE(stack.CanUndo());
        CHECK_FALSE(stack.CanRedo());
        CHECK_FALSE(stack.IsMerging());
        CHECK(stack.TotalBytes() == 0);
        CHECK(stack.UndoLabel().empty());
        CHECK(stack.RedoLabel().empty());
    }
}

TEST_SUITE("UndoStack - merging") {

    TEST_CASE("A drag is one step: every edit between BeginMerge and EndMerge folds into the first") {
        World world;
        UndoStack stack;
        stack.BeginMerge(42);
        for (int v = 1; v <= 60; ++v) {
            stack.BeginMerge(42); // called every frame: the same key changes nothing
            Set(stack, world, v, "Drag", static_cast<size_t>(v));
        }
        stack.EndMerge();

        CHECK(world.value == 60);
        CHECK(stack.UndoCount() == 1);
        CHECK(stack.TotalBytes() == 60); // the size was refreshed after each merge
        stack.Undo();
        CHECK(world.value == 0);
        stack.Redo();
        CHECK(world.value == 60);
    }

    TEST_CASE("A drag that ends where it started pushes nothing") {
        World world;
        world.value = 5;
        UndoStack stack;
        Set(stack, world, 6, "Earlier");

        stack.BeginMerge(1);
        Set(stack, world, 9);
        Set(stack, world, 6); // back to the start of the drag
        stack.EndMerge();

        CHECK(stack.UndoCount() == 1);
        CHECK(stack.UndoLabel() == "Earlier");
        CHECK(stack.TotalBytes() == 16);
    }

    TEST_CASE("A command the open step won't merge becomes its own step") {
        World world;
        UndoStack stack;
        stack.BeginMerge(1);
        Set(stack, world, 1);
        stack.Execute(std::make_unique<NoMerge>(world, 2));
        Set(stack, world, 3); // NoMerge is now the top: SetValue can't merge into it
        stack.EndMerge();
        CHECK(stack.UndoCount() == 3);
    }

    TEST_CASE("A new key closes the previous merge; edits before BeginMerge stay separate") {
        World world;
        UndoStack stack;
        Set(stack, world, 1, "Before");
        stack.BeginMerge(1);
        Set(stack, world, 2, "DragA");
        Set(stack, world, 3, "DragA");
        stack.BeginMerge(2);
        Set(stack, world, 4, "DragB");
        Set(stack, world, 5, "DragB");
        stack.EndMerge();

        CHECK(stack.UndoCount() == 3);
        stack.Undo();
        CHECK(world.value == 3);
        stack.Undo();
        CHECK(world.value == 1);
    }

    TEST_CASE("Undo in the middle of a drag closes the merge first") {
        World world;
        UndoStack stack;
        stack.BeginMerge(1);
        Set(stack, world, 1);
        Set(stack, world, 2);
        stack.Undo();
        CHECK_FALSE(stack.IsMerging());
        CHECK(world.value == 0);

        Set(stack, world, 7); // a new step, not merged into the undone one
        CHECK(stack.UndoCount() == 1);
        CHECK(stack.RedoCount() == 0);
    }

    TEST_CASE("An empty merge pushes nothing") {
        UndoStack stack;
        stack.BeginMerge(3);
        stack.EndMerge();
        CHECK(stack.UndoCount() == 0);
        stack.EndMerge(); // closing twice is harmless
    }
}

TEST_SUITE("UndoStack - frozen (Play mode)") {

    TEST_CASE("Frozen: edits apply but are not recorded; undo and redo do nothing; unfreezing keeps the history") {
        World world;
        UndoStack stack;
        Set(stack, world, 1, "One");
        Set(stack, world, 2, "Two");
        stack.Undo();

        stack.SetFrozen(true);
        CHECK_FALSE(stack.CanUndo());
        CHECK_FALSE(stack.CanRedo());
        CHECK(stack.UndoLabel().empty());
        CHECK(Set(stack, world, 50));
        CHECK(world.value == 50);
        CHECK(stack.Undo().status == UndoStack::Status::Nothing);
        CHECK(stack.Redo().status == UndoStack::Status::Nothing);
        CHECK(world.value == 50);

        // Stop: the scene goes back to its pre-Play state…
        world.value = 1;
        stack.SetFrozen(false);
        // …and the history before Play still works, redo branch included
        CHECK(stack.UndoCount() == 1);
        CHECK(stack.RedoCount() == 1);
        CHECK(stack.RedoLabel() == "Two");
        stack.Redo();
        CHECK(world.value == 2);
    }

    TEST_CASE("Freezing closes an open merge") {
        World world;
        UndoStack stack;
        stack.BeginMerge(1);
        Set(stack, world, 1);
        stack.SetFrozen(true);
        CHECK_FALSE(stack.IsMerging());
        stack.SetFrozen(false);
        CHECK(stack.UndoCount() == 1);
    }
}

TEST_SUITE("UndoStack - limits") {

    TEST_CASE("Step limit: the oldest steps go first") {
        World world;
        UndoStack stack(3, UndoStack::kDefaultMaxBytes);
        for (int v = 1; v <= 5; ++v) Set(stack, world, v);
        CHECK(stack.UndoCount() == 3);
        CHECK(stack.TotalBytes() == 48);
        stack.Undo();
        stack.Undo();
        stack.Undo();
        CHECK(world.value == 2); // steps 1 and 2 were dropped
        CHECK_FALSE(stack.CanUndo());
    }

    TEST_CASE("Byte limit: the oldest steps go first, the newest always stays") {
        World world;
        UndoStack stack(100, 100);
        Set(stack, world, 1, "A", 40);
        Set(stack, world, 2, "B", 40);
        Set(stack, world, 3, "C", 40); // 120 > 100: A goes
        CHECK(stack.UndoCount() == 2);
        CHECK(stack.TotalBytes() == 80);

        Set(stack, world, 4, "Huge", 500); // over the limit on its own: kept, everything else goes
        CHECK(stack.UndoCount() == 1);
        CHECK(stack.UndoLabel() == "Huge");
        CHECK(stack.TotalBytes() == 500);
    }

    TEST_CASE("A merge that grows past the byte limit trims older steps") {
        World world;
        UndoStack stack(100, 100);
        Set(stack, world, 1, "Old", 60);
        stack.BeginMerge(1);
        Set(stack, world, 2, "Drag", 10);
        Set(stack, world, 3, "Drag", 50); // merged step is now 50: 60 + 50 > 100
        stack.EndMerge();
        CHECK(stack.UndoCount() == 1);
        CHECK(stack.UndoLabel() == "Drag");
        CHECK(stack.TotalBytes() == 50);
    }

    TEST_CASE("Bytes stay consistent through undo and redo") {
        World world;
        UndoStack stack;
        Set(stack, world, 1, "A", 10);
        Set(stack, world, 2, "B", 20);
        stack.Undo();
        CHECK(stack.TotalBytes() == 30); // redo steps count too
        stack.Redo();
        CHECK(stack.TotalBytes() == 30);
    }
}