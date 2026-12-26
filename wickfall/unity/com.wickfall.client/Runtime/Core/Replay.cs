using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Text;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;

namespace Wickfall
{
    /// <summary>What a list of recorded matches can show without opening them.</summary>
    public sealed class ReplayInfo
    {
        [JsonProperty("match")] public string Match;
        [JsonProperty("ended_at")] public long EndedAtUnixSeconds;
        [JsonProperty("rounds")] public int Rounds;
        [JsonProperty("length_ms")] public long LengthMs;
        [JsonProperty("players")] public List<ReplayPlayer> Players;  // index equals Seat

        /// <summary>Where someone sat, or 0 if they were not in this match.</summary>
        public int SeatOf(long account) => Math.Max(0, Players.FindIndex(p => p.Account == account));
    }

    public sealed class ReplayPlayer
    {
        [JsonProperty("seat")] public int Seat;
        [JsonProperty("name")] public string Name;
        [JsonProperty("bot")] public bool Bot;
        [JsonProperty("place")] public int Place;
        [JsonProperty("account")] public long? Account;  // null for bots, and in offline matches
    }

    /// <summary>
    /// A recorded match. It holds what there was to see, for all eight players, and the names and numbers of
    /// that day, so it can be watched without a connection and after the game has changed. Watch it with
    /// <see cref="MatchClient.StartReplay"/>; get one from <see cref="Session.GetReplay"/> or a
    /// <see cref="ReplayLibrary"/>. Loading takes a moment, but can be done on any thread.
    /// </summary>
    public sealed class Replay
    {
        private const int LongestText = 64 * 1024 * 1024;

        internal enum Kind { Catalog, Codes, Phase, Player, Change, Shop, Battle, Result, End, Unknown }

        /// <summary>One line, read only as far as needed to find it again.</summary>
        internal struct Line
        {
            public long At;
            public int Seat;  // -1 if it is about everyone
            public Kind Kind;
            public string Text;
            public JObject Parse() => JObject.Parse(Text);
        }

        public ReplayInfo Info { get; private set; }
        public Catalog Catalog { get; private set; }
        internal List<Line> Lines { get; } = new List<Line>();
        internal string[] EventNames { get; private set; }
        internal string[] StatusNames { get; private set; }

        private Replay() { }

        /// <summary>Only the beginning of the file has to be there.</summary>
        public static ReplayInfo ReadInfo(Stream file)
        {
            try
            {
                var start = new byte[8];
                Fill(file, start);
                if (Encoding.ASCII.GetString(start, 0, 3) != "WFR") throw new WickfallException("replay_damaged");
                if (start[3] != '1') throw new WickfallException("replay_unknown_format");  // from a newer game
                int size = start[4] | start[5] << 8 | start[6] << 16 | start[7] << 24;
                if (size <= 0 || size > 1 << 20) throw new WickfallException("replay_damaged");
                var header = new byte[size];
                Fill(file, header);
                ReplayInfo info = JsonConvert.DeserializeObject<ReplayInfo>(Encoding.UTF8.GetString(header));
                if (info?.Match == null || info.Players == null) throw new WickfallException("replay_damaged");
                return info;
            }
            catch (Exception e) when (e is JsonException || e is EndOfStreamException)
            {
                throw new WickfallException("replay_damaged");
            }
        }

        /// <summary>Throws "replay_damaged", or "replay_unknown_format" if only a newer game can read it.</summary>
        public static Replay Load(byte[] file)
        {
            var content = new MemoryStream(file, 0, Math.Max(0, file.Length - 4));
            var replay = new Replay { Info = ReadInfo(content) };
            if (!IsWhole(file)) throw new WickfallException("replay_damaged");
            try
            {
                using (var text = new StreamReader(new DeflateStream(content, CompressionMode.Decompress), Encoding.UTF8, false, 65536))
                {
                    string line;
                    long length = 0;
                    while ((line = text.ReadLine()) != null)
                    {
                        if ((length += line.Length) > LongestText) throw new WickfallException("replay_damaged");
                        Line l = Index(line);
                        if (l.Kind == Kind.Catalog) replay.Catalog = l.Parse()["catalog"].ToObject<Catalog>();
                        else if (l.Kind == Kind.Codes) replay.ReadCodes(l.Parse());
                        else if (l.Kind != Kind.Unknown) replay.Lines.Add(l);  // unknown: from a newer game, not needed to follow
                    }
                }
            }
            catch (Exception e) when (e is InvalidDataException || e is JsonException || e is FormatException || e is ArgumentException)
            {
                throw new WickfallException("replay_damaged");
            }
            List<Line> lines = replay.Lines;
            if (replay.Catalog == null || replay.EventNames == null || lines.Count < 2 || lines[0].Kind != Kind.Phase ||
                lines[lines.Count - 1].Kind != Kind.End) throw new WickfallException("replay_damaged");
            return replay;
        }

        /// <summary>Files end with the CRC-32 of everything before, so that nothing damaged gets played.</summary>
        internal static bool IsWhole(byte[] file)
        {
            if (file.Length < 4) return false;
            int end = file.Length - 4;
            uint sum = ~0u;
            for (int i = 0; i < end; i++) sum = Sums[(sum ^ file[i]) & 255] ^ sum >> 8;
            return ~sum == (uint)(file[end] | file[end + 1] << 8 | file[end + 2] << 16 | file[end + 3] << 24);
        }

        private static readonly uint[] Sums = MakeSums();
        private static uint[] MakeSums()
        {
            var sums = new uint[256];
            for (uint i = 0; i < 256; i++)
            {
                uint n = i;
                for (int bit = 0; bit < 8; bit++) n = (n & 1) != 0 ? 0xEDB88320 ^ n >> 1 : n >> 1;
                sums[i] = n;
            }
            return sums;
        }

        private void ReadCodes(JObject codes)
        {
            EventNames = codes["events"].ToObject<string[]>();
            StatusNames = codes["statuses"].ToObject<string[]>();
        }

        // {"t":123,"seat":4,"change":... - only the numbers and the name of what follows are looked at here.
        private static Line Index(string text)
        {
            const string first = "{\"t\":", seat = ",\"seat\":";
            if (!text.StartsWith(first, StringComparison.Ordinal)) throw new FormatException();
            int at = first.Length;
            var line = new Line { Text = text, At = Number(text, ref at), Seat = -1 };
            if (string.CompareOrdinal(text, at, seat, 0, seat.Length) == 0)
            {
                at += seat.Length;
                line.Seat = (int)Number(text, ref at);
            }
            int end = text.IndexOf('"', at + 2);
            line.Kind = KindOf(text.Substring(at + 2, end - at - 2));
            return line;
        }

        private static long Number(string text, ref int at)
        {
            long n = 0;
            int start = at;
            for (; at < text.Length && text[at] >= '0' && text[at] <= '9'; at++) n = n * 10 + (text[at] - '0');
            if (at == start) throw new FormatException();
            return n;
        }

        private static Kind KindOf(string name)
        {
            switch (name)
            {
                case "catalog": return Kind.Catalog;
                case "events": return Kind.Codes;
                case "phase": return Kind.Phase;
                case "player": return Kind.Player;
                case "change": return Kind.Change;
                case "shop": return Kind.Shop;
                case "battle": return Kind.Battle;
                case "result": return Kind.Result;
                case "end": return Kind.End;
                default: return Kind.Unknown;
            }
        }

        private static void Fill(Stream stream, byte[] buffer)
        {
            for (int read = 0; read < buffer.Length;)
            {
                int n = stream.Read(buffer, read, buffer.Length - read);
                if (n == 0) throw new EndOfStreamException();
                read += n;
            }
        }
    }
}
