using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Threading.Tasks;

namespace Wickfall
{
    /// <summary>How one of a <see cref="Session"/>'s two connections is doing.</summary>
    public enum LinkState
    {
        /// <summary>Not wanted, or refused for good.</summary>
        Off,
        /// <summary>Being made for the first time.</summary>
        Connecting,
        Connected,
        /// <summary>Broken, and being made again. Nothing to do but wait; show the player that you know.</summary>
        Lost,
    }

    /// <summary>
    /// Keeps one player connected: logs in, takes their seat whenever they are given a match, and
    /// reconnects both when a link drops. Driven entirely by <see cref="Poll"/>, so all events
    /// arrive on the thread that calls it.
    /// </summary>
    public sealed class Session : IDisposable
    {
        private const int DialsBeforeGivingUp = 4;
        private const double LoginSeconds = 45;  // the server's own limit is 40, for when Steam is slow

        private readonly string host;
        private readonly int port;
        private readonly ILogin login;
        private readonly NetworkSettings settings;
        private readonly string clientId = Guid.NewGuid().ToString("N");

        private bool wanted;
        private bool wasLoggedIn;
        private string newAccountName;
        private Task<CoordinatorClient> dialing;
        private CoordinatorClient pendingCoordinator;  // connected, not logged in yet
        private Task loggingIn;
        private readonly Stopwatch loginWatch = new Stopwatch();
        private long attempts;
        private readonly Retry coordinatorRetry;
        private string knownEnding;  // the last match whose end was told

        private Task<MatchClient> dialingMatch;
        private MatchAssignment assignment;  // of Match, or of the one being dialed
        private bool cameBack;  // it is a match we were already in
        private bool matchLost;  // Match has lost its connection, and waits for the next one
        private long lastSeq;
        private Task joining;
        private string finishedMatch;
        private int vainDials;  // in a row, although the network works
        private CoordinatorClient dialedBeside;  // who was there when the latest one began
        private readonly Retry matchRetry;

        private (LinkState, LinkState) announced;
        private readonly List<ReplayDownload> downloads = new List<ReplayDownload>();

        /// <summary>Replays on this device, or null if none are kept.</summary>
        public ReplayLibrary Replays { get; }
        /// <summary>
        /// Fetch the replay of every match when it is over, about 150 KB, so that it can be watched later without
        /// a connection. Off saves mobile data; <see cref="GetReplay"/> then fetches those that are wanted.
        /// </summary>
        public bool SavesReplays = true;

        /// <summary>Null while not logged in.</summary>
        public CoordinatorClient Coordinator { get; private set; }
        /// <summary>
        /// Null while not in a match. When the connection drops it stays until there is a new one: its state
        /// can still be shown, and actions are kept and carried out later.
        /// </summary>
        public MatchClient Match { get; private set; }
        public bool HasAccount => login.HasAccount;

        public LinkState CoordinatorLink =>
            Coordinator != null ? LinkState.Connected : !wanted ? LinkState.Off : wasLoggedIn ? LinkState.Lost : LinkState.Connecting;
        public LinkState MatchLink =>
            Match == null ? (dialingMatch != null ? LinkState.Connecting : LinkState.Off)
            : matchLost ? LinkState.Lost
            : joining != null && joining.Status == TaskStatus.RanToCompletion ? LinkState.Connected
            : cameBack ? LinkState.Lost : LinkState.Connecting;
        /// <summary>Why the last attempt to connect or log in failed, e.g. "connect_timeout". Null once it works.</summary>
        public string LastProblem { get; private set; }

        /// <summary>Set when <see cref="Stopped"/> is raised with "banned".</summary>
        public BanNotice Ban { get; private set; }

        /// <summary>Raised after every login, including automatic ones. Subscribe to its events here.</summary>
        public event Action<CoordinatorClient> LoggedIn;
        /// <summary>
        /// Raised before a seat is taken, and again after reconnecting, see <see cref="MatchClient.IsReturning"/>.
        /// Subscribe to its events here.
        /// </summary>
        public event Action<MatchClient> EnteringMatch;
        /// <summary>One of the two links changed. For a "reconnecting" sign.</summary>
        public event Action LinksChanged;
        /// <summary>
        /// Logging in failed for good, or the server has sent the player away, e.g. "bad_token", "logged_in_elsewhere",
        /// "update_required", or "banned", see <see cref="Ban"/>. No retries.
        /// </summary>
        public event Action<string> Stopped;

        public Session(string host, int port, ILogin login, NetworkSettings settings = null, ReplayLibrary replays = null)
        {
            Replays = replays;
            this.host = host;
            this.port = port;
            this.login = login;
            this.settings = settings ?? NetworkSettings.Default;
            coordinatorRetry = new Retry(this.settings.FirstRetrySeconds, this.settings.LongestRetrySeconds);
            matchRetry = new Retry(this.settings.FirstRetrySeconds, this.settings.LongestMatchRetrySeconds);
        }

        /// <summary>Go online and stay online. The name is only used if there is no account yet.</summary>
        public void Start(string nameForNewAccount)
        {
            newAccountName = nameForNewAccount;
            wanted = true;
            coordinatorRetry.Now();
        }

        public void Dispose()
        {
            wanted = false;
            Coordinator?.Dispose();
            pendingCoordinator?.Dispose();
            Match?.GiveUp("disconnected");
            Match?.Dispose();
            Abandon(ref dialing);
            Abandon(ref dialingMatch);
            Coordinator = pendingCoordinator = null;
            Match = null;
            matchLost = cameBack = false;
            foreach (ReplayDownload d in downloads.ToArray()) d.Fail("disconnected");
            downloads.Clear();
        }

        /// <summary>
        /// Call when the device has changed networks, regained one, or woken up: links from before are
        /// probably dead, and there is no point in waiting to find out, or for the next attempt.
        /// <see cref="WickfallSession"/> does it.
        /// </summary>
        public void NetworkChanged()
        {
            Coordinator?.Probe();
            pendingCoordinator?.Probe();
            if (!matchLost) Match?.Probe();
            Abandon(ref dialing);
            Abandon(ref dialingMatch);
            coordinatorRetry.Now();
            matchRetry.Now();
        }

        /// <summary>Call every frame.</summary>
        public void Poll()
        {
            PollCoordinator();
            PollMatch();
            PollDownloads();
            var links = (CoordinatorLink, MatchLink);
            if (links == announced) return;
            announced = links;
            LinksChanged?.Invoke();
        }

        // ------------------------------------------------------------ replays

        /// <summary>
        /// A match this player was in: from this device if it is here, otherwise from the server, as long as that
        /// keeps it (<see cref="RecentMatch.HasReplay"/>). A lost connection only makes it take longer. Fails with
        /// "no_such_replay" or "replay_damaged".
        /// </summary>
        public Task<Replay> GetReplay(string match, Action<float> progress = null)
        {
            if (Replays != null && Replays.Has(match)) return Task.Run(() => Replays.Load(match));
            ReplayDownload download = Download(match, false);
            if (progress != null) download.Progress += progress;
            return download.Result;
        }

        private ReplayDownload Download(string match, bool inBackground)
        {
            ReplayDownload download = downloads.Find(d => d.Match == match && d.InBackground == inBackground);
            if (download != null) return download;
            downloads.Add(download = new ReplayDownload(match, inBackground));
            Connection.Ignore(download.Result);
            return download;
        }

        // One at a time, those that someone is waiting for first.
        private void PollDownloads()
        {
            ReplayDownload download = downloads.Find(d => !d.InBackground) ?? (Match == null && dialingMatch == null ? downloads.Find(d => d.InBackground) : null);
            if (download == null || !download.Poll(Coordinator)) return;
            downloads.Remove(download);
            if (download.Result.Status == TaskStatus.RanToCompletion) Replays?.Save(download.File);
        }

        // ------------------------------------------------------------ coordinator

        private void PollCoordinator()
        {
            if (Coordinator != null)
            {
                Coordinator.Poll();
                if (Coordinator != null && !Coordinator.IsConnected)
                {
                    Coordinator = null;
                    coordinatorRetry.Later();
                }
                return;
            }
            if (pendingCoordinator != null)
            {
                pendingCoordinator.Poll();
                if (loggingIn.IsCompleted) FinishLogin();
                else if (loginWatch.Elapsed.TotalSeconds > LoginSeconds)  // e.g. Steam itself is offline and says nothing
                {
                    Connection.Ignore(loggingIn);
                    pendingCoordinator.Dispose();
                    pendingCoordinator = null;
                    LastProblem = "login_timeout";
                    coordinatorRetry.Later();
                }
                return;
            }
            if (!wanted) return;
            if (dialing == null)
            {
                if (!coordinatorRetry.Due) return;
                dialing = CoordinatorClient.Connect(host, port, settings, coordinatorRetry.Patience(settings));
            }
            if (!dialing.IsCompleted) return;
            Task<CoordinatorClient> done = dialing;
            dialing = null;
            if (done.IsFaulted)
            {
                LastProblem = CodeOf(done) ?? "connect_failed";
                coordinatorRetry.Later();
                return;
            }
            pendingCoordinator = done.Result;
            (pendingCoordinator.ClientId, pendingCoordinator.Attempt, pendingCoordinator.HoldsEndings) = (clientId, ++attempts, true);
            loginWatch.Restart();
            loggingIn = login.LogIn(pendingCoordinator, newAccountName);
        }

        private void FinishLogin()
        {
            CoordinatorClient client = pendingCoordinator;
            pendingCoordinator = null;
            if (loggingIn.Status != TaskStatus.RanToCompletion)
            {
                client.Dispose();
                LastProblem = CodeOf(loggingIn) ?? "login_failed";
                Ban = client.Ban;
                if (new WickfallException(LastProblem).IsTemporary) coordinatorRetry.Later();
                else Stop(LastProblem);
                return;
            }
            coordinatorRetry.Now();
            LastProblem = null;
            wasLoggedIn = true;
            // Someone else using this account would otherwise have both sides evicting each other forever.
            client.Kicked += code =>
            {
                Ban = client.Ban;
                if (code == "logged_in_elsewhere" || code == "banned") Stop(code);
            };
            client.MatchOver += over =>
            {
                knownEnding = over.Match;
                if (SavesReplays && Replays != null) Download(over.Match, true);
            };
            client.MatchVoid += ended => knownEnding = ended.Match;
            Coordinator = client;
            LoggedIn?.Invoke(client);
            client.HoldsEndings = false;
            client.TellMissedEnding(knownEnding);
        }

        private void Stop(string code)
        {
            wanted = false;
            Stopped?.Invoke(code);
        }

        private static string CodeOf(Task failed) => (failed.Exception?.InnerException as WickfallException)?.Code;

        // ------------------------------------------------------------ match

        private void PollMatch()
        {
            if (Match != null && !matchLost)
            {
                Match.Poll();
                if (Match == null) return;
                // Over: leave now rather than when the server gets round to hanging up, so that
                // nobody sees a finished match as the current one.
                if (Match.Result != null) LeaveMatch();
                else if (!Match.IsConnected) MatchConnectionGone();
                else if (joining.Status == TaskStatus.RanToCompletion) matchRetry.Now();
                return;
            }
            if (dialingMatch == null)
            {
                MatchAssignment next = matchLost ? assignment : Coordinator?.Match;
                // The result can reach us before the coordinator withdraws the assignment.
                if (next == null || !next.IsRunning || next.Match == finishedMatch || !wanted || !matchRetry.Due) return;
                assignment = next;
                dialedBeside = Coordinator;
                dialingMatch = MatchClient.Connect(next, settings, matchRetry.Patience(settings));
            }
            if (!dialingMatch.IsCompleted) return;
            Task<MatchClient> done = dialingMatch;
            dialingMatch = null;
            if (done.IsFaulted)
            {
                LastProblem = CodeOf(done) ?? "connect_failed";
                matchRetry.Later();
                // The server cannot be reached, and the coordinator, which can, no longer has us in this match. While
                // that is out of reach, too, it is only the network, and how the match ended is still waiting for us.
                if (matchLost && Coordinator != null && Coordinator == dialedBeside && Coordinator.Match?.Match != assignment.Match &&
                    ++vainDials >= DialsBeforeGivingUp) LeaveMatch();
                return;
            }
            vainDials = 0;
            MatchClient earlier = Match;
            Match = done.Result;
            Match.KeepsUnanswered = true;
            (Match.ClientId, Match.Attempt) = (clientId, ++attempts);
            if (earlier != null) Match.TakeOver(earlier);
            else lastSeq = 0;
            cameBack = earlier != null;
            matchLost = false;
            joining = null;
            EnteringMatch?.Invoke(Match);
            if (Match == null) return;
            joining = cameBack ? Match.Reconnect(assignment.Ticket, lastSeq) : Match.Join(assignment.Ticket);
            Connection.Ignore(joining);  // if refused, the server hangs up and we look again
        }

        // Refused, or cut off? If the latter, return to it, whatever the coordinator says: the match
        // may have ended meanwhile, and we would like to know how.
        private void MatchConnectionGone()
        {
            string code = CodeOf(joining);
            matchRetry.Later();
            if (code == null || code == "disconnected" || code == "match_over")
            {
                lastSeq = Math.Max(lastSeq, Match.LastSeq);
                matchLost = true;
                return;
            }
            LastProblem = code;
            if (cameBack) LeaveMatch();
            else DropMatch(code);  // perhaps the coordinator has a better ticket by the next try
        }

        private void LeaveMatch()
        {
            finishedMatch = assignment.Match;
            DropMatch("match_over");
        }

        private void DropMatch(string why)
        {
            MatchClient over = Match;
            Match = null;
            matchLost = cameBack = false;
            over.GiveUp(why);
            over.Dispose();
        }

        private static void Abandon<T>(ref Task<T> dialing) where T : IDisposable
        {
            dialing?.ContinueWith(t =>
            {
                if (t.Status == TaskStatus.RanToCompletion) t.Result.Dispose();
                else _ = t.Exception;
            });
            dialing = null;
        }
    }
}
