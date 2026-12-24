#pragma once

#include "i_editor_plugin.hpp"
#include "play_controller.hpp"

#include <functional>

// ── EditorPlayControls ─────────────────────────────────────────────────────
//
// What plugins see of the PlayController. A plugin has one Play for both Play
// and Resume; which commands fit which mode is checked here and in
// PlayController, so a late command does nothing.
//
// Main thread only.

class EditorPlayControls final : public IPlayControls {
public:
    explicit EditorPlayControls(PlayController& play) : m_play(play) {}

    // Optional: may Play start now? The toolbar can't be clicked behind a
    // dialog, but a plugin can call Play at any moment, for example while
    // "Save changes?" is open or during a gizmo drag.
    std::function<bool()> canStartPlaying;

    void Play() override {
        switch (m_play.Current()) {
            case PlayController::Mode::Edit:
                if (!canStartPlaying || canStartPlaying()) m_play.Play();
                break;
            case PlayController::Mode::Paused: m_play.Resume(); break;
            case PlayController::Mode::Play:   break;
        }
    }

    // PlayController ignores these three in the wrong mode
    void Pause() override { m_play.Pause(); }
    void Step() override { m_play.StepOnce(); }
    void Stop() override { m_play.Stop(); }

    [[nodiscard]] EditorPlayState State() const override {
        switch (m_play.Current()) {
            case PlayController::Mode::Play:   return EditorPlayState::Playing;
            case PlayController::Mode::Paused: return EditorPlayState::Paused;
            case PlayController::Mode::Edit:   break;
        }
        return EditorPlayState::Editing;
    }

private:
    PlayController& m_play;
};