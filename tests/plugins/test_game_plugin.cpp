#include "i_game_plugin.hpp"

// ── Test game plugin ───────────────────────────────────────────────────────
// Built into bin/test_plugins/game_good.dll for test_game_plugins.cpp. Shows
// the overlay in Start, hides it in Update when it's on, shows it in Stop.
// How broken DLLs are handled is tested with the editor's test plugins: the
// loader is the same.

namespace {

    class TestGamePlugin final : public IGamePlugin {
    public:
        [[nodiscard]] const char* Name() const override { return "Test game plugin"; }

        bool Start(const GamePluginContext& context) override {
            m_context = context;
            if (!context.stats || !context.log) return false;
            context.log(context.logUser, GamePluginLogLevel::Info, "hello");
            context.stats->SetVisible(true);
            return true;
        }
        void Update() override {
            if (m_context.stats->IsVisible()) m_context.stats->SetVisible(false);
        }
        void Stop() override { m_context.stats->SetVisible(true); }

    private:
        GamePluginContext m_context;
    };

} // namespace

NOX_GAME_PLUGIN(TestGamePlugin)