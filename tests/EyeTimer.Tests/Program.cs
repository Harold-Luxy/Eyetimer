using EyeTimer.Core;

internal static class Program
{
    private static int _passed;
    private static int _failed;

    private static void Check(bool condition, string name)
    {
        if (condition)
        {
            _passed++;
        }
        else
        {
            _failed++;
            Console.WriteLine("FAIL: " + name);
        }
    }

    private static int Main()
    {
        const long t0 = 10_000_000;
        const long focus = 20 * 60_000L;
        const long idleReset = 5 * 60_000L;
        const long rest = 60_000L;
        var cfg = TimerConfig.FromMinutesSeconds(20, 5, 60);

        // 1. 启动时最近一次操作在阈值内：倒推起算
        {
            var e = new FocusEngine(cfg, t0, t0 - 2 * 60_000L);
            Check(e.State == TimerState.Focus, "start: recent input -> Focus");
            Check(e.FocusRemainingMs(t0) == focus - 2 * 60_000L, "start: retroactive start");
        }

        // 2. 启动时已经空闲超过阈值：Waiting，且不因旧输入起算
        {
            var e = new FocusEngine(cfg, t0, t0 - idleReset);
            Check(e.State == TimerState.Waiting, "start: idle >= threshold -> Waiting");
            var r = e.Tick(t0 + 1000, t0 - idleReset);
            Check(r.State == TimerState.Waiting && !r.FocusStarted, "start: old input ignored");
        }

        // 3. 持续操作到 20 分钟：进入 Rest
        {
            var e = new FocusEngine(cfg, t0, t0);
            for (int m = 1; m < 20; m++)
            {
                var r = e.Tick(t0 + m * 60_000L, t0 + m * 60_000L);
                Check(!r.RestStarted && e.State == TimerState.Focus, $"continuous: minute {m} still Focus");
            }
            var final = e.Tick(t0 + focus, t0 + focus);
            Check(final.RestStarted && e.State == TimerState.Rest, "continuous: 20m -> Rest");
            Check(e.RestRemainingMs(t0 + focus) == rest, "rest: remaining starts at 60s");
        }

        // 4. 5 分钟空档清零，下一次操作从 0 起算
        {
            var e = new FocusEngine(cfg, t0, t0);
            var r = e.Tick(t0 + idleReset, t0);
            Check(r.ResetToWaiting && e.State == TimerState.Waiting, "idle: 5m gap resets");
            var r2 = e.Tick(t0 + idleReset + 500, t0 + idleReset + 500);
            Check(r2.FocusStarted && e.State == TimerState.Focus, "idle: next input restarts");
            Check(e.FocusRemainingMs(t0 + idleReset + 500) == focus, "idle: restarted from zero");
        }

        // 5. 4 分 59 秒的空档不清零（到期时仍按持续操作处理）
        {
            var e = new FocusEngine(cfg, t0, t0);
            long last = t0 + 15 * 60_000L + 1000;
            var r = e.Tick(t0 + focus, last);
            Check(r.RestStarted, "idle: 4:59 gap at deadline still Rest");

            var e2 = new FocusEngine(cfg, t0, t0);
            var r2 = e2.Tick(t0 + 4 * 60_000L + 59_000, t0);
            Check(!r2.ResetToWaiting && e2.State == TimerState.Focus, "idle: 4:59 gap no reset");
        }

        // 6. 恰好 5 分钟：清零且不弹
        {
            var e = new FocusEngine(cfg, t0, t0);
            var r = e.Tick(t0 + focus, t0 + 15 * 60_000L);
            Check(r.ResetToWaiting && !r.RestStarted && e.State == TimerState.Waiting, "idle: exactly 5m at deadline resets");
        }

        // 7. Rest 期间输入不干预；Rest 结束后的操作才重新起算
        {
            var e = new FocusEngine(cfg, t0, t0);
            var start = e.Tick(t0 + focus, t0 + focus);
            Check(start.RestStarted, "rest: started");
            long restStart = t0 + focus;
            var r = e.Tick(restStart + 30_000, restStart + 29_000);
            Check(r.State == TimerState.Rest && !r.RestEnded, "rest: input ignored");
            var end = e.Tick(restStart + rest + 1000, restStart + 50_000);
            Check(end.RestEnded && e.State == TimerState.Waiting, "rest: ends after 60s");
            var duringInput = e.Tick(restStart + rest + 2000, restStart + 50_000);
            Check(duringInput.State == TimerState.Waiting, "rest: input during rest does not restart");
            var afterInput = e.Tick(restStart + rest + 3000, restStart + rest + 500);
            Check(afterInput.FocusStarted, "rest: input after rest restarts focus");
            Check(e.FocusRemainingMs(restStart + rest + 3000) == focus - 2500, "rest: focus starts at actual input time");
        }

        // 8. 用户关闭弹窗：结束本轮休息，下一次操作重新起算
        {
            var e = new FocusEngine(cfg, t0, t0);
            e.Tick(t0 + focus, t0 + focus);
            long dismissAt = t0 + focus + 5000;
            Check(e.DismissRest(dismissAt), "dismiss: returns true in Rest");
            Check(e.State == TimerState.Waiting, "dismiss: -> Waiting");
            Check(!e.DismissRest(dismissAt + 1000), "dismiss: returns false when not Rest");
            var r = e.Tick(dismissAt + 2000, dismissAt - 1000);
            Check(r.State == TimerState.Waiting, "dismiss: input before dismiss ignored");
            var r2 = e.Tick(dismissAt + 3000, dismissAt + 2500);
            Check(r2.FocusStarted, "dismiss: next input starts focus");
        }

        // 9. 锁屏/睡眠：一律清零（专注与休息都适用）
        {
            var e = new FocusEngine(cfg, t0, t0);
            long awayAt = t0 + 10 * 60_000L;
            Check(e.ResetForAway(awayAt), "away: returns true in Focus");
            Check(e.State == TimerState.Waiting, "away: focus -> Waiting");
            var r = e.Tick(awayAt + 500, awayAt - 1000);
            Check(r.State == TimerState.Waiting, "away: old input does not restart");
            var r2 = e.Tick(awayAt + 1000, awayAt + 800);
            Check(r2.FocusStarted, "away: new input restarts");

            var e2 = new FocusEngine(cfg, t0, t0);
            e2.Tick(t0 + focus, t0 + focus);
            Check(e2.ResetForAway(t0 + focus + 1000), "away: returns true in Rest");
            Check(e2.State == TimerState.Waiting, "away: rest -> Waiting");
            var r3 = e2.Tick(t0 + focus + 20_000, t0 + focus + 500);
            Check(r3.State == TimerState.Waiting, "away: rest input ignored after away");
        }

        // 10. 专注中修改时长：立即按新时长重算截止点
        {
            var e = new FocusEngine(cfg, t0, t0);
            e.UpdateConfig(TimerConfig.FromMinutesSeconds(5, 5, 60), t0 + 60_000L);
            var r = e.Tick(t0 + 5 * 60_000L, t0 + 4 * 60_000L);
            Check(r.RestStarted && e.State == TimerState.Rest, "config: focus shortened -> Rest at new deadline");
        }

        // 11. 望远时长修改只影响下一轮休息
        {
            var e = new FocusEngine(TimerConfig.FromMinutesSeconds(20, 5, 10), t0, t0);
            var r = e.Tick(t0 + focus, t0 + focus);
            Check(r.RestStarted && e.RestRemainingMs(t0 + focus) == 10_000, "config: rest duration 10s");
            Check(e.RestTotalMs == 10_000, "config: current rest total 10s");
            e.UpdateConfig(TimerConfig.FromMinutesSeconds(20, 5, 3600), t0 + focus + 1000);
            Check(e.RestRemainingMs(t0 + focus) == 10_000, "config: rest change does not affect current rest");
            Check(e.RestTotalMs == 10_000, "config: current rest total unchanged");
        }

        // 12. 空闲阈值调小后立即清零
        {
            var e = new FocusEngine(cfg, t0, t0);
            e.UpdateConfig(TimerConfig.FromMinutesSeconds(20, 1, 60), t0 + 2 * 60_000L);
            var r = e.Tick(t0 + 90_000, t0 + 30_000);
            Check(r.ResetToWaiting && e.State == TimerState.Waiting, "config: shorter idle threshold resets");
        }

        Console.WriteLine($"{_passed} passed, {_failed} failed");
        return _failed == 0 ? 0 : 1;
    }
}
