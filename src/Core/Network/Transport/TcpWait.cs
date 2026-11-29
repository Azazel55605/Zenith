using System;
using System.Diagnostics;
using System.Threading;

namespace Zenith.Core.Network.Transport;

public static class TcpWait
{
    public static long Deadline(int milliseconds) =>
        Stopwatch.GetTimestamp() + (long)Math.Max(0, milliseconds) * Stopwatch.Frequency / 1000;

    public static bool Pause(long deadline)
    {
        long remaining = deadline - Stopwatch.GetTimestamp();
        if (remaining <= 0) { return false; }
        int milliseconds = (int)Math.Clamp(remaining * 1000 / Stopwatch.Frequency, 1, 10);
        Thread.Sleep(milliseconds);
        return true;
    }
}
