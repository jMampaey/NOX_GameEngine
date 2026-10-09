#include "undo_stack.hpp"

#include <utility>

UndoStack::UndoStack(const size_t maxSteps, const size_t maxBytes)
    : m_maxSteps(maxSteps > 0 ? maxSteps : 1), m_maxBytes(maxBytes) {}

bool UndoStack::Execute(std::unique_ptr<ICommand> command) {
    if (!command) return false;
    if (!command->Execute()) return false;
    if (m_frozen) return true; // applied, not recorded

    // A new edit: the redo branch is gone
    for (const Entry& entry : m_redo) m_bytes -= entry.bytes;
    m_redo.clear();

    // Inside a merge: fold into the merge's step if it accepts
    if (m_mergeOpen && m_mergeHasCommand && !m_undo.empty()) {
        Entry& top = m_undo.back();
        if (top.command->MergeWith(*command)) {
            m_bytes -= top.bytes;
            top.bytes = top.command->SizeBytes();
            m_bytes += top.bytes;
            Trim();
            return true;
        }
    }

    Entry entry;
    entry.bytes   = command->SizeBytes();
    entry.command = std::move(command);
    m_bytes += entry.bytes;
    m_undo.push_back(std::move(entry));
    if (m_mergeOpen) m_mergeHasCommand = true;

    Trim();
    return true;
}

UndoStack::Result UndoStack::Undo() {
    Result result;
    if (m_frozen) return result;
    EndMerge();
    if (m_undo.empty()) return result;

    Entry entry = std::move(m_undo.back());
    m_undo.pop_back();
    result.label        = entry.command->Label();
    result.changesScene = entry.command->ChangesScene();

    if (!entry.command->Undo()) {
        m_bytes -= entry.bytes;
        result.status = Status::Failed;
        return result;
    }
    m_redo.push_back(std::move(entry));
    result.status = Status::Done;
    return result;
}

UndoStack::Result UndoStack::Redo() {
    Result result;
    if (m_frozen) return result;
    EndMerge();
    if (m_redo.empty()) return result;

    Entry entry = std::move(m_redo.back());
    m_redo.pop_back();
    result.label        = entry.command->Label();
    result.changesScene = entry.command->ChangesScene();

    if (!entry.command->Execute()) {
        m_bytes -= entry.bytes;
        result.status = Status::Failed;
        return result;
    }
    m_undo.push_back(std::move(entry));
    result.status = Status::Done;
    return result;
}

void UndoStack::BeginMerge(const uint64_t key) {
    if (m_mergeOpen && m_mergeKey == key) return;
    EndMerge();
    m_mergeOpen       = true;
    m_mergeHasCommand = false;
    m_mergeKey        = key;
}

void UndoStack::EndMerge() {
    if (!m_mergeOpen) return;
    // A drag that ended where it started: the scene already equals the
    // before-state, so the step is simply dropped (no Undo call needed)
    if (m_mergeHasCommand && !m_undo.empty() && m_undo.back().command->IsNoOp()) {
        m_bytes -= m_undo.back().bytes;
        m_undo.pop_back();
    }
    m_mergeOpen       = false;
    m_mergeHasCommand = false;
    m_mergeKey        = 0;
}

void UndoStack::SetFrozen(const bool frozen) {
    if (frozen) EndMerge();
    m_frozen = frozen;
}

void UndoStack::Clear() {
    m_mergeOpen       = false;
    m_mergeHasCommand = false;
    m_mergeKey        = 0;
    m_undo.clear();
    m_redo.clear();
    m_bytes = 0;
}

std::string UndoStack::UndoLabel() const {
    return CanUndo() ? m_undo.back().command->Label() : std::string();
}

std::string UndoStack::RedoLabel() const {
    return CanRedo() ? m_redo.back().command->Label() : std::string();
}

void UndoStack::Trim() {
    // Oldest first; the newest step (the one just recorded) always stays.
    // Redo steps only exist right after an undo, and Execute just cleared
    // them, so only the undo list needs trimming.
    while (m_undo.size() > 1 && (m_undo.size() > m_maxSteps || m_bytes > m_maxBytes)) {
        m_bytes -= m_undo.front().bytes;
        m_undo.pop_front();
    }
}