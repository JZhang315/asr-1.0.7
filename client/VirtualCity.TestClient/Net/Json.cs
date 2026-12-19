using System.Buffers;
using System.Globalization;
using System.Text.Encodings.Web;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace VirtualCity.TestClient.Net;

public static class Json
{
    public static readonly JsonSerializerOptions Options = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
        Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping,
    };

    public static JsonElement Parse(string text)
    {
        using var doc = JsonDocument.Parse(text);
        return doc.RootElement.Clone();
    }

    public static JsonElement Parse(ReadOnlyMemory<byte> utf8)
    {
        using var doc = JsonDocument.Parse(utf8);
        return doc.RootElement.Clone();
    }

    /// <summary>Converts anonymous objects / dictionaries / JsonElement into a JsonElement.</summary>
    public static JsonElement ToElement(object value) =>
        value is JsonElement je ? je : JsonSerializer.SerializeToElement(value, value.GetType(), Options);

    /// <summary>Builds a REQUEST body: rid and op first, then all fields at top level (PROTOCOL.md §2.1).</summary>
    public static byte[] BuildRequest(long rid, string op, JsonElement? fields)
    {
        var buffer = new ArrayBufferWriter<byte>(256);
        using (var w = new Utf8JsonWriter(buffer, new JsonWriterOptions { Encoder = Options.Encoder }))
        {
            w.WriteStartObject();
            w.WriteNumber("rid", rid);
            w.WriteString("op", op);
            if (fields is { } f && f.ValueKind != JsonValueKind.Null && f.ValueKind != JsonValueKind.Undefined)
            {
                if (f.ValueKind != JsonValueKind.Object)
                    throw new ArgumentException("request fields must be a JSON object");
                foreach (var p in f.EnumerateObject())
                {
                    if (p.NameEquals("rid") || p.NameEquals("op")) continue;
                    p.WriteTo(w);
                }
            }
            w.WriteEndObject();
        }
        return buffer.WrittenSpan.ToArray();
    }

    public static string Compact(JsonElement e, int max = 400)
    {
        var s = e.ValueKind == JsonValueKind.Undefined ? "<undefined>" : e.GetRawText();
        return s.Length <= max ? s : s[..max] + $"…(+{s.Length - max})";
    }
}

/// <summary>Lenient accessors for JSON trees with dotted paths ("profile.appearance.face", "teams.0.players").</summary>
public static class JsonElementExtensions
{
    public static JsonElement? Get(this JsonElement e, string path)
    {
        var cur = e;
        foreach (var part in path.Split('.'))
        {
            if (cur.ValueKind == JsonValueKind.Object)
            {
                if (!cur.TryGetProperty(part, out var next)) return null;
                cur = next;
            }
            else if (cur.ValueKind == JsonValueKind.Array && int.TryParse(part, NumberStyles.None, CultureInfo.InvariantCulture, out int idx))
            {
                if (idx >= cur.GetArrayLength()) return null;
                cur = cur[idx];
            }
            else return null;
        }
        return cur;
    }

    public static bool Has(this JsonElement e, string path) => e.Get(path) is { ValueKind: not JsonValueKind.Null };

    public static bool IsNull(this JsonElement e, string path) => e.Get(path) is null or { ValueKind: JsonValueKind.Null };

    public static string? Str(this JsonElement e, string path) =>
        e.Get(path) is { ValueKind: JsonValueKind.String } v ? v.GetString() : null;

    public static long? Long(this JsonElement e, string path)
    {
        if (e.Get(path) is not { ValueKind: JsonValueKind.Number } v) return null;
        if (v.TryGetInt64(out var l)) return l;
        return (long)v.GetDouble();
    }

    public static double? Num(this JsonElement e, string path) =>
        e.Get(path) is { ValueKind: JsonValueKind.Number } v ? v.GetDouble() : null;

    public static bool? Bool(this JsonElement e, string path) =>
        e.Get(path) switch
        {
            { ValueKind: JsonValueKind.True } => true,
            { ValueKind: JsonValueKind.False } => false,
            _ => null,
        };

    public static IEnumerable<JsonElement> Arr(this JsonElement e, string path) =>
        e.Get(path) is { ValueKind: JsonValueKind.Array } v ? v.EnumerateArray() : Enumerable.Empty<JsonElement>();

    public static IEnumerable<JsonProperty> Props(this JsonElement e, string path) =>
        e.Get(path) is { ValueKind: JsonValueKind.Object } v ? v.EnumerateObject() : Enumerable.Empty<JsonProperty>();
}
