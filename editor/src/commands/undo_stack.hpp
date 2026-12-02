#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

// ── ICommand ───────────────────────────────────────────────────────────────
//
// One undoable editor edit (Phase 20, Decision B). A command holds everything
// it needs as plain data — entity UUIDs, component bytes, asset IDs — never
// an EntityID or a pointer into the scene, so it still works after the
// entity it touches was deleted and restored by another undo (Decision A).
//
// Execute and Undo return false when the edit can't be applied any more
// (its entity or asset is gone). The stack then drops the command and tells
// the caller, who shows a warning — it never crashes.

class ICommand {
public:
    virtual ~ICommand() = default;

    // Applies the edit (first time and every redo)
    virtual bool Execute() = 0;

    // Reverts it
    virtual bool Undo() = 0;

    // Shown in the Edit menu after "Undo " / "Redo ": e.g. Move "Box"
    [[nodiscard]] virtual std::string Label() const = 0;

    // Rough memory held by the command, for the stack's byte limit
    [[nodiscard]] virtual size_t SizeBytes() const = 0;

    // Merging (gizmo and slider drags, one step per drag). While a merge is
    // open, every newly executed command is offered to the previous one: if
    // this returns true, `next` (already executed) has been absorbed — this
    // command takes over its after-state, and `next` is thrown away. Only
    // merge commands that edit the same thing.
    virtual bool MergeWith(const ICommand& next) {
        (void)next;
        return false;
    }

    // True if, after merging, the command changes nothing (a drag that ended
    // where it started). Such a step is dropped when its merge closes.
    [[nodiscard]] virtual bool IsNoOp() const { return false; }

    // False for edits outside the scene (material assets, Phase 20 Step 5):
    // they must not mark the scene document dirty
    [[nodiscard]] virtual bool ChangesScene() const { return true; }
};

// ── UndoStack ──────────────────────────────────────────────────────────────
//
// The editor's single undo history for scene and material edits (Phase 20).
// Knows nothing about ImGui or the scene — only ICommand — so it is tested
// with fake commands.
//
//   - Execute runs a command and records it. A new edit after an undo drops
//     the redo list (the redo branch).
//   - Merges: BeginMerge(key) on drag start, EndMerge on release. Commands
//     executed in between collapse into one step. Calling BeginMerge with the
//     key that's already open does nothing, so it may be called every frame.
//   - Frozen (Play mode): Execute still applies commands but records nothing,
//     and Undo / Redo do nothing. Play edits are thrown away on Stop, which
//     restores the scene with the same entity UUIDs, so the history stays valid.
//   - Limits: at most maxSteps steps and maxBytes bytes; the oldest steps go
//     first. The newest step is always kept, however big.
//
// Main thread only.

class UndoStack {
public:
    static constexpr size_t kDefaultMaxSteps = 200;
    static constexpr size_t kDefaultMaxBytes = 64u * 1024u * 1024u;

    explicit UndoStack(size_t maxSteps = kDefaultMaxSteps, size_t maxBytes = kDefaultMaxBytes);

    // What Undo / Redo did
    enum class Status : uint32_t {
        Done,    // the step was undone / redone
        Nothing, // nothing to undo / redo, or frozen
        Failed,  // the step could not be applied; it was dropped
    };
    struct Result {
        Status      status = Status::Nothing;
        std::string label;  // the step's label (Done and Failed)
        bool        changesScene = false; // the step's ICommand::ChangesScene (Done and Failed)
    };

    // Runs the command. On success it is recorded (or merged into the open
    // merge's step) and true is returned; if its Execute fails it is thrown
    // away and nothing is recorded. A null command returns false.
    bool Execute(std::unique_ptr<ICommand> command);

    Result Undo();
    Result Redo();

    void BeginMerge(uint64_t key);
    void EndMerge();
    [[nodiscard]] bool IsMerging() const { return m_mergeOpen; }

    void SetFrozen(bool frozen);
    [[nodiscard]] bool IsFrozen() const { return m_frozen; }

    // Forgets every step (New / Open / scene reload)
    void Clear();

    [[nodiscard]] bool CanUndo() const { return !m_frozen && !m_undo.empty(); }
    [[nodiscard]] bool CanRedo() const { return !m_frozen && !m_redo.empty(); }

    // Labels of the steps Undo / Redo would apply; empty if there is none
    [[nodiscard]] std::string UndoLabel() const;
    [[nodiscard]] std::string RedoLabel() const;

    [[nodiscard]] size_t UndoCount() const { return m_undo.size(); }
    [[nodiscard]] size_t RedoCount() const { return m_redo.size(); }
    [[nodiscard]] size_t TotalBytes() const { return m_bytes; }

private:
    struct Entry {
        std::unique_ptr<ICommand> command;
        size_t                    bytes = 0;
    };

    void Trim();

    std::deque<Entry>  m_undo; // oldest first
    std::vector<Entry> m_redo; // the step Redo applies is at the back

    size_t m_maxSteps;
    size_t m_maxBytes;
    size_t m_bytes = 0; // both lists

    bool     m_frozen          = false;
    bool     m_mergeOpen       = false;
    bool     m_mergeHasCommand = false; // m_undo.back() belongs to the open merge
    uint64_t m_mergeKey        = 0;
};