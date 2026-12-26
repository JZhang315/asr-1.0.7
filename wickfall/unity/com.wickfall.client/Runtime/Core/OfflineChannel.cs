using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;

namespace Wickfall
{
    /// <summary>
    /// A match against bots inside this process, played by the same rules engine as on the server.
    /// </summary>
    internal sealed class OfflineChannel : IChannel, IHasTimeScale
    {
#if (UNITY_IOS || UNITY_TVOS) && !UNITY_EDITOR
        private const string Library = "__Internal";
#else
        private const string Library = "wickfall_offline";
#endif
        private const int Version = 5;
        internal const double LongestStepMs = 250;  // so that a suspended app does not wake up to a lost match

        [DllImport(Library)] private static extern int wickfall_offline_version();
        [DllImport(Library)] private static extern IntPtr wickfall_offline_start(
            [MarshalAs(UnmanagedType.LPUTF8Str)] string playerName, ulong seed);
        [DllImport(Library)] private static extern void wickfall_offline_send(
            IntPtr match, [MarshalAs(UnmanagedType.LPUTF8Str)] string requestJson);
        [DllImport(Library)] private static extern void wickfall_offline_advance(IntPtr match, int milliseconds);
        [DllImport(Library)] private static extern IntPtr wickfall_offline_receive(IntPtr match);
        [DllImport(Library)] private static extern IntPtr wickfall_offline_replay(IntPtr match, out int size);
        [DllImport(Library)] private static extern void wickfall_offline_stop(IntPtr match);

        private readonly Dictionary<long, TaskCompletionSource<JObject>> pending =
            new Dictionary<long, TaskCompletionSource<JObject>>();
        private readonly Stopwatch watch = Stopwatch.StartNew();
        private IntPtr match;
        private long lastId;
        private double owedMs;  // time that has passed but is too short to pass on

        public event Action<JObject> Received;
        public event Action Closed;
        public bool IsOpen => match != IntPtr.Zero;
        public double LatencyMs => 0;
        public float TimeScale { get; set; } = 1;
        public byte[] Recording { get; private set; }  // the replay, once the match is over

        public OfflineChannel(string playerName, ulong seed)
        {
            try
            {
                if (wickfall_offline_version() != Version) throw new WickfallException("offline_plugin_outdated");
                match = wickfall_offline_start(playerName, seed);
            }
            catch (Exception e) when (e is DllNotFoundException || e is EntryPointNotFoundException || e is BadImageFormatException)
            {
                throw new WickfallException("offline_plugin_missing");
            }
            if (match == IntPtr.Zero) throw new WickfallException("offline_start_failed");
        }

        ~OfflineChannel() => Free();

        public Task<JObject> Request(string type, JObject fields = null)
        {
            var reply = new TaskCompletionSource<JObject>();
            if (!IsOpen)
            {
                reply.SetException(new WickfallException("disconnected"));
                return reply.Task;
            }
            JObject message = fields ?? new JObject();
            message["msg"] = type;
            message["id"] = ++lastId;
            pending[lastId] = reply;
            wickfall_offline_send(match, message.ToString(Formatting.None));
            return reply.Task;  // completes in Poll, as it would with a server
        }

        public void Probe() { }  // nothing in between that could fail

        public void Poll()
        {
            double passedMs = Math.Min(watch.Elapsed.TotalMilliseconds, LongestStepMs);
            watch.Restart();
            if (!IsOpen) return;
            owedMs += passedMs * Math.Max(0, TimeScale);
            int whole = (int)owedMs;
            owedMs -= whole;
            wickfall_offline_advance(match, whole);

            while (IsOpen)
            {
                IntPtr text = wickfall_offline_receive(match);
                if (text == IntPtr.Zero) return;
                Deliver(JObject.Parse(Marshal.PtrToStringUTF8(text)));
            }
        }

        private void Deliver(JObject message)
        {
            string type = (string)message["msg"];
            if ((type == Messages.Ok || type == Messages.Error) && message["id"] != null && pending.TryGetValue((long)message["id"], out var reply))
            {
                pending.Remove((long)message["id"]);
                if (type == Messages.Ok) reply.SetResult(message);
                else reply.SetException(new WickfallException((string)message["code"]));
                return;
            }
            if (type == Messages.MatchResult) KeepRecording();
            Received?.Invoke(message);
            if (type == Messages.MatchResult) Dispose();  // as a server would hang up
        }

        private void KeepRecording()
        {
            IntPtr file = wickfall_offline_replay(match, out int size);
            if (file == IntPtr.Zero) return;
            Recording = new byte[size];
            Marshal.Copy(file, Recording, 0, size);
        }

        public void Dispose()
        {
            if (!IsOpen) return;
            Free();
            GC.SuppressFinalize(this);
            var waiting = new List<TaskCompletionSource<JObject>>(pending.Values);
            pending.Clear();
            foreach (var reply in waiting)
            {
                Connection.Ignore(reply.Task);
                reply.SetException(new WickfallException("disconnected"));
            }
            Closed?.Invoke();
        }

        private void Free()
        {
            if (match == IntPtr.Zero) return;
            wickfall_offline_stop(match);
            match = IntPtr.Zero;
        }
    }
}
