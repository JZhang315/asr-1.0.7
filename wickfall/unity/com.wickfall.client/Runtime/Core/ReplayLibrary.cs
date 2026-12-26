using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;

namespace Wickfall
{
    /// <summary>
    /// Recorded matches on this device, to be watched at any time, with or without a connection. When there
    /// are too many, the oldest go.
    /// </summary>
    public sealed class ReplayLibrary
    {
        private const string Ending = ".wfr";
        private readonly string folder;
        private readonly int most;

        /// <param name="folder">In Unity, a folder below Application.persistentDataPath.</param>
        public ReplayLibrary(string folder, int most = 200)
        {
            this.folder = folder;
            this.most = most;
        }

        /// <summary>Newest first. Files that cannot be read are left out.</summary>
        public List<ReplayInfo> List()
        {
            var found = new List<ReplayInfo>();
            foreach (string path in Files())
            {
                try
                {
                    using (FileStream file = File.OpenRead(path)) found.Add(Replay.ReadInfo(file));
                }
                catch (Exception e) when (IsTrouble(e) || e is WickfallException) { }
            }
            return found.OrderByDescending(r => r.EndedAtUnixSeconds).ToList();
        }

        public bool Has(string match) => IsName(match) && File.Exists(PathOf(match));

        /// <summary>Throws "no_such_replay" or "replay_damaged".</summary>
        public Replay Load(string match)
        {
            if (!Has(match)) throw new WickfallException("no_such_replay");
            try
            {
                return Replay.Load(File.ReadAllBytes(PathOf(match)));
            }
            catch (Exception e) when (IsTrouble(e))
            {
                throw new WickfallException("no_such_replay");
            }
        }

        /// <summary>False if it could not be kept, for example because the device is full.</summary>
        public bool Save(byte[] file)
        {
            string unfinished = null;
            try
            {
                string match = Replay.ReadInfo(new MemoryStream(file)).Match;
                if (!IsName(match) || !Replay.IsWhole(file)) return false;
                Directory.CreateDirectory(folder);
                string path = PathOf(match);
                unfinished = path + ".new";
                File.WriteAllBytes(unfinished, file);  // first beside it, so that there is never half a replay
                if (File.Exists(path)) File.Delete(path);
                File.Move(unfinished, path);
                // Clocks of devices are not always right, so the new one stays, whatever its date.
                foreach (string old in Files().Where(f => f != path).OrderByDescending(File.GetLastWriteTimeUtc).Skip(most - 1)) File.Delete(old);
                return true;
            }
            catch (Exception e) when (IsTrouble(e) || e is WickfallException)
            {
                try
                {
                    if (unfinished != null) File.Delete(unfinished);  // it would only take up room
                }
                catch (Exception again) when (IsTrouble(again)) { }
                return false;
            }
        }

        public void Delete(string match)
        {
            if (Has(match)) File.Delete(PathOf(match));
        }

        private IEnumerable<string> Files() => Directory.Exists(folder) ? Directory.GetFiles(folder, "*" + Ending) : new string[0];
        private string PathOf(string match) => Path.Combine(folder, match + Ending);
        private static bool IsTrouble(Exception e) => e is IOException || e is UnauthorizedAccessException;
        // Files are named after them, so nothing else may pass.
        private static bool IsName(string match) => !string.IsNullOrEmpty(match) && match.Length <= 64 && match.All(c => c >= '0' && c <= '9' || c >= 'a' && c <= 'f');
    }
}
