#include "eye_timer_core.h"

#include <iostream>

using namespace eyetimer;

static int g_passed = 0;
static int g_failed = 0;

static void check(bool condition, const char* name) {
    if (condition) {
        ++g_passed;
    } else {
        ++g_failed;
        std::cout << "FAIL: " << name << "\n";
    }
}

int main() {
    const long long t0 = 10'000'000LL;
    const long long focus = 20LL * 60'000LL;
    const long long idleReset = 5LL * 60'000LL;
    const long long rest = 60'000LL;
    const TimerConfig cfg = TimerConfig::fromMinutesSeconds(20, 5, 60);

    // 1. 启动时最近一次操作在阈值内：倒推起算
    {
        FocusEngine e(cfg, t0, t0 - 2 * 60'000LL);
        check(e.state() == TimerState::Focus, "start: recent input -> Focus");
        check(e.focusRemainingMs(t0) == focus - 2 * 60'000LL, "start: retroactive start");
    }

    // 2. 启动时已经空闲超过阈值：Waiting，且不因旧输入起算
    {
        FocusEngine e(cfg, t0, t0 - idleReset);
        check(e.state() == TimerState::Waiting, "start: idle >= threshold -> Waiting");
        auto r = e.tick(t0 + 1000, t0 - idleReset);
        check(r.state == TimerState::Waiting && !r.focusStarted, "start: old input ignored");
    }

    // 3. 持续操作到 20 分钟：进入 Rest
    {
        FocusEngine e(cfg, t0, t0);
        for (int m = 1; m < 20; ++m) {
            auto r = e.tick(t0 + m * 60'000LL, t0 + m * 60'000LL);
            check(!r.restStarted && e.state() == TimerState::Focus,
                  "continuous: minute still Focus");
        }
        auto finalResult = e.tick(t0 + focus, t0 + focus);
        check(finalResult.restStarted && e.state() == TimerState::Rest,
              "continuous: 20m -> Rest");
        check(e.restRemainingMs(t0 + focus) == rest, "rest: remaining starts at 60s");
    }

    // 4. 5 分钟空档清零，下一次操作从 0 起算
    {
        FocusEngine e(cfg, t0, t0);
        auto r = e.tick(t0 + idleReset, t0);
        check(r.resetToWaiting && e.state() == TimerState::Waiting,
              "idle: 5m gap resets");
        auto r2 = e.tick(t0 + idleReset + 500, t0 + idleReset + 500);
        check(r2.focusStarted && e.state() == TimerState::Focus,
              "idle: next input restarts");
        check(e.focusRemainingMs(t0 + idleReset + 500) == focus,
              "idle: restarted from zero");
    }

    // 5. 4 分 59 秒的空档不清零（到期时仍按持续操作处理）
    {
        FocusEngine e(cfg, t0, t0);
        long long last = t0 + 15 * 60'000LL + 1000;
        auto r = e.tick(t0 + focus, last);
        check(r.restStarted, "idle: 4:59 gap at deadline still Rest");

        FocusEngine e2(cfg, t0, t0);
        auto r2 = e2.tick(t0 + 4 * 60'000LL + 59'000, t0);
        check(!r2.resetToWaiting && e2.state() == TimerState::Focus,
              "idle: 4:59 gap no reset");
    }

    // 6. 恰好 5 分钟：清零且不弹
    {
        FocusEngine e(cfg, t0, t0);
        auto r = e.tick(t0 + focus, t0 + 15 * 60'000LL);
        check(r.resetToWaiting && !r.restStarted && e.state() == TimerState::Waiting,
              "idle: exactly 5m at deadline resets");
    }

    // 7. Rest 期间输入不干预；Rest 结束后的操作才重新起算
    {
        FocusEngine e(cfg, t0, t0);
        auto start = e.tick(t0 + focus, t0 + focus);
        check(start.restStarted, "rest: started");
        long long restStart = t0 + focus;
        auto r = e.tick(restStart + 30'000, restStart + 29'000);
        check(r.state == TimerState::Rest && !r.restEnded, "rest: input ignored");
        auto end = e.tick(restStart + rest + 1000, restStart + 50'000);
        check(end.restEnded && e.state() == TimerState::Waiting, "rest: ends after 60s");
        auto duringInput = e.tick(restStart + rest + 2000, restStart + 50'000);
        check(duringInput.state == TimerState::Waiting,
              "rest: input during rest does not restart");
        auto afterInput = e.tick(restStart + rest + 3000, restStart + rest + 500);
        check(afterInput.focusStarted, "rest: input after rest restarts focus");
        check(e.focusRemainingMs(restStart + rest + 3000) == focus - 2500,
              "rest: focus starts at actual input time");
    }

    // 8. 用户关闭弹窗：结束本轮休息，下一次操作重新起算
    {
        FocusEngine e(cfg, t0, t0);
        e.tick(t0 + focus, t0 + focus);
        long long dismissAt = t0 + focus + 5000;
        check(e.dismissRest(dismissAt), "dismiss: returns true in Rest");
        check(e.state() == TimerState::Waiting, "dismiss: -> Waiting");
        check(!e.dismissRest(dismissAt + 1000), "dismiss: returns false when not Rest");
        auto r = e.tick(dismissAt + 2000, dismissAt - 1000);
        check(r.state == TimerState::Waiting, "dismiss: input before dismiss ignored");
        auto r2 = e.tick(dismissAt + 3000, dismissAt + 2500);
        check(r2.focusStarted, "dismiss: next input starts focus");
    }

    // 9. 锁屏/睡眠：一律清零（专注与休息都适用）
    {
        FocusEngine e(cfg, t0, t0);
        long long awayAt = t0 + 10 * 60'000LL;
        check(e.resetForAway(awayAt), "away: returns true in Focus");
        check(e.state() == TimerState::Waiting, "away: focus -> Waiting");
        auto r = e.tick(awayAt + 500, awayAt - 1000);
        check(r.state == TimerState::Waiting, "away: old input does not restart");
        auto r2 = e.tick(awayAt + 1000, awayAt + 800);
        check(r2.focusStarted, "away: new input restarts");

        FocusEngine e2(cfg, t0, t0);
        e2.tick(t0 + focus, t0 + focus);
        check(e2.resetForAway(t0 + focus + 1000), "away: returns true in Rest");
        check(e2.state() == TimerState::Waiting, "away: rest -> Waiting");
        auto r3 = e2.tick(t0 + focus + 20'000, t0 + focus + 500);
        check(r3.state == TimerState::Waiting, "away: rest input ignored after away");
    }

    // 10. 专注中修改时长：立即按新时长重算截止点
    {
        FocusEngine e(cfg, t0, t0);
        e.updateConfig(TimerConfig::fromMinutesSeconds(5, 5, 60), t0 + 60'000LL);
        auto r = e.tick(t0 + 5 * 60'000LL, t0 + 4 * 60'000LL);
        check(r.restStarted && e.state() == TimerState::Rest,
              "config: focus shortened -> Rest at new deadline");
    }

    // 11. 望远时长修改只影响下一轮休息
    {
        FocusEngine e(TimerConfig::fromMinutesSeconds(20, 5, 10), t0, t0);
        auto r = e.tick(t0 + focus, t0 + focus);
        check(r.restStarted && e.restRemainingMs(t0 + focus) == 10'000,
              "config: rest duration 10s");
        check(e.restTotalMs() == 10'000, "config: current rest total 10s");
        e.updateConfig(TimerConfig::fromMinutesSeconds(20, 5, 3600), t0 + focus + 1000);
        check(e.restRemainingMs(t0 + focus) == 10'000,
              "config: rest change does not affect current rest");
        check(e.restTotalMs() == 10'000, "config: current rest total unchanged");
    }

    // 12. 空闲阈值调小后立即清零
    {
        FocusEngine e(cfg, t0, t0);
        e.updateConfig(TimerConfig::fromMinutesSeconds(20, 1, 60), t0 + 2 * 60'000LL);
        auto r = e.tick(t0 + 90'000, t0 + 30'000);
        check(r.resetToWaiting && e.state() == TimerState::Waiting,
              "config: shorter idle threshold resets");
    }

    std::cout << g_passed << " passed, " << g_failed << " failed\n";
    return g_failed == 0 ? 0 : 1;
}
