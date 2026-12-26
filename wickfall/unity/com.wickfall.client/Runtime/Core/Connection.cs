using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Net.Security;
using System.Net.Sockets;
using System.Security.Authentication;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;

namespace Wickfall
{
    /// <summary>The server refused a request, or the connection went away. Code is e.g. "not_enough_oil".</summary>
    public sealed class WickfallException : Exception
    {
        private static readonly HashSet<string> PassingProblems = new HashSet<string>
        {
            "connect_failed", "connect_timeout", "disconnected",  // the network
            "untrusted_server",  // likewise: perhaps the login page of a public Wi-Fi
            "auth_busy", "auth_unavailable", "superseded", "steam_ticket_failed",  // logging in
            "no_servers", "not_running", "no_answer",
        };

        public string Code { get; }
        /// <summary>The server's whole answer, if it said more than the code; or null.</summary>
        internal JObject Answer { get; }
        /// <summary>The same request may well succeed in a moment: the network's fault or the server's, not the player's.</summary>
        public bool IsTemporary => PassingProblems.Contains(Code);
        public WickfallException(string code) : base("Wickfall: " + code) { Code = code; }
        internal WickfallException(string code, JObject answer) : this(code) => Answer = answer;
    }

    /// <summary>
    /// One connection carrying newline-delimited JSON. Reading and writing happen on background
    /// threads; everything else, including events and awaited requests, happens inside
    /// <see cref="Poll"/>. Call that from one thread only, in Unity from Update.
    ///
    /// On a mobile network a link can die without either end being told. So it asks for a sign of
    /// life when it has not heard anything for a while, and gives up when none comes.
    /// </summary>
    internal sealed class Connection : IChannel
    {
        private const double SpeakUpMs = 10000;  // servers hang up on clients that say nothing for 40 seconds
        private const double LongestStepMs = 1000;  // so that a suspended app does not wake up to a lost connection

        private sealed class Pending
        {
            public TaskCompletionSource<JObject> Reply;
            public double SentAt;
            public bool Measures;  // whether it is answered right away, and so tells the latency
        }

        private readonly NetworkSettings settings;
        private readonly TcpClient tcp;
        private readonly Stream stream;
        private readonly ConcurrentQueue<JObject> inbox = new ConcurrentQueue<JObject>();
        private readonly BlockingCollection<byte[]> outbox = new BlockingCollection<byte[]>();
        private readonly Dictionary<long, Pending> pending = new Dictionary<long, Pending>();
        private readonly Stopwatch clock = Stopwatch.StartNew();
        private double polledAt;
        private double quietMs;  // since anything was heard
        private double silentMs;  // since anything was said
        private double patienceMs;
        private Task asking;  // the latest ping
        private long lastId;
        private volatile bool readerDone;
        private bool closed;

        /// <summary>Anything that is not the reply to a request.</summary>
        public event Action<JObject> Received;
        /// <summary>Raised once, after the last message has been delivered.</summary>
        public event Action Closed;

        public bool IsOpen => !closed;
        public double LatencyMs { get; private set; }

        private Connection(TcpClient tcp, Stream stream, NetworkSettings settings, double patienceSeconds)
        {
            this.tcp = tcp;
            this.stream = stream;
            this.settings = settings;
            patienceMs = patienceSeconds * 1000;
            new Thread(ReadLoop) { IsBackground = true, Name = "Wickfall read" }.Start();
            new Thread(WriteLoop) { IsBackground = true, Name = "Wickfall write" }.Start();
        }

        /// <param name="encrypted">Whether to encrypt. The server then has to prove who it is.</param>
        /// <param name="fingerprint">
        /// The only certificate to accept, by its SHA-256 in hexadecimal. Without it, one for this host that was
        /// signed by someone the system trusts.
        /// </param>
        /// <param name="patienceSeconds">For connecting, and then for the first answer. 0 for the usual.</param>
        public static async Task<Connection> Open(string host, int port, bool encrypted, string fingerprint, NetworkSettings settings = null, double patienceSeconds = 0)
        {
            settings = settings ?? NetworkSettings.Default;
            if (patienceSeconds <= 0) patienceSeconds = settings.LostAfterSeconds;
            var tcp = new TcpClient { NoDelay = true };
            Task tooLate = Task.Delay(TimeSpan.FromSeconds(patienceSeconds));  // for both steps together
            bool distrusted = false;
            try
            {
                await InTime(tcp.ConnectAsync(host, port), tooLate);
                Stream stream = tcp.GetStream();
                if (encrypted)
                {
                    var tls = new SslStream(stream, false, (_, certificate, chain, errors) =>
                        !(distrusted = fingerprint != null ? FingerprintOf(certificate) != fingerprint.ToLowerInvariant() : errors != SslPolicyErrors.None));
                    await InTime(tls.AuthenticateAsClientAsync(host, null, SslProtocols.None, false), tooLate);  // None: what the system thinks best
                    stream = tls;
                }
                return new Connection(tcp, stream, settings, patienceSeconds);
            }
            catch (Exception e) when (e is SocketException || e is IOException || e is AuthenticationException || e is ObjectDisposedException)
            {
                tcp.Dispose();
                throw new WickfallException(distrusted ? "untrusted_server" : "connect_failed");
            }
            catch
            {
                tcp.Dispose();
                throw;
            }
        }

        private static async Task InTime(Task step, Task tooLate)
        {
            if (await Task.WhenAny(step, tooLate) != step)
            {
                Ignore(step);  // so that it cannot surface later as an unhandled error
                throw new WickfallException("connect_timeout");
            }
            await step;
        }

        private static string FingerprintOf(X509Certificate certificate)
        {
            if (certificate == null) return "";
            using (SHA256 sha = SHA256.Create())
                return BitConverter.ToString(sha.ComputeHash(certificate.GetRawCertData())).Replace("-", "").ToLowerInvariant();
        }

        /// <summary>
        /// Send a request; completes with the server's reply, or fails with <see cref="WickfallException"/>.
        /// </summary>
        public Task<JObject> Request(string type, JObject fields = null)
        {
            var reply = new TaskCompletionSource<JObject>();
            if (closed)
            {
                reply.SetException(new WickfallException("disconnected"));
                return reply.Task;
            }
            JObject message = fields ?? new JObject();
            message["msg"] = type;
            message["id"] = ++lastId;
            pending[lastId] = new Pending
            {
                Reply = reply, SentAt = clock.Elapsed.TotalMilliseconds,
                Measures = type != Messages.LoginRequest && type != Messages.SpectateRequest,
            };
            outbox.Add(Encoding.UTF8.GetBytes(message.ToString(Formatting.None) + "\n"));
            silentMs = 0;
            return reply.Task;
        }

        public void Probe()
        {
            if (closed) return;
            Ask();
            patienceMs = quietMs + settings.LostAfterChangeSeconds * 1000;
        }

        private void Ask()
        {
            asking = Request(Messages.Ping);
            Ignore(asking);
        }

        /// <summary>Deliver what has arrived. Call regularly.</summary>
        public void Poll()
        {
            if (closed) return;
            double now = clock.Elapsed.TotalMilliseconds, passed = Math.Min(now - polledAt, LongestStepMs);
            polledAt = now;
            quietMs += passed;
            silentMs += passed;
            bool ended = readerDone;  // read first: anything queued before the end is still delivered
            while (!closed && inbox.TryDequeue(out JObject message))
            {
                quietMs = 0;
                patienceMs = settings.LostAfterSeconds * 1000;
                Deliver(message);
            }
            if (closed) return;
            if (ended)
            {
                Close();
                return;
            }
            if (quietMs > patienceMs)
            {
                Abort();
                return;
            }
            bool asked = asking != null && !asking.IsCompleted;
            double askAfterMs = Math.Min(settings.AskAfterSeconds * 1000, patienceMs / 3);  // leaving time for the answer
            if (!asked && (quietMs > askAfterMs || silentMs > SpeakUpMs)) Ask();
        }

        // Nobody answers. Drop what is still on its way out, too: the system would otherwise go on
        // trying to deliver it, and it could arrive after what we send on the next connection.
        private void Abort()
        {
            try
            {
                tcp.Client.LingerState = new LingerOption(true, 0);
            }
            catch (Exception e) when (e is SocketException || e is ObjectDisposedException)
            {
                // Then there is nothing left to drop.
            }
            Close();
        }

        private void Deliver(JObject message)
        {
            // Only replies have a numeric id; shared objects use text.
            string type = (string)message["msg"];
            JToken id = message["id"];
            if ((type == Messages.Ok || type == Messages.Error) && id != null && pending.TryGetValue((long)id, out Pending request))
            {
                pending.Remove((long)id);
                if (request.Measures)
                {
                    double took = clock.Elapsed.TotalMilliseconds - request.SentAt;
                    LatencyMs = LatencyMs <= 0 ? took : LatencyMs * 0.75 + took * 0.25;
                }
                if (type == Messages.Ok) request.Reply.SetResult(message);
                else request.Reply.SetException(new WickfallException((string)message["code"], message));
                return;
            }
            Received?.Invoke(message);
        }

        public void Dispose() => Close();

        private void Close()
        {
            if (closed) return;
            closed = true;
            outbox.CompleteAdding();
            tcp.Dispose();
            var waiting = new List<Pending>(pending.Values);
            pending.Clear();
            foreach (Pending request in waiting)
            {
                Ignore(request.Reply.Task);
                request.Reply.SetException(new WickfallException("disconnected"));
            }
            Closed?.Invoke();
        }

        /// <summary>For requests whose outcome does not matter: failures are swallowed.</summary>
        internal static void Ignore(Task task) =>
            task.ContinueWith(t => t.Exception, TaskContinuationOptions.OnlyOnFaulted);

        private void ReadLoop()
        {
            try
            {
                using (var reader = new StreamReader(stream, Encoding.UTF8, false, 65536, true))
                {
                    string line;
                    while ((line = reader.ReadLine()) != null)
                        if (line.Length > 0) inbox.Enqueue(JObject.Parse(line));
                }
            }
            catch (Exception e) when (e is IOException || e is ObjectDisposedException || e is JsonException || e is InvalidOperationException)
            {
                // Connection lost, or not a Wickfall server: either way this is the end of it.
            }
            finally
            {
                readerDone = true;
            }
        }

        private void WriteLoop()
        {
            try
            {
                foreach (byte[] line in outbox.GetConsumingEnumerable()) stream.Write(line, 0, line.Length);
            }
            catch (Exception e) when (e is IOException || e is ObjectDisposedException || e is InvalidOperationException)
            {
                // The read loop notices too, and reports it.
            }
        }
    }
}
