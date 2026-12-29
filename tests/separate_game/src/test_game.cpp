#include "component_registry.hpp"
#include "i_game_module.hpp"
#include "log.hpp"
#include "marker_check.hpp"

// Says one line on the first frame. 'nox test-game' looks for it in the log of
// the packaged game: the line means that this game.dll was loaded, that its
// component was registered, and that the component came out of this game's scene.
class TestGame : public IGameModule {
public:
    bool Init(const GameContext& context) override {
        m_ctx = context;
        if (m_ctx.components) RegisterAllComponents(*m_ctx.components, ComponentOwner::Game);
        return true;
    }

    void Update(float) override {
        if (m_checked || !m_ctx.scene) return;
        m_checked = true;
        if (HasMarker(*m_ctx.scene, 42)) Log::Info("Separate game: everything is there");
        else Log::Error("Separate game: no separate_game.Marker with its value in the scene");
    }

    void Shutdown() override {}
    void SaveState(StateBlob&) override {}
    void LoadState(const StateBlob&) override {}

private:
    GameContext m_ctx;
    bool        m_checked = false;
};

extern "C" __declspec(dllexport) IGameModule* CreateGame() { return new TestGame(); }
extern "C" __declspec(dllexport) void         DestroyGame(const IGameModule* game) { delete game; }