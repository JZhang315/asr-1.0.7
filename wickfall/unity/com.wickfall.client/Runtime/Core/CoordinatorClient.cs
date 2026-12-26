using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using Newtonsoft.Json.Linq;

namespace Wickfall
{
    /// <summary>
    /// Login, party, lobby, queue and profile. When a request completes, the matching property
    /// (<see cref="Party"/>, <see cref="Lobby"/> and so on) already shows the result.
    /// </summary>
    public sealed class CoordinatorClient : IDisposable
    {
        private readonly Connection connection;

        public SharedObjects Objects { get; } = new SharedObjects();
        public long Account { get; private set; }
        /// <summary>Set after creating an account. Keep it safe: it is the only way back in.</summary>
        public string NewToken { get; private set; }

        public Profile Profile => Objects.Get<Profile>("profile");
        public Group Party => Objects.Get<Group>("party");
        public Group Lobby => Objects.Get<Group>("lobby");
        public QueueStatus Queue => Objects.Get<QueueStatus>("queue");
        /// <summary>The match this player belongs in, from MatchFound until it is over; null otherwise.</summary>
        public MatchAssignment Match { get; private set; }

        /// <summary>Opponents are known; a server is being prepared.</summary>
        public event Action<MatchAssignment> MatchFound;
        /// <summary>The server is ready and the assignment complete. A <see cref="Session"/> joins by itself.</summary>
        public event Action<MatchAssignment> ServerReady;
        /// <summary>
        /// With a <see cref="Session"/>, also after a login if the match ended while the player was away.
        /// </summary>
        public event Action<MatchOver> MatchOver;
        public event Action<MatchVoid> MatchVoid;
        /// <summary>The server closed the session for this reason, e.g. "logged_in_elsewhere".</summary>
        public event Action<string> Kicked;
        /// <summary><see cref="Service"/> has changed.</summary>
        public event Action ServiceChanged;
        public event Action Disconnected;

        /// <summary>News from the people who run the servers, and maintenance. Never null.</summary>
        public ServiceNotice Service { get; private set; } = new ServiceNotice();
        /// <summary>Set once a login has failed with "banned", or someone was banned while playing.</summary>
        public BanNotice Ban { get; private set; }

        public bool IsConnected => connection.IsOpen;
        /// <summary>How long a request and its reply take at the moment, 0 while unknown.</summary>
        public int LatencyMs => (int)connection.LatencyMs;

        // Lets the server tell a login that was held up on its way from the one that came after it.
        internal string ClientId;
        internal long Attempt;
        // Nobody listens to our events yet. How a match ended is among the shared objects as well, and can wait there.
        internal bool HoldsEndings;
        private readonly int build;
        private string refusal;  // said without being asked

        private CoordinatorClient(Connection connection, NetworkSettings settings)
        {
            this.connection = connection;
            build = (settings ?? NetworkSettings.Default).Build;
            connection.Received += OnReceived;
            connection.Closed += () => Disconnected?.Invoke();
        }

        /// <summary>
        /// Connect; then log in with one of the methods below, calling
        /// <see cref="Poll"/> meanwhile. <see cref="Session"/> does all of this for you.
        /// </summary>
        public static async Task<CoordinatorClient> Connect(string host, int port, NetworkSettings settings = null) =>
            await Connect(host, port, settings, 0);

        internal static async Task<CoordinatorClient> Connect(string host, int port, NetworkSettings settings, double patienceSeconds) =>
            new CoordinatorClient(await Connection.Open(host, port, (settings ?? NetworkSettings.Default).Encrypted,
                                                        string.IsNullOrEmpty(settings?.TrustedCertificate) ? null : settings.TrustedCertificate,
                                                        settings, patienceSeconds), settings);

        public async Task CreateAccount(string name) => await Login(new JObject { ["name"] = name });
        public async Task Resume(string token) => await Login(new JObject { ["token"] = token });

        /// <param name="ticketHex">From Steam's GetAuthTicketForWebApi, in hexadecimal.</param>
        public async Task LogInWithSteam(string ticketHex, string personaName) =>
            await Login(new JObject { ["steam_ticket"] = ticketHex, ["name"] = personaName });

        private async Task Login(JObject credentials)
        {
            credentials["version"] = Messages.ProtocolVersion;
            credentials["build"] = build;
            if (ClientId != null) (credentials["client"], credentials["attempt"]) = (ClientId, Attempt);
            JObject reply;
            try
            {
                reply = await connection.Request(Messages.LoginRequest, credentials);
            }
            catch (WickfallException e) when (e.Code == "banned")
            {
                Ban = e.Answer?.ToObject<BanNotice>();
                throw;
            }
            catch (WickfallException e) when (e.Code == "disconnected" && refusal != null)
            {
                throw new WickfallException(refusal);  // for example "encryption_required": it did not even read the request
            }
            Account = (long)reply["account"];
            NewToken = (string)reply["token"];
        }

        public void Poll() => connection.Poll();
        internal void Probe() => connection.Probe();

        /// <summary>If a match ended while we were away, say so now. Not if it is the one we know about.</summary>
        internal void TellMissedEnding(string known)
        {
            JObject last = Objects.Get<JObject>("last_match");
            if (last == null) return;
            if ((string)last["match"] == known) Confirm(last);  // the first time did not get through
            else TellEnding(last);
        }

        private void TellEnding(JObject how)
        {
            if (how["reason"] != null) MatchVoid?.Invoke(how.ToObject<MatchVoid>());
            else MatchOver?.Invoke(how.ToObject<MatchOver>());
            Confirm(how);
        }

        // Until then the server tells us at every login.
        private void Confirm(JObject ending) =>
            Connection.Ignore(connection.Request(Messages.MatchEndSeen, new JObject { ["match"] = ending["match"] }));

        public void Dispose() => connection.Dispose();

        public Task CreateParty() => connection.Request(Messages.CreateParty);
        public Task JoinParty(string code) => connection.Request(Messages.JoinParty, new JObject { ["code"] = code });
        public Task LeaveParty() => connection.Request(Messages.LeaveParty);
        public Task KickFromParty(long account) => connection.Request(Messages.KickFromParty, new JObject { ["account"] = account });

        public Task EnterQueue(string region) => connection.Request(Messages.MatchmakingRequest, new JObject { ["region"] = region });
        public Task LeaveQueue() => connection.Request(Messages.CancelMatchmaking);

        public Task CreateLobby(string region) => connection.Request(Messages.CreateLobby, new JObject { ["region"] = region });
        public Task JoinLobby(string code) => connection.Request(Messages.JoinLobby, new JObject { ["code"] = code });
        public Task LeaveLobby() => connection.Request(Messages.LeaveLobby);
        public Task StartLobby() => connection.Request(Messages.StartLobby);

        /// <summary>Ask to watch the match this player is in.</summary>
        public async Task<SpectatorPass> Spectate(long account) =>
            (await connection.Request(Messages.SpectateRequest, new JObject { ["account"] = account })).ToObject<SpectatorPass>();

        /// <summary>
        /// Tell the people who run the servers about someone from the same match, which can still be running. They
        /// can watch its replay.
        /// </summary>
        /// <param name="reason">One of <see cref="ReportReasons"/>.</param>
        /// <param name="text">What happened, up to 300 characters. Optional.</param>
        public Task Report(long account, string match, string reason, string text = "") =>
            connection.Request(Messages.ReportPlayer, new JObject { ["account"] = account, ["match"] = match, ["reason"] = reason, ["text"] = text });

        public async Task<List<Region>> GetRegions() =>
            (await connection.Request(Messages.RegionsRequest))["regions"].ToObject<List<Region>>();
        public async Task<Profile> GetProfile(long account) =>
            (await connection.Request(Messages.ProfileRequest, new JObject { ["account"] = account }))["profile"].ToObject<Profile>();
        public async Task<List<LeaderboardEntry>> GetLeaderboard(int count = 20) =>
            (await connection.Request(Messages.LeaderboardRequest, new JObject { ["count"] = count }))["entries"]
            .ToObject<List<LeaderboardEntry>>();

        /// <summary>One part of a replay. Session.GetReplay puts them together.</summary>
        internal Task<JObject> ReplayPart(string match, long from) =>
            connection.Request(Messages.ReplayRequest, new JObject { ["match"] = match, ["from"] = from });

        private void OnReceived(JObject message)
        {
            if (Objects.Handle(message)) return;
            switch ((string)message["msg"])
            {
                case Messages.MatchFound:
                    Match = message.ToObject<MatchAssignment>();
                    MatchFound?.Invoke(Match);
                    break;
                case Messages.ServerConnectionInfo:
                    MatchAssignment complete = message.ToObject<MatchAssignment>();
                    if (Match != null && Match.Match == complete.Match)
                        (complete.Region, complete.Players) = (Match.Region, Match.Players);
                    Match = complete;
                    ServerReady?.Invoke(Match);
                    break;
                case Messages.MatchRewards:
                case Messages.MatchCancelled:
                    Match = null;
                    if (!HoldsEndings) TellEnding(message);
                    break;
                case Messages.ServiceNotice:
                    Service = message.ToObject<ServiceNotice>();
                    ServiceChanged?.Invoke();
                    break;
                case Messages.Error:
                    refusal = (string)message["code"];
                    if (refusal == "banned") Ban = message.ToObject<BanNotice>();
                    Kicked?.Invoke(refusal);
                    break;
            }
        }
    }
}
