namespace VirtualCity.TestClient.NetSim;

/// <summary>
/// Network impairment profile (SRS §23.2). Bandwidth in kbit/s (1 kbit = 1000 bit; 0 = unlimited),
/// RTT/jitter in ms, loss in percent, interruption duration range in seconds.
/// </summary>
public sealed record NetProfile(
    string Name,
    int DownKbps,
    int UpKbps,
    int RttMs,
    double LossPercent,
    int JitterMs,
    double InterruptMinSec,
    double InterruptMaxSec)
{
    public static readonly NetProfile None = new("none", 0, 0, 0, 0, 0, 0, 0);
    public static readonly NetProfile Normal = new("normal", 2000, 512, 150, 1, 30, 1, 3);
    public static readonly NetProfile Poor = new("poor", 512, 128, 400, 5, 100, 5, 15);
    public static readonly NetProfile Severe = new("severe", 128, 64, 1000, 10, 300, 30, 60);

    public static IReadOnlyList<NetProfile> All { get; } = new[] { None, Normal, Poor, Severe };

    public static NetProfile Parse(string name) =>
        All.FirstOrDefault(p => p.Name.Equals(name, StringComparison.OrdinalIgnoreCase))
        ?? throw new ArgumentException($"unknown netsim profile '{name}' (none|normal|poor|severe)");

    /// <summary>Retransmission-timeout-like stall added when a segment is "lost": max(200 ms, RTT + 4·jitter).</summary>
    public double RtoMs => Math.Max(200, RttMs + 4 * JitterMs);

    public override string ToString() =>
        $"{Name}: down {Kbps(DownKbps)} / up {Kbps(UpKbps)}, RTT {RttMs} ms ±{JitterMs} ms, loss {LossPercent}%, " +
        $"interruptions {InterruptMinSec:0.#}-{InterruptMaxSec:0.#} s";

    private static string Kbps(int k) => k <= 0 ? "unlimited" : k >= 1000 ? $"{k / 1000.0:0.###} Mbps" : $"{k} Kbps";
}
