using System;
using System.Threading.Tasks;
using Newtonsoft.Json.Linq;

namespace Wickfall
{
    /// <summary>
    /// Watches someone else's match without a seat in it. Get the pass from
    /// <see cref="CoordinatorClient.Spectate"/>; it works until the match ends.
    /// </summary>
    public sealed class SpectatorClient : IDisposable
    {
        private readonly Connection connection;
        private Battle battle;  // the one being watched

        /// <summary>The latest view, or null until the match starts.</summary>
        public SpectatorSnapshot State { get; private set; }

        public event Action<SpectatorSnapshot> StateChanged;
        public event Action<Battle> BattleStarted;
        public event Action<MatchResult> Finished;
        public event Action Disconnected;

        public bool IsConnected => connection.IsOpen;

        private SpectatorClient(Connection connection)
        {
            this.connection = connection;
            connection.Received += OnReceived;
            connection.Closed += () => Disconnected?.Invoke();
        }

        /// <summary>If the connection drops, connect again with the same pass.</summary>
        public static async Task<SpectatorClient> Connect(SpectatorPass pass, NetworkSettings settings = null) =>
            new SpectatorClient(await Connection.Open(pass.Host, pass.Port, pass.Fingerprint != null, pass.Fingerprint, settings));

        /// <summary>Start watching. Subscribe to the events first: the state follows immediately.</summary>
        public Task Join(string ticket) => connection.Request(
            Messages.JoinMatch, new JObject { ["version"] = Messages.ProtocolVersion, ["ticket"] = ticket });

        public void Poll() => connection.Poll();
        public void Dispose() => connection.Dispose();

        /// <summary>Turn to another player.</summary>
        public Task Watch(int seat) => connection.Request(Messages.WatchPlayer, new JObject { ["seat"] = seat });
        public async Task<ScoutReport> Scout(int seat) =>
            (await connection.Request(Messages.ScoutPlayer, new JObject { ["seat"] = seat })).ToObject<ScoutReport>();
        public async Task<Catalog> GetCatalog() => (await connection.Request(Messages.CatalogRequest)).ToObject<Catalog>();

        private void OnReceived(JObject message)
        {
            switch ((string)message["msg"])
            {
                case Messages.SpectatorState:
                    State = message.ToObject<SpectatorSnapshot>();
                    StateChanged?.Invoke(State);
                    break;
                case Messages.CombatStart:
                    battle = message.ToObject<Battle>();
                    BattleStarted?.Invoke(battle);
                    break;
                case Messages.CombatEvent: battle?.Add(message.ToObject<BattleNews>()); break;
                case Messages.MatchResult: Finished?.Invoke(message.ToObject<MatchResult>()); break;
            }
        }
    }
}
