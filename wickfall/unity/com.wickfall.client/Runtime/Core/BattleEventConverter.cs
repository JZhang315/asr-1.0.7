using System;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;

namespace Wickfall
{
    internal sealed class BattleEventConverter : JsonConverter<BattleEvent>
    {
        public override BattleEvent ReadJson(JsonReader reader, Type objectType, BattleEvent existingValue,
                                             bool hasExistingValue, JsonSerializer serializer)
        {
            JArray a = JArray.Load(reader);
            var parsed = new BattleEvent
            {
                Tick = (int)a[0],
                Type = ParseType((string)a[1]),
                Source = (int)a[2],
                Target = (int)a[3],
                Amount = (int)a[4],
                Crit = (bool)a[5],
            };
            if (a.Count > 7)
            {
                parsed.Status = Enum.TryParse((string)a[6], true, out StatusKind kind) ? kind : StatusKind.Unknown;
                parsed.Strength = (int)a[7];
            }
            return parsed;
        }

        public override bool CanWrite => false;
        public override void WriteJson(JsonWriter writer, BattleEvent value, JsonSerializer serializer) =>
            throw new NotSupportedException();

        private static BattleEventType ParseType(string name)
        {
            switch (name)
            {
                case "move": return BattleEventType.Move;
                case "leap": return BattleEventType.Leap;
                case "attack": return BattleEventType.Attack;
                case "cast": return BattleEventType.Cast;
                case "damage": return BattleEventType.Damage;
                case "heal": return BattleEventType.Heal;
                case "ward": return BattleEventType.Ward;
                case "status": return BattleEventType.Status;
                case "death": return BattleEventType.Death;
                case "summon": return BattleEventType.Summon;
                case "revive": return BattleEventType.Revive;
                case "item": return BattleEventType.Item;
                default: return BattleEventType.Unknown;  // from a newer server: skip it
            }
        }
    }
}
