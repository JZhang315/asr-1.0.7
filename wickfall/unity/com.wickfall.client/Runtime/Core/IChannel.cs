using System;
using System.Threading.Tasks;
using Newtonsoft.Json.Linq;

namespace Wickfall
{
    /// <summary>Where a <see cref="MatchClient"/> gets its match from: a server, or this device.</summary>
    internal interface IChannel : IDisposable
    {
        event Action<JObject> Received;  // anything that is not the reply to a request
        event Action Closed;
        bool IsOpen { get; }
        double LatencyMs { get; }  // there and back, 0 while unknown
        Task<JObject> Request(string type, JObject fields = null);
        void Poll();
        void Probe();  // the link is suspected to be dead: find out soon
    }

    /// <summary>A match on this device, whose time can be stretched.</summary>
    internal interface IHasTimeScale
    {
        float TimeScale { get; set; }
    }
}
