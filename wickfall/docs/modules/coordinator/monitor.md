# Monitor

A web page for whoever runs the servers: what needs attention, how many are playing, how busy the servers
are, and what has happened. With a second key, [operators](moderation.md) can also do something.

| | |
| --- | --- |
| Files | `src/coordinator/monitor.hpp`, `monitor.cpp`, `status.cpp`, `metrics.cpp`; `src/net/http_server.hpp`, `http_server.cpp`, `usage.hpp`, `usage.cpp`; the page is in `monitor/src` |
| Runs on | The coordinator's thread; the page in a browser |
| Used by | [Coordinator core](coordinator.md) |
| Tests | `MonitorTest.*`, `Stopwatches.*` in `tests/services_test.cpp`; `monitor` in `tests/e2e.py`; `monitor_page` for the page's own logic |

## Start it

```sh
cd monitor && npm install && npm run build && cd ..       # once, and after changing the page
export WICKFALL_MONITOR_KEY=$(openssl rand -hex 16)       # what you will be asked for
./build/wickfall_coordinator
```

Then open <http://127.0.0.1:7080> and enter the key. Without `WICKFALL_MONITOR_KEY` and
`WICKFALL_ADMIN_KEY` the monitor is off. The second one also shows the part for [operators](../../going-live.md#operators), with names in it.

| Option of the coordinator | Default | Meaning |
| --- | --- | --- |
| `--monitor-bind` | `127.0.0.1` | Address of the page |
| `--monitor-port` | `7080` | Its port |
| `--monitor-files` | `monitor/dist` | Where the built page is |

**From another computer,** leave the address as it is and use a tunnel:
`ssh -L 7080:127.0.0.1:7080 your-server`. The monitor does not encrypt, so if it has to be on a network, put a
proxy with TLS in front of it.

## What it shows

![The dashboard with six regions](../../images/monitor.png)

What needs attention is on top of every view, worst first. See below.

| View | Contents |
| --- | --- |
| Dashboard | The whole at a glance, see the next table |
| Servers | One row for each match server. Click a name for its own charts, and for operators the button to stop it. Below, the load of all together |
| Matches | Phase, round, who is connected. Can be reduced to those with players missing. Operators can stop one |
| Events | Warnings and errors; everyday events on request. What repeats itself is counted. Beside it, the coordinator: its load, encryption, last backup, recorded matches, logins, and matches since it started |
| Operators | Only with their key: notices, maintenance, players, reports, bans, and what was done |

Everything on the dashboard is measured, nothing is decoration but the frames and the turning marks:

| Part | Means |
| --- | --- |
| Ring on the left | Outside, how much of the room for matches is in use; inside, the network thread and the workers of the busiest server. In the middle the worst problem there is, or "All well" |
| Match servers | How full each is; those that are not connected come first |
| Map | Regions with their players. The larger the dot, the more. A line is the link to the coordinator: a light runs along it while people play there, and it is red and dashed when no server of the region is connected. Click a region to see only that |
| Player activity | Online, in a match, in the queue: over 15 minutes, an hour or a day. Point at it, or use the arrow keys; every chart has a table, too |
| Ring on the right | One piece for each thing that protects players: encryption, logins, certificate, backup. Violet if it is fine, dashed if it is a weak point |
| Bar at the bottom | Time, how long the coordinator has been running and its load; requests, data, and how long 99% of requests wait at most |

It reads anew every 2 seconds, and rests while the page is not visible. If the coordinator is gone, the page says
so and keeps showing the last state, dimmed.

**Regions on the map.** Where a region is, nobody tells the page: it looks up the name in `places.json`, first as it is, then without
its last part (`eu-west-2`, `eu-west`, `eu`). About 50 usual names are in there. Regions it does not know are listed below the
map. To add yours, change `monitor/dist/places.json` and start the coordinator again; the page need not be built anew. Change
`monitor/public/places.json` as well, or the next build brings back the old one:

```json
{"coordinator": [50.1, 8.7], "regions": {"eu": [50, 9], "home": [47.4, 8.5]}}
```

Each place is latitude and longitude. With `coordinator`, the lines start there, otherwise at the lower edge.

## What needs attention

| Problem | Warning | Critical |
| --- | --- | --- |
| A match server is not connected | | Always |
| No match server at all | | Always |
| The network thread of a server is busy | Over 70% | Over 90% |
| Its workers are busy | Over 80% | Over 95% |
| 99% of requests wait for a worker up to | Over 50 ms | Over 250 ms |
| A region has no room for more matches | Nobody is waiting | Players are waiting |
| Matches were cancelled in the last 10 minutes | Always | |
| The certificate expires | In less than 14 days | In less than 3 days |
| Profiles cannot be saved or copied | | Always |
| Maintenance: no new matches | Always | |

The limits are in `findProblems` in `status.cpp`.

## Where the numbers come from

- **Match servers** send them with every heartbeat, see the [internal link](../../protocol.md#internal-link).
  Waiting time is measured for each request, from the network thread handing it over until a worker takes it:
  the first thing to grow when a server has too much to do.
- **History** is kept in memory: every 5 seconds for an hour, every minute for a day. It starts anew with the
  coordinator. Charts show averages, but the worst moment for load and waiting time, so that a short peak does
  not disappear in a long view.
- **Nothing about people:** no names and no accounts, only how many. Events can contain network addresses, of
  clients that were hung up on, and what operators did. Names of players are only shown to operators.

## The data

All but the last need the header `Authorization: Bearer <key>`, and work for your own tools as well:

| Address | Answer |
| --- | --- |
| `/api/status` | Everything as it is now; `problems` is empty when all is well |
| `/api/history?seconds=900` | Lists of numbers for the charts, `start` and `step` in milliseconds. `seconds` can be 900, 3600 or 86400; add `region` or `server` for only one |
| `/metrics` | Most of it in the text format of Prometheus, for [alarms](../../going-live.md#alarms) |
| `/api/act` | `POST` with the operators' key: see [Orders](moderation.md#orders) |
| `/healthz` | `ok`, as long as the coordinator works |

```sh
curl -s -H "Authorization: Bearer $WICKFALL_MONITOR_KEY" http://127.0.0.1:7080/api/status
```

The fields are described in `monitor/src/api.ts`.

## Security

- The key is compared in constant time, and every wrong one costs a second.
- `POST` is answered in one place only, and only with the operators' key. There are no cookies, so no other page can make a
  browser send something in their name. Files are read once at the start, so no request can reach any other.
- The page loads nothing from elsewhere, and cannot be put into a frame.
- The key stays in the browser tab, and is gone when that is closed.

## The page

React with TypeScript, built by Vite. It has no other packages; the charts and the map are its own. The font is Rajdhani, under the Open
Font License (`monitor/src/fonts`), and the land on the map is from Natural Earth, which is public domain. Both are part of the page, so it
needs no internet.

The colours of the charts were checked for contrast and colour blindness on the dark background; states always have a sign and a word
besides their colour. There is only this dark look. Movement stops on devices that are set to reduce it; otherwise it costs the browser about a
tenth of a processor core without a graphics card.

| File in `monitor/src` | Purpose |
| --- | --- |
| `main.tsx`, `App.tsx` | Signing in, the views, and what is around them |
| `Overview.tsx`, `Ring.tsx`, `WorldMap.tsx`, `Sparkline.tsx` | The dashboard and its parts |
| `Panel.tsx`, `styles.css` | The frames, and the whole look. All colours are at the top of `styles.css` |
| `health.ts` | What counts as a weak point, as busy, as a trend |
| `places.ts`, `land.ts` | From latitude and longitude to a place on the map; where there is land |
| `api.ts` | What the coordinator sends |
| `useMonitor.ts` | Asking again and again |
| `Chart.tsx`, `useWidth.ts`, `scale.ts` | Line charts |
| `Tables.tsx`, `icons.tsx`, `format.ts` | Tables, events, symbols and numbers |
| `Desk.tsx`, `Confirm.tsx` | The part for operators, and a button that asks once more |

`npm run dev` shows changes at once, with data from a coordinator on port 7080, or wherever `WICKFALL_MONITOR` says.

## Changing it

- **A new number from match servers:** add it in `MatchServer::load`, to `NodeReport`, in `onHeartbeat` and in
  `status`; then in `api.ts`. For a chart, also in `ServerSample` and `history`.
- **Alarms by mail or chat:** with Prometheus, or let a small program ask for `/api/status` every minute and send on what
  is in `problems`.
- **Another button:** see [Moderation](moderation.md#changing-it).
