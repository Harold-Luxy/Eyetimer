namespace EyeTimer.Core;

/// <summary>计时器配置。三个时长均为正数。</summary>
public sealed record TimerConfig(TimeSpan FocusDuration, TimeSpan IdleReset, TimeSpan RestDuration)
{
    public long FocusDurationMs => (long)FocusDuration.TotalMilliseconds;
    public long IdleResetMs => (long)IdleReset.TotalMilliseconds;
    public long RestDurationMs => (long)RestDuration.TotalMilliseconds;

    public static TimerConfig FromMinutesSeconds(int focusMinutes, int idleResetMinutes, int restSeconds) =>
        new(
            TimeSpan.FromMinutes(focusMinutes),
            TimeSpan.FromMinutes(idleResetMinutes),
            TimeSpan.FromSeconds(restSeconds));

    public void Validate()
    {
        if (FocusDuration <= TimeSpan.Zero)
            throw new ArgumentOutOfRangeException(nameof(FocusDuration), "专注时长必须大于 0");
        if (IdleReset <= TimeSpan.Zero)
            throw new ArgumentOutOfRangeException(nameof(IdleReset), "空闲重置阈值必须大于 0");
        if (RestDuration <= TimeSpan.Zero)
            throw new ArgumentOutOfRangeException(nameof(RestDuration), "望远时长必须大于 0");
    }
}
