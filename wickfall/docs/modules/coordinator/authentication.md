# Authentication

Proves who a connecting player is.

| | |
| --- | --- |
| Files | `src/coordinator/authenticator.hpp`, `authenticator.cpp`; `src/net/https_client.hpp`, `https_client.cpp` |
| Runs on | The coordinator's thread; questions to Steam are asynchronous |
| Used by | `Coordinator::login` |
| Tests | `SteamAuth.*` in `tests/services_test.cpp`; `steam` and `hostile` in `tests/e2e.py` |

## Interface

```cpp
virtual void authenticate(const json::object& hello, Done done) = 0;  // may answer later
```

`done` receives an `AuthResult`: either an `error` code, or an `identity` (the permanent key of the
account), a `name` for a new account, whether one may be created, and a new token if there is one.
The coordinator then finds or creates the [profile](profiles.md) with that identity.

## Two ways to log in

| | `DevAuthenticator` (`--auth dev`) | `SteamAuthenticator` (`--auth steam`) |
| --- | --- | --- |
| For | Development only | Release |
| Proof | A random token the server handed out | A ticket from Steam, checked with Steam |
| Identity | `token:` and the token's SHA-256 | `steam:` and the SteamID |
| New accounts | Anyone, any number | One per Steam account |
| Kept by the client | The token | Nothing |

### Steam

1. The client asks Steam for a ticket for the identity `wickfall` and sends it in hexadecimal.
2. The coordinator calls `ISteamUserAuth/AuthenticateUserTicket` over HTTPS.
3. `interpret` lets the player in only on a clear yes: HTTP 200, `result` is `OK`, a numeric
   `steamid`, and no publisher ban.

| What Steam says | Result |
| --- | --- |
| A clear yes | Logged in |
| An error, or anything other than `OK` | `steam_ticket_rejected` |
| Banned by the publisher | `banned` |
| Nothing, another HTTP status, or a reply nobody can read | `auth_unavailable`: the client tries again |

A SteamID sent by the client is never used. Names from Steam are cleaned to the characters the
game can show; if nothing is left, the player is called "Warden".

## Limits

| Limit | Value |
| --- | --- |
| Failed logins per connection | 5 |
| Questions to Steam at the same time | 64, then `auth_busy` |
| Time for connecting, sending and receiving | 10 seconds |
| Length of a ticket | 5120 hexadecimal digits |

## Keeping the key private

- `WICKFALL_STEAM_KEY` comes from the environment, not from an option.
- It is part of the request's address, so addresses never appear in the log.
- `HttpsClient` always verifies certificate and host name, and needs TLS 1.2 or newer. There is no
  option to turn that off.

## Not verified yet

Steam's documentation does not describe the reply in detail, and the tests use a stand-in. Try it
once with your own key before relying on it. If the reply looks different, players are turned away
rather than let in, and `interpret` is the only function to adapt.

## Changing it

For another login, derive from `Authenticator`, choose a new prefix for its identities, and create it
in the constructor of `Coordinator`. On the client, implement `ILogin`, see
[Unity client](../client/unity-client.md).
