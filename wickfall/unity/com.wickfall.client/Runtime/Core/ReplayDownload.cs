using System;
using System.IO;
using System.Threading.Tasks;
using Newtonsoft.Json.Linq;

namespace Wickfall
{
    /// <summary>
    /// Fetches one replay, part by part. When the connection breaks, it goes on with the next one where it
    /// was. Driven by <see cref="Session.Poll"/>.
    /// </summary>
    internal sealed class ReplayDownload
    {
        private const int AtOnce = 3;  // parts asked for before the first is here, for connections with long ways

        private readonly MemoryStream data = new MemoryStream();
        private readonly TaskCompletionSource<Replay> done = new TaskCompletionSource<Replay>();
        private CoordinatorClient client;
        private long size = -1;
        private long partSize;
        private long asked;  // up to where
        private int waiting;
        private Task<Replay> loading;

        public readonly string Match;
        public readonly bool InBackground;  // nobody waits for it, so it does not get in the way of a match
        public event Action<float> Progress;
        public Task<Replay> Result => done.Task;
        public byte[] File => data.ToArray();

        public ReplayDownload(string match, bool inBackground)
        {
            Match = match;
            InBackground = inBackground;
        }

        /// <summary>True once there is nothing more to do.</summary>
        public bool Poll(CoordinatorClient current)
        {
            if (loading != null)
            {
                if (!loading.IsCompleted) return false;
                if (loading.IsFaulted) Fail((loading.Exception.InnerException as WickfallException)?.Code ?? "replay_damaged");
                else done.TrySetResult(loading.Result);
            }
            if (done.Task.IsCompleted) return true;
            if (current != client) (client, asked, waiting) = (current, data.Length, 0);  // whatever was under way is lost
            if (client == null) return false;
            while (waiting < (size < 0 ? 1 : AtOnce) && (size < 0 || asked < size))
            {
                Ask(client, asked);
                if (size < 0) break;
                asked += partSize;
            }
            return false;
        }

        public void Fail(string code) => done.TrySetException(new WickfallException(code));

        private async void Ask(CoordinatorClient from, long offset)
        {
            waiting++;
            JObject part;
            try
            {
                part = await from.ReplayPart(Match, offset);
            }
            catch (WickfallException e)
            {
                if (from == client && !e.IsTemporary) Fail(e.Code);
                return;  // otherwise the next connection goes on
            }
            if (from != client || done.Task.IsCompleted) return;
            waiting--;
            byte[] bytes = Convert.FromBase64String((string)part["data"]);
            if ((long)part["from"] != data.Length || bytes.Length == 0)
            {
                Fail("replay_damaged");
                return;
            }
            if (size < 0) (size, partSize, asked) = ((long)part["size"], bytes.Length, bytes.Length);
            data.Write(bytes, 0, bytes.Length);
            Progress?.Invoke((float)data.Length / size);
            if (data.Length < size) return;
            byte[] file = File;
            loading = Task.Run(() => Replay.Load(file));  // takes a moment, which would show as a hitch
        }
    }
}
