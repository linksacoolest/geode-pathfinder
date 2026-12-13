#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <vector>
#include <algorithm>

using namespace geode::prelude;

struct SimNode {
    float x = 0.f, y = 0.f, yVel = 0.f;
    bool upsideDown = false, grounded = false;
    std::vector<bool> inputs;
};

struct PathState {
    bool isBotActive = false;
    bool currentHold = false;
    bool autoSafeMode = true;
    std::vector<bool> safePath;
};

static PathState g_path;

static std::vector<bool> computeDeathlessPath(PlayLayer* pl) {
    if (!pl || !pl->m_objects) return {};
    std::vector<CCRect> hazards;
    CCObject* obj = nullptr;
    CCARRAY_FOREACH(pl->m_objects, obj) {
        auto gameObj = typeinfo_cast<GameObject*>(obj);
        if (gameObj && gameObj->m_objectType == GameObjectType::Hazard) {
            hazards.push_back(gameObj->getObjectRect());
        }
    }

    float levelEndX = pl->m_levelLength > 0.f ? pl->m_levelLength : 15000.f;
    const float dt = 1.f / 240.f, speedX = 311.58f, gravity = -2790.f, jumpVel = 605.f, groundY = 105.f;
    std::vector<SimNode> beam = {{0.f, groundY, 0.f, false, true, {}}};

    for (int tick = 0; tick < 240 * 120; ++tick) {
        std::vector<SimNode> nextBeam;
        for (const auto& node : beam) {
            if (node.x >= levelEndX) return node.inputs;
            for (int action = 0; action <= 1; ++action) {
                bool hold = (action == 1);
                SimNode next = node;
                next.inputs.push_back(hold);
                next.x += speedX * dt;
                if (hold && next.grounded) {
                    next.yVel = next.upsideDown ? -jumpVel : jumpVel;
                    next.grounded = false;
                }
                next.yVel += (next.upsideDown ? -gravity : gravity) * dt;
                next.y += next.yVel * dt;
                if (!next.upsideDown && next.y <= groundY) {
                    next.y = groundY; next.yVel = 0.f; next.grounded = true;
                }
                CCRect playerBox(next.x - 12.f, next.y - 12.f, 24.f, 24.f);
                bool died = false;
                for (const auto& hz : hazards) {
                    if (hz.origin.x > next.x + 60.f || hz.origin.x + hz.size.width < next.x - 60.f) continue;
                    if (playerBox.intersectsRect(hz)) { died = true; break; }
                }
                if (!died && next.y < 1200.f) nextBeam.push_back(std::move(next));
            }
        }
        if (nextBeam.empty()) return beam.front().inputs;
        std::sort(nextBeam.begin(), nextBeam.end(), [](const SimNode& a, const SimNode& b) { return a.x > b.x; });
        if (nextBeam.size() > 60) nextBeam.resize(60);
        beam = std::move(nextBeam);
    }
    return beam.empty() ? std::vector<bool>{} : beam.front().inputs;
}

class $modify(PathfinderPlayLayer, PlayLayer) {
    struct Fields { int currentTick = 0; };
    bool init(GJGameLevel* level, bool useReplay, bool dontCreateObjects) {
        if (!PlayLayer::init(level, useReplay, dontCreateObjects)) return false;
        m_fields->currentTick = 0; g_path.currentHold = false;
        return true;
    }
    void resetLevel() {
        PlayLayer::resetLevel();
        m_fields->currentTick = 0; g_path.currentHold = false;
    }
    void levelComplete() {
        if (g_path.isBotActive && g_path.autoSafeMode) {
            Notification::create("Auto Safe Mode: Completion blocked", NotificationIcon::Info)->show();
            this->onQuit();
            return;
        }
        PlayLayer::levelComplete();
    }
};

class $modify(PathfinderGameLayer, GJBaseGameLayer) {
    void processCommands(float dt) {
        GJBaseGameLayer::processCommands(dt);
        if (!g_path.isBotActive || g_path.safePath.empty()) return;
        auto pl = typeinfo_cast<PathfinderPlayLayer*>(this);
        if (!pl) return;
        int tick = pl->m_fields->currentTick++;
        if (tick < static_cast<int>(g_path.safePath.size())) {
            bool shouldHold = g_path.safePath[tick];
            if (shouldHold != g_path.currentHold) {
                g_path.currentHold = shouldHold;
                this->handleButton(shouldHold, 1, true);
            }
        }
    }
};

class $modify(PathfinderPauseLayer, PauseLayer) {
    struct Fields { CCMenuItemSpriteExtra* safeModeBtn = nullptr; };
    ButtonSprite* createSafeModeSprite(bool enabled) {
        return ButtonSprite::create(enabled ? "Safe: ON" : "Safe: OFF", "goldFont.fnt", enabled ? "GJ_button_01.png" : "GJ_button_06.png", 0.65f);
    }
    void customSetup() {
        PauseLayer::customSetup();
        auto menu = this->getChildByID("right-button-menu");
        if (!menu) return;
        auto runSpr = ButtonSprite::create("Pathfind", "goldFont.fnt", "GJ_button_01.png", 0.7f);
        auto runBtn = CCMenuItemSpriteExtra::create(runSpr, this, menu_selector(PathfinderPauseLayer::onRunPathfinder));
        runBtn->setID("pathfinder-run-btn"_spr);
        menu->addChild(runBtn);

        auto safeSpr = this->createSafeModeSprite(g_path.autoSafeMode);
        auto safeBtn = CCMenuItemSpriteExtra::create(safeSpr, this, menu_selector(PathfinderPauseLayer::onToggleSafeMode));
        safeBtn->setID("pathfinder-safemode-btn"_spr);
        m_fields->safeModeBtn = safeBtn;
        menu->addChild(safeBtn);
        menu->updateLayout();
    }
    void onToggleSafeMode(CCObject*) {
        g_path.autoSafeMode = !g_path.autoSafeMode;
        if (m_fields->safeModeBtn) m_fields->safeModeBtn->setNormalImage(this->createSafeModeSprite(g_path.autoSafeMode));
        Notification::create(fmt::format("Auto Safe Mode: {}", g_path.autoSafeMode ? "ON" : "OFF"), g_path.autoSafeMode ? NotificationIcon::Success : NotificationIcon::Warning)->show();
    }
    void onRunPathfinder(CCObject*) {
        auto pl = PlayLayer::get();
        if (!pl) return;
        g_path.safePath = computeDeathlessPath(pl);
        g_path.isBotActive = !g_path.safePath.empty();
        g_path.currentHold = false;
        pl->resetLevel();
        this->onResume(nullptr);
    }
};