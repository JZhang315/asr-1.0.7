using UnityEngine;

namespace Wickfall
{
    /// <summary>
    /// Runs a <see cref="Wickfall.Session"/> from Update. Put one in your first scene and read
    /// <see cref="Session"/> from your own scripts. Override <see cref="CreateLogin"/> for another
    /// kind of login; the Steam sample does.
    /// </summary>
    public class WickfallSession : MonoBehaviour
    {
        [SerializeField] private string host = "127.0.0.1";
        [SerializeField] private int port = 7000;
        [Tooltip("Always on in a published game. The coordinator needs a certificate for this host.")]
        [SerializeField] private bool encrypted = false;
        [Tooltip("For tests only: the SHA-256 of a coordinator certificate that nobody has signed.")]
        [SerializeField] private string trustedCertificate = "";
        [Tooltip("Raise it with every release. The server can ask older games to update.")]
        [SerializeField] private int build = 1;
        [Tooltip("Set different values to test several players on one machine; they share PlayerPrefs.")]
        [SerializeField] private string accountSlot = "";
        [Tooltip("Keep every match on this device, to be watched later without a connection. About 150 KB each.")]
        [SerializeField] private bool saveReplays = true;

        private NetworkReachability network;

        public Session Session { get; private set; }

        /// <summary>
        /// Who was logged in last on this device, also before there is a connection, or 0. A replay seen through
        /// their eyes: MatchClient.StartReplay(replay, replay.Info.SeatOf(Account)).
        /// </summary>
        public long Account => long.TryParse(PlayerPrefs.GetString(Key("account"), ""), out long id) ? id : 0;

        private string Key(string what) => "wickfall." + what + "." + host + ":" + port + "." + accountSlot;
        private string TokenKey => Key("token");

        private void Awake()
        {
            DontDestroyOnLoad(gameObject);
            Application.runInBackground = true;  // or matches would freeze when the window loses focus
            network = Application.internetReachability;
            Session = new Session(host, port, CreateLogin(), CreateNetworkSettings(),
                                  new ReplayLibrary(System.IO.Path.Combine(Application.persistentDataPath, "replays"))) { SavesReplays = saveReplays };
            Session.LoggedIn += client => PlayerPrefs.SetString(Key("account"), client.Account.ToString());
        }

        /// <summary>By default a token in PlayerPrefs, which is not encrypted: for development only.</summary>
        protected virtual ILogin CreateLogin() =>
            new SavedTokenLogin(() => PlayerPrefs.GetString(TokenKey, null), token =>
            {
                PlayerPrefs.SetString(TokenKey, token);
                PlayerPrefs.Save();
            });

        /// <summary>By default patient enough for 3G.</summary>
        protected virtual NetworkSettings CreateNetworkSettings() =>
            new NetworkSettings { Encrypted = encrypted, TrustedCertificate = trustedCertificate, Build = build };

        private void Update()
        {
            // From Wi-Fi to mobile data or back, every open connection is dead, though nobody says so.
            NetworkReachability now = Application.internetReachability;
            if (now != network)
            {
                network = now;
                if (now != NetworkReachability.NotReachable) Session.NetworkChanged();
            }
            Session.Poll();
        }

        // Phones suspend apps in the background, and often cut their connections meanwhile.
        private void OnApplicationPause(bool paused)
        {
            if (!paused) Session?.NetworkChanged();
        }

        private void OnDestroy() => Session?.Dispose();
    }
}
