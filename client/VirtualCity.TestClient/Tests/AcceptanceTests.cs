using System.Runtime.InteropServices;

namespace VirtualCity.TestClient.Tests;

/// <summary>Registry of all acceptance tests (SRS §19, §25).</summary>
public static partial class AcceptanceTests
{
    public static IReadOnlyList<TestCase> All() => new List<TestCase>
    {
        new("AT-001", "Registration (+ USERNAME_TAKEN, INVALID_CREDENTIALS)", AT001),
        new("AT-002", "Login → character selection (needCharacter, resumeToken, takeover)", AT002),
        new("AT-003", "Character selection: six models + select", AT003),
        new("AT-004", "Character customization persists; ITEM_NOT_OWNED", AT004),
        new("AT-005", "Character switching inside a city (appearance event, position kept)", AT005),
        new("AT-006", "City admission: NO_CHARACTER, LEVEL_TOO_LOW, CITY_FULL", AT006),
        new("AT-007", "Movement synchronization + server correction", AT007),
        new("AT-008", "Interaction area: public chat delivered", AT008),
        new("AT-009", "Non-interaction area: CHAT_DISABLED", AT009),
        new("AT-010", "Shop: catalog, purchase, limits, level, funds", AT010),
        new("AT-011", "Restaurant: reservation, owner approval, room chat, order", AT011),
        new("AT-012", "Photo studio: HTTPS upload, re-encode/EXIF strip, moderation, rating, report, delete", AT012, TimeoutSec: 180),
        new("AT-012b", "Media upload security: signatures, expiry, 409/411/413/415/422", AT012b, TimeoutSec: 180),
        new("AT-013", "Ice rink training updates skating skills", AT013),
        new("AT-014", "Ice rink pair competition (invite → party → match)", AT014, TimeoutSec: 150),
        new("AT-015", "Sports facility entry (permitted / LEVEL_TOO_LOW)", AT015),
        new("AT-016", "Matchmaking: two solo players matched", AT016, TimeoutSec: 150),
        new("AT-017", "Competition result calculated and stored", AT017, TimeoutSec: 150),
        new("AT-018", "Progression: EXP and skills update", AT018),
        new("AT-019", "Inventory persists across re-login", AT019),
        new("AT-020", "City map UI (zoom/pan/selection)", NotClientVerifiable("map UI interaction is a game-client UI feature; map data/hierarchy is covered by AT-021")),
        new("AT-021", "Map status reflects server state", AT021),
        new("AT-022", "Disconnection: link-dead, resume restored", AT022),
        new("AT-023", "Client portability", ctx => throw new SkipException(
            $"applies to the game client; this test client runs on {RuntimeInformation.OSDescription} – run the suite on Windows and Linux")),
        new("AT-024", "Server portability", NotClientVerifiable("run this suite against the Windows and the Ubuntu server builds and compare")),
        new("AT-025", "TLS: valid OK, wrong host / untrusted CA rejected", AT025),
        new("AT-026", "3G simulation: normal/poor (+severe informational)", AT026, TimeoutSec: 400),
        new("AT-027", "Reconnection after link stall (link-dead detection + resume)", AT027, TimeoutSec: 150),
        new("AT-028", "Transaction retry is idempotent", AT028),
        new("AT-029", "Monitoring: telemetry API sections (API level)", AT029, NeedsAdmin: true),
        new("AT-030", "Monitoring outage display", NotClientVerifiable("stale-telemetry display is a Monitor (web) feature")),
        new("AT-031", "Admin permissions (401/403)", AT031, NeedsAdmin: true),
        new("ADM-ANN", "Admin announce → clients receive 'announcement'", ADMANN, NeedsAdmin: true),
        new("CH-001", "Chat: private seq, idempotent resend, history paging, conversations/unread", CH001),
        new("CH-002", "Chat: delivered/read receipts, typing (throttled)", CH002),
        new("CH-003", "Chat: messages missed during a connection drop arrive via chatSync", CH003, TimeoutSec: 90),
        new("CH-004", "Chat: public context history, room receipts/typing, access control", CH004),
        new("AT-032", "Alerts", NotClientVerifiable("alerting is implemented by the Monitor")),
        // Cluster mode (PROTOCOL.md §9) – SKIP without --gateway.
        new("CL-001", "Cluster: gateway health/cities/register/login → join; errors; USE_GATEWAY", CL001),
        new("CL-002", "Cluster: enterCity on another server → transfer, state kept", CL002),
        new("CL-003", "Cluster: friends + presence across servers", CL003),
        new("CL-004", "Cluster: admin announce scope=cluster reaches all servers", CL004, NeedsAdmin: true),
        new("CL-005", "Cluster: second login routed to the user's server, old session kicked", CL005),
        new("CL-006", "Cluster: join ticket security (tampered, reused, wrong server)", CL006),
        new("CL-007", "Cluster: abrupt disconnect → /v1/resume → resume restored", CL007),
        new("CL-008", "Cluster: listCities totals, instances, local flags", CL008),
    };

    private static Func<TestContext, Task> NotClientVerifiable(string reason) => _ => throw new SkipException(reason);
}
