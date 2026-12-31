#pragma once

namespace eyetimer {

enum class TimerState {
    Waiting,
    Focus,
    Rest,
};

struct TimerConfig {
    long long focusMs = 0;
    long long idleResetMs = 0;
    long long restMs = 0;

    static TimerConfig fromMinutesSeconds(int focusMinutes, int idleResetMinutes, int restSeconds);
    void validate() const;
};

struct EngineTickResult {
    TimerState state;
    bool focusStarted;
    bool restStarted;
    bool restEnded;
    bool resetToWaiting;
};

/// 护眼计时状态机。所有时间由调用方传入，便于独立测试。
class FocusEngine {
public:
    FocusEngine(const TimerConfig& config, long long nowMs, long long lastInputMs);

    TimerState state() const { return state_; }
    const TimerConfig& config() const { return config_; }

    long long focusRemainingMs(long long nowMs) const;
    long long restRemainingMs(long long nowMs) const;
    long long restTotalMs() const { return restTotalMs_; }

    EngineTickResult tick(long long nowMs, long long lastInputMs);
    bool resetForAway(long long nowMs);
    bool dismissRest(long long nowMs);
    void updateConfig(const TimerConfig& config, long long nowMs);

private:
    void enterWaiting(long long waitEnteredMs);

    TimerConfig config_;
    TimerState state_ = TimerState::Waiting;
    long long focusStartMs_ = 0;
    long long focusDeadlineMs_ = 0;
    long long restEndMs_ = 0;
    long long restTotalMs_ = 0;
    long long waitEnteredMs_ = 0;
};

} // namespace eyetimer
