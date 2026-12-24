using Arena.Client.Util;
using Arena.TestClient;

var o = Options.Parse(args);
SimpleLog.Level = o.GetBool("verbose", false) ? LogLevel.Debug : (o.Has("log-level") ? Enum.Parse<LogLevel>(o.Get("log-level", "Info"), true) : LogLevel.Info);

switch (o.Command?.ToLowerInvariant())
{
    case "selftest":
        return SelfTest.Run();
    case "play":
        return await PlayCommand.Run(o);
    case "bots":
        return await BotsCommand.Run(o);
    case "scenario":
        return await ScenarioCommand.Run(o);
    default:
        Console.WriteLine(
            """
            ArenaTestClient - test client for the Arena game server

            usage: ArenaTestClient <command> [options]

            commands
              selftest                 offline protocol round-trip + frame parser tests
              play                     interactive console client (--user --pass); after login it shows the
                                       advertisements, the news and the main page (--portal false skips them,
                                       --open-ads opens the pictures, --ad-seconds 3, --app-version 1.0.0)
              bots                     N scripted bots (--count --room --prefix --pass --ramp-per-sec
                                       --duration --chaos --input-hz --start)
              scenario                 automated server-logic tests (--long, --scenario-battle-timeout,
                                       --ready-timeout <sec> enables the ready-timeout case,
                                       --admin-pass <password> [--admin-user admin] also tests what an
                                       administrator does: ban, reward amounts, uploads, releases)

            common options
              --host 127.0.0.1  --port 7777  --tls true|false (default true)  --insecure true (accept any cert)
              --ca <file>       trust this CA / self-signed cert instead (with --insecure false)
              --verbose         debug logging (also prints every snapshot in play mode)
              --auto-reconnect true|false
              --auto-ready true|false   send ReadyReq automatically on RoomEnter (default true)
              --latency <ms>    simulate this round-trip time inside the client (default 0)
            """);
        return o.Command == null ? 0 : 2;
}
