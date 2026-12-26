using System;
using System.Collections.Generic;
using Newtonsoft.Json.Linq;

namespace Wickfall
{
    /// <summary>Client side of the coordinator's shared object cache: a mirror of what this player may see.</summary>
    public sealed class SharedObjects
    {
        private sealed class Entry
        {
            public long Version;
            public JToken Data;
            public object Typed;
        }

        private readonly Dictionary<(string type, string id), Entry> entries =
            new Dictionary<(string, string), Entry>();

        /// <summary>The type of the object that appeared, changed or went away.</summary>
        public event Action<string> Changed;

        /// <summary>The player's object of a type, or null. There is at most one of each today.</summary>
        public T Get<T>(string type) where T : class
        {
            foreach (var pair in entries)
                if (pair.Key.type == type)
                    return (T)(pair.Value.Typed ?? (pair.Value.Typed = pair.Value.Data.ToObject<T>()));
            return null;
        }

        /// <summary>Returns false if the message is about something else.</summary>
        internal bool Handle(JObject message)
        {
            switch ((string)message["msg"])
            {
                case Messages.SharedObjects:  // everything, on login: whatever is missing is gone
                    var types = new HashSet<string>();
                    foreach (var key in entries.Keys) types.Add(key.type);
                    entries.Clear();
                    foreach (JToken o in (JArray)message["objects"])
                    {
                        Store(o);
                        types.Add((string)o["type"]);
                    }
                    foreach (string type in types) Changed?.Invoke(type);
                    return true;
                case Messages.SharedObjectChanged:
                    if (Store(message)) Changed?.Invoke((string)message["type"]);
                    return true;
                case Messages.SharedObjectRemoved:
                    if (entries.Remove(((string)message["type"], (string)message["id"])))
                        Changed?.Invoke((string)message["type"]);
                    return true;
                default:
                    return false;
            }
        }

        private bool Store(JToken o)
        {
            var key = ((string)o["type"], (string)o["id"]);
            long version = (long)o["version"];
            if (entries.TryGetValue(key, out Entry old) && old.Version >= version) return false;
            entries[key] = new Entry { Version = version, Data = o["data"] };
            return true;
        }
    }
}
