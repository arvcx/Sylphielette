#pragma once

#include <functional>
#include <utility>

#include "Bot/Automation/AutomationManager.hpp"
#include "Bot/Farming/FarmingEngine.hpp"

namespace zephyr::bot {

class DirtFarmTask final : public AutomationTask {
public:
    using Completion = std::function<void(Bot&)>;
    explicit DirtFarmTask(Completion completion = {}, bool layered = false)
        : completion_(std::move(completion)), layered_(layered) {}

    static constexpr const char* kName = "dirt-farm";
    const char* name() const override { return kName; }
    core::Status start(Bot& bot) override;
    TaskState update(Bot& bot, uint64_t now) override;
    void stop(Bot& bot) override;
    bool restartable() const override { return false; }

private:
    Completion completion_;
    bool layered_;
    enum class Phase { SurveyLeft, SurveyRight, Build, Lower, Harvest, Respawn, Upper };
    enum class Work { Clear, Plant, Harvest, Build, Enter };
    struct TileWork {
        int32_t x;
        int32_t y;
        Work kind;
    };

    core::Status planLayers(Bot& bot);
    TaskState updateLayers(Bot& bot, uint64_t now);
    TaskState doWork(Bot& bot, const TileWork& work, uint64_t now);
    void advanceWork();
    std::vector<TileWork> lower_;
    std::vector<TileWork> crops_;
    std::vector<TileWork> upper_;
    size_t workIndex_ = 0;
    size_t upperIndex_ = 0;
    GrowthClock growth_;
    int32_t doorX_ = -1;
    uint64_t respawnDeadline_ = 0;
    uint64_t movementDeadline_ = 0;
    size_t bestPathSize_ = 0;
    bool finishingLower_ = true;
    bool replantPending_ = false;

    std::string world_;
    int32_t width_ = 0;
    int32_t walkY_ = 0;
    int32_t column_ = 0;
    Phase phase_ = Phase::SurveyLeft;
    uint16_t previousTile_ = 0;
    int32_t previousHealth_ = -1;
    unsigned attempts_ = 0;
    uint64_t nextActionAt_ = 0;
    uint64_t punchProgressDeadline_ = 0;
    bool workingOnRoof_ = false;
};

} // namespace zephyr::bot
