#include "eye_timer_core.h"

#include <algorithm>
#include <stdexcept>

namespace eyetimer {

TimerConfig TimerConfig::fromMinutesSeconds(int focusMinutes, int idleResetMinutes, int restSeconds) {
    TimerConfig cfg;
    cfg.focusMs = (long long)focusMinutes * 60LL * 1000LL;
    cfg.idleResetMs = (long long)idleResetMinutes * 60LL * 1000LL;
    cfg.restMs = (long long)restSeconds * 1000LL;
    return cfg;
}

void TimerConfig::validate() const {
    if (focusMs <= 0) throw std::invalid_argument("focus duration must be positive");
    if (idleResetMs <= 0) throw std::invalid_argument("idle reset must be positive");
    if (restMs <= 0) throw std::invalid_argument("rest duration must be positive");
}

FocusEngine::FocusEngine(const TimerConfig& config, long long nowMs, long long lastInputMs)
    : config_(config) {
    config_.validate();

    long long idle = std::max(0LL, nowMs - lastInputMs);
    if (idle < config_.idleResetMs) {
        state_ = TimerState::Focus;
        focusStartMs_ = lastInputMs;
        focusDeadlineMs_ = lastInputMs + config_.focusMs;
    } else {
        state_ = TimerState::Waiting;
        waitEnteredMs_ = nowMs;
    }
}

long long FocusEngine::focusRemainingMs(long long nowMs) const {
    return state_ == TimerState::Focus ? std::max(0LL, focusDeadlineMs_ - nowMs) : 0;
}

long long FocusEngine::restRemainingMs(long long nowMs) const {
    return state_ == TimerState::Rest ? std::max(0LL, restEndMs_ - nowMs) : 0;
}

EngineTickResult FocusEngine::tick(long long nowMs, long long lastInputMs) {
    switch (state_) {
        case TimerState::Focus: {
            long long idle = std::max(0LL, nowMs - lastInputMs);
            if (idle >= config_.idleResetMs) {
                enterWaiting(nowMs);
                return { state_, false, false, false, true };
            }
            if (nowMs >= focusDeadlineMs_) {
                state_ = TimerState::Rest;
                restTotalMs_ = config_.restMs;
                restEndMs_ = nowMs + restTotalMs_;
                return { state_, false, true, false, false };
            }
            return { state_, false, false, false, false };
        }
        case TimerState::Rest:
            if (nowMs >= restEndMs_) {
                enterWaiting(restEndMs_);
                return { state_, false, false, true, false };
            }
            return { state_, false, false, false, false };
        default:
            if (lastInputMs > waitEnteredMs_ && nowMs - lastInputMs < config_.idleResetMs) {
                state_ = TimerState::Focus;
                focusStartMs_ = lastInputMs;
                focusDeadlineMs_ = lastInputMs + config_.focusMs;
                return { state_, true, false, false, false };
            }
            return { state_, false, false, false, false };
    }
}

bool FocusEngine::resetForAway(long long nowMs) {
    bool wasActive = state_ != TimerState::Waiting;
    enterWaiting(nowMs);
    return wasActive;
}

bool FocusEngine::dismissRest(long long nowMs) {
    if (state_ != TimerState::Rest) return false;
    enterWaiting(nowMs);
    return true;
}

void FocusEngine::updateConfig(const TimerConfig& config, long long nowMs) {
    config.validate();
    (void)nowMs;
    config_ = config;
    if (state_ == TimerState::Focus)
        focusDeadlineMs_ = focusStartMs_ + config_.focusMs;
}

void FocusEngine::enterWaiting(long long waitEnteredMs) {
    state_ = TimerState::Waiting;
    waitEnteredMs_ = waitEnteredMs;
}

} // namespace eyetimer
