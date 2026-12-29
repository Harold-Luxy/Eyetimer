namespace EyeTimer.Core;

public enum TimerState
{
    /// <summary>没有进行中的专注：等待下一次操作。</summary>
    Waiting,
    /// <summary>专注倒计时进行中。</summary>
    Focus,
    /// <summary>望远倒计时进行中（弹窗显示）。</summary>
    Rest,
}

/// <summary>一次 Tick 的结果：状态与本次发生的跃迁。</summary>
public readonly record struct EngineTickResult(
    TimerState State,
    bool FocusStarted,
    bool RestStarted,
    bool RestEnded,
    bool ResetToWaiting);

/// <summary>
/// 护眼计时状态机。纯逻辑：所有时间由调用方传入（单调毫秒），便于测试。
/// 规则：
/// - 专注期间若空闲达到阈值，立即清零进入 Waiting，不弹窗；下一次操作重新起算。
/// - 专注到期且空闲未达阈值则进入 Rest；Rest 期间输入不干预。
/// - Rest 结束后进入 Waiting，只认「Rest 结束之后」的操作作为新一轮专注起点。
/// - 锁屏/睡眠由外部调用 ResetForAway 清零。
/// </summary>
public sealed class FocusEngine
{
    private TimerConfig _config;
    private TimerState _state;
    private long _focusStartMs;
    private long _focusDeadlineMs;
    private long _restEndMs;
    private long _restTotalMs;
    private long _waitEnteredMs;

    /// <param name="nowMs">当前单调时间（毫秒）。</param>
    /// <param name="lastInputMs">最近一次操作对应的单调时间（毫秒）。</param>
    public FocusEngine(TimerConfig config, long nowMs, long lastInputMs)
    {
        ArgumentNullException.ThrowIfNull(config);
        config.Validate();
        _config = config;

        long idle = Math.Max(0, nowMs - lastInputMs);
        if (idle < config.IdleResetMs)
        {
            // 启动时最近一次操作仍在阈值内：从那次操作倒推起算。
            _state = TimerState.Focus;
            _focusStartMs = lastInputMs;
            _focusDeadlineMs = lastInputMs + config.FocusDurationMs;
        }
        else
        {
            _state = TimerState.Waiting;
            _waitEnteredMs = nowMs;
        }
    }

    public TimerState State => _state;
    public TimerConfig Config => _config;

    public long FocusRemainingMs(long nowMs) =>
        _state == TimerState.Focus ? Math.Max(0, _focusDeadlineMs - nowMs) : 0;

    public long RestRemainingMs(long nowMs) =>
        _state == TimerState.Rest ? Math.Max(0, _restEndMs - nowMs) : 0;

    /// <summary>当前（或最近一次）休息轮次的总时长，供进度条使用。</summary>
    public long RestTotalMs => _restTotalMs;

    public EngineTickResult Tick(long nowMs, long lastInputMs)
    {
        switch (_state)
        {
            case TimerState.Focus:
            {
                long idle = Math.Max(0, nowMs - lastInputMs);
                if (idle >= _config.IdleResetMs)
                {
                    EnterWaiting(nowMs);
                    return new EngineTickResult(_state, false, false, false, true);
                }

                if (nowMs >= _focusDeadlineMs)
                {
                    _state = TimerState.Rest;
                    _restTotalMs = _config.RestDurationMs;
                    _restEndMs = nowMs + _restTotalMs;
                    return new EngineTickResult(_state, false, true, false, false);
                }

                return new EngineTickResult(_state, false, false, false, false);
            }

            case TimerState.Rest:
            {
                if (nowMs >= _restEndMs)
                {
                    // 以真正的 Rest 截止时刻作为分界：截止之后发生的操作才算新专注的起点。
                    EnterWaiting(_restEndMs);
                    return new EngineTickResult(_state, false, false, true, false);
                }

                return new EngineTickResult(_state, false, false, false, false);
            }

            default:
            {
                if (lastInputMs > _waitEnteredMs &&
                    nowMs - lastInputMs < _config.IdleResetMs)
                {
                    _state = TimerState.Focus;
                    _focusStartMs = lastInputMs;
                    _focusDeadlineMs = lastInputMs + _config.FocusDurationMs;
                    return new EngineTickResult(_state, true, false, false, false);
                }

                return new EngineTickResult(_state, false, false, false, false);
            }
        }
    }

    /// <summary>锁屏/睡眠/唤醒：一律视为离开并清零，等待之后的下一次操作。</summary>
    public bool ResetForAway(long nowMs)
    {
        bool wasActive = _state != TimerState.Waiting;
        EnterWaiting(nowMs);
        return wasActive;
    }

    /// <summary>用户关闭望远弹窗：直接结束本轮休息，等待下一次操作。</summary>
    public bool DismissRest(long nowMs)
    {
        if (_state != TimerState.Rest) return false;
        EnterWaiting(nowMs);
        return true;
    }

    /// <summary>
    /// 配置热更新：空闲阈值立即生效；若正处于专注中，按新时长重算截止点；
    /// 望远时长只影响之后开始的休息。
    /// </summary>
    public void UpdateConfig(TimerConfig config, long nowMs)
    {
        ArgumentNullException.ThrowIfNull(config);
        config.Validate();
        _config = config;
        if (_state == TimerState.Focus)
            _focusDeadlineMs = _focusStartMs + _config.FocusDurationMs;
    }

    private void EnterWaiting(long waitEnteredMs)
    {
        _state = TimerState.Waiting;
        _waitEnteredMs = waitEnteredMs;
    }
}
