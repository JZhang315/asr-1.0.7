using System;
using System.Diagnostics;

namespace Wickfall
{
    /// <summary>
    /// Whether to encrypt, and how patient to be with the network. The defaults suit mobile networks down to 3G, where a few
    /// seconds without a word are normal, but a link can also be dead without anyone being told.
    /// </summary>
    public sealed class NetworkSettings
    {
        /// <summary>
        /// Encrypt everything, and make sure to talk to the real server. Always on in a published game; the
        /// coordinator needs a certificate for it (--tls-cert). Match servers follow by themselves.
        /// </summary>
        public bool Encrypted;
        /// <summary>
        /// Accept only the coordinator's certificate with this SHA-256, in hexadecimal: for tests with one that nobody
        /// has signed. Leave it empty in a published game, or players are locked out when the certificate is renewed.
        /// </summary>
        public string TrustedCertificate;
        /// <summary>
        /// Counts up with every release of your game. The server can ask older ones to update; logging in then
        /// fails with "update_required".
        /// </summary>
        public int Build;

        /// <summary>After hearing nothing for this long, ask the server for a sign of life.</summary>
        public double AskAfterSeconds = 4;
        /// <summary>After hearing nothing for this long, give the connection up and make a new one.</summary>
        public double LostAfterSeconds = 12;
        /// <summary>The same right after <see cref="Session.NetworkChanged"/>, when the link is probably dead.</summary>
        public double LostAfterChangeSeconds = 3;
        /// <summary>
        /// How long a new connection may take to be made, and then to give its first answer. Shorter, because
        /// an attempt that began while there was no service is better started over. It grows with each failure,
        /// up to <see cref="LostAfterSeconds"/>, so that a really slow network gets its chance, too.
        /// </summary>
        public double FirstAnswerSeconds = 5;
        /// <summary>Pause before trying again. Doubles with each failure, up to the longest.</summary>
        public double FirstRetrySeconds = 0.5;
        public double LongestRetrySeconds = 10;
        /// <summary>For the connection to a match, which goes on without us.</summary>
        public double LongestMatchRetrySeconds = 3;

        internal static readonly NetworkSettings Default = new NetworkSettings();
    }

    /// <summary>When to try again. A little random, so that a whole city does not come back in the same instant.</summary>
    internal sealed class Retry
    {
        private static readonly Random Random = new Random();
        private readonly double first, longest;
        private readonly Stopwatch watch = Stopwatch.StartNew();
        private double delay, pause;

        public int Failures { get; private set; }

        public Retry(double firstSeconds, double longestSeconds) => (first, longest, delay) = (firstSeconds, longestSeconds, firstSeconds);

        public bool Due => watch.Elapsed.TotalSeconds >= pause;

        /// <summary>How long the next attempt may take.</summary>
        public double Patience(NetworkSettings settings) =>
            Math.Min(settings.LostAfterSeconds, settings.FirstAnswerSeconds * Math.Pow(1.5, Failures));

        public void Later()
        {
            Failures++;
            pause = delay * (0.6 + 0.4 * Random.NextDouble());
            delay = Math.Min(delay * 2, longest);
            watch.Restart();
        }

        /// <summary>No need to wait any longer, and be quick about the next failures, too.</summary>
        public void Now()
        {
            Failures = 0;
            (delay, pause) = (first, 0);
        }
    }
}
