# Data Flow

Thread names on the left: `io-k` an I/O loop, `lobby` the lobby strand (runs on a `worker-N` pool
thread), `battle-w` the battle worker hosting the room, `db-i` a MySQL thread, `sched` the scheduler,
`pool` any general worker thread. Sections 1 to 14 describe one process (`node_role = all`, or the
lobby's direct clients); sections 15 to 20 show the same flows through gateway and battle nodes.

## 1. Connection setup

```
client            acceptor                 io-k                         GameSession
  |--SYN/ACK------>| accept()                 |                               |
  |                | setNonBlocking,NoDelay   |                               |
  |                | handlerFactory() ------------------------------> new GameSession(lobby)
  |                | loop->adopt(fd,tls,h) -->| post: SSL_new, SSL_set_fd     |
  |                |                          | Connection::start(): poller.add(fd, PollIn)
  |<--TLS hello--->|                          | doHandshake() per event; WANT_WRITE -> hsWantWrite_
  |                |                          | done: tlsHandshakesOk++ ----->| onConnected(conn)
```

Plain-TCP listeners (dashboard) skip the handshake. A handshake that does not finish in
`handshake_timeout_sec` is closed by the one-second sweep.

## 2. Frames in, Ping

```
io-k: Connection::doRead -> inBuf_ -> GameSession::onData -> FrameParser::consume
      C2S_Ping{clientTimeMs, lastRttMs?}: rttMs_ = lastRttMs (if non-zero); Pong{clientTimeMs, serverTimeMs} sent at once
      other frames: handleFrame -> lobby or room strand (section "Message routing" in architecture.md)
```

## 3. Login (asynchronous)

```
io-k                 lobby (LoginManager)                 db-i / inline              pool
LoginReq --post----> login(s, req)
                     reject: stopping, already bound or
                       login in flight on this connection (InvalidState),
                       bad name/password (InvalidParameter), version != 1 (VersionMismatch)
                     inFlight_.insert(connId)
                     repo.findByName(user, lobbyStrand, cb) ----> SELECT ... WHERE username=?
                     cb(ok, rec) <------------------------------- posted to the lobby strand
                       !ok  -> InternalError
                       rec  -> verifyAndFinish: pool.submit(hash) ------------------------> hashPassword(pw, salt)
                                 strand.post(match?) <--------------------------------------+
                                   mismatch -> InvalidCredentials
                                   match    -> finishLogin
                       none -> auto_register off -> AccountNotFound
                               on  -> registerAndFinish: pool.submit(salt+hash) ---------> hashPassword
                                 strand.post -> repo.create(rec, lobbyStrand, cb) -> INSERT accounts
                                   created          -> finishLogin
                                   duplicate (1062) -> findByName again -> verifyAndFinish
finishLogin(s, acc):
  s closed or already bound -> return (dropped while hashing / concurrent request)
  Player found or created; kickOtherSession (Kick(DuplicateLogin) to a live older connection)
  bindSession: p.session=s, s.bind(id,name), s.setRoom(p.room), countedDcInBattle cleared
  new token; repo.touchLogin(id, now)        (UPDATE accounts SET last_login_ms)
  Offline -> Lobby ; stale Matching -> Lobby
  LoginRes(Ok, id, token, state, roomId, wins, losses) ; loginsOk++
  lobby.onPlayerBound -> coordinator.attach (section 9) when the player has a room
  s closed meanwhile? -> sessionClosed(s) (the socket may have died before bind())
```

## 4. Matchmaking and room creation

```
io-k           lobby                                         battle-w (room strand)
MatchReq ----> doMatch: state Lobby, size in {2,4,8}
               matchmaker.enqueue(id, size, now); state Matching
               MatchRes(Ok, size, Matching)
               runMatchmaking()  (also every 500 ms from sched)
                 groups = matchmaker.run(now, stillWaiting)
                   full groups per size; with match_bot_fill_sec: one bot-filled group per size
                 coordinator.createRoom(size, players, bots):
                   worker = workers.leastLoaded(); worker.addRoom()
                   room = Room(id, size, lobby, worker, sched, settings, worker.index)
                   players: state InRoom, p.room/roomId/slot, session.setRoom(room)
                     post addMember(slot, id, name, false, session) ------------------> members_, battle_.addHero
                   bots: post addMember(slot, botId, "Bot-N", true, null) ------------> same
                   post start() ------------------------------------------------------> start():
                                                                                          RoomEnter to connected humans
                                                                                          ready_timeout_sec == 0 or all ready -> beginCountdown
                                                                                          else readyDeadline = now + ready_timeout_sec
                                                                                          scheduleRepeat(tick_ms) -> tick()
```

Slot order = queue order; team = slot % 2; humans take the lowest slots, bots the rest.

## 5. Ready-up and countdown

```
io-k            lobby                       battle-w
ReadyReq -----> doReady -> coordinator.ready(p) -> post memberReady(id)
                                                   m.ready = true
                                                   RoomReady{roomId, slot, 1, readyCount, needed=size} to all
                                                   all humans (not left) ready -> beginCountdown(now)
sched tick ->                                      tick() while Waiting:
                                                     all humans left -> finish(Abandoned)
                                                     countdown not started and (all ready or now >= readyDeadline) -> beginCountdown
                                                     countdown started and now >= startAt -> Running:
                                                        battle_.start(); battlesStarted++
                                                        lobby.onRoomRunning(id) --> coordinator: InRoom -> InBattle
                                                        first BattleSnapshot broadcast
                                                     nobody connected for room_idle_close_sec -> finish(Abandoned)
beginCountdown(now): startAt = now + battle_countdown_sec; BattleStart{startInMs, map, limits, tickMs, seed} to connected humans
```

`readyCount` counts bots as ready. A disconnected human who never presses Ready delays the room
until `ready_timeout_sec`, not forever.

## 6. Battle tick

```
sched: every tick_ms -> room->strand->post(tick)          (strand runs on battle-w)
battle-w: tick() while Running
  accumulator += now - lastTick
  while accumulator >= tick_ms && steps < 5 && !finished:
      every 5th sim tick: runBotAi(slot) for bots
      battle_.step()               creep waves, cooldowns, respawns, orders (incl. pendingSkill), damage, prune, time limit
      events -> BattleEvent frames appended to `out`
  accumulator > 5 ticks -> reset (never spiral)
  finished -> broadcast(out); finish(reason)   (section 10)
  stepsSinceSnapshot >= snapshot_every_ticks -> append BattleSnapshot
  broadcast(out): ONE Connection::send per connected human (events + snapshot coalesced)
  nobody connected for room_idle_close_sec, or all humans left -> finish(Abandoned)
  stats: ticksTotal, tickTimeUsTotal, tickTimeUsMax; summary refreshed every 10 ticks
```

## 7. Battle input

```
io-k: BattleInput  accountId == 0 or no room -> dropped silently
      room->strand->post(handleInput(id, msg))
battle-w: handleInput: member present, not left, connected, phase Running; 20 per rolling second
          battle_.applyInput(slot, msg)
            Move: clamp, NaN rejected, clears pendingSkill
            Attack: alive enemy -> chase and auto-attack
            Skill: cooldown ready; target in range -> cast now
                   target out of range -> order Attack + pendingSkill (cast as soon as within skillRange)
                   ground point -> splash on the closest enemy within 3 units
            Stop: clear orders
```

Effect is visible after the next `step()` (events immediately, positions in the next snapshot).

## 8. Disconnect

```
io-k: Connection::doClose(reason) -> GameSession::onClosed -> bound? lobby.onSessionClosed(self)
lobby: LoginManager::sessionClosed
  p.session != s -> ignore (newer connection took over)
  p.session=null; connected=false; disconnectedAtMs=now
  lobby.onPlayerDisconnected:
     Matching -> matchmaker.remove; state Lobby
     in room  -> coordinator.detach: post memberDisconnected(id); markDisconnectedInBattle(p, true)
battle-w: memberDisconnected: connected=false; battle_.setDisconnected(slot,true); RoomPlayerStatus(slot,0) to others
```

The seat and hero are kept for the whole battle. The `Player` (and token) survives
`reconnect_grace_sec` after a lobby disconnect, or until battle end plus the grace period.

## 9. Reconnect

```
io-j: ReconnectReq(accountId, token)                 io-j: LoginReq (token lost) -> section 3
lobby: LoginManager::reconnect
  stopping -> InternalError ; bound or in flight -> InvalidState
  no Player / Offline -> TokenExpired ; token mismatch -> InvalidToken
  kickOtherSession; bindSession; reconnects++
  ReconnectRes(Ok, state, roomId) ; reconnectsOk++
  lobby.onPlayerBound -> coordinator.attach(p, s): s.setRoom(room); post memberReconnected(id, s)
  s closed meanwhile -> sessionClosed(s)
battle-w: memberReconnected (ignored if left or finished)
  connected=true; session=s; setDisconnected(slot,false); lastHumanSeen=now
  RoomEnter (phase, every member's connected/ready flags)
  BattleStart only if the countdown has begun (startInMs = remaining or 0)
  BattleSnapshot only if Running
  RoomPlayerStatus(slot,1) to the others
```

A player who reconnects during ready-up and had not pressed Ready must send `ReadyReq` again.

## 10. Battle end

```
battle-w: finish(reason)        BaseDestroyed | TimeLimit | Abandoned | ServerStop
  phase Finished; cancel tick timer; forceEnd(reason) if the sim did not end itself
  BattleEnd{roomId, winner, reason, durationSec, per member: slot, team, accountId, kills, deaths, won, level}
  BattleRecord{roomId, size, winner, reason, duration, startedMs, endedMs, participants incl. bots}
  broadcast(BattleEnd); lobby.onRoomFinished(id, end, rec)
lobby: BattleCoordinator::onRoomFinished
  per human: BattleStatsDelta{counted = winner != draw, won, kills, deaths}; cached wins/losses
             p.room=null; session.setRoom(null); markDisconnectedInBattle(false); state Lobby
             disconnected -> disconnectedAtMs = now (grace starts)
  repo.applyBattleResult(deltas)      UPDATE accounts SET battles+1, wins/losses, kills, deaths   (file: totals)
  repo.recordBattle(rec)              INSERT battles + battle_players                               (file: no-op)
  worker.removeRoom(); rooms_.erase; roomsActive--, battlesFinished++
```

## 11. Leave room, logout, grace expiry

```
LeaveRoom: lobby doLeaveRoom -> not in room: RoomLeft(roomId=0, InvalidState)
           coordinator.leave: post memberLeft (hero flagged, RoomPlayerStatus(slot,0); all humans gone -> finish(Abandoned))
                              remote room: RoomMemberLeft to the battle node, RouteSet cleared
           forgetMembership; state Lobby; registry upsert; RoomLeft(roomId, Ok) -- frames of that room still in flight may follow and are ignored by the client
LogoutReq: LoginManager::logout -> lobby.onPlayerLogout (matchmaker.remove; coordinator.leave if in room)
           s.unbind(); removePlayer (Offline, erased, token gone); s.close("logout"); no reply frame
sched 5 s: LoginManager::sweepGrace: !connected && !room && now - disconnectedAtMs > reconnect_grace_sec -> removePlayer
```

## 12. Storage calls

```
lobby strand -------- findByName / create (with reply executor + callback) ----> db-i: SELECT / INSERT
             -------- touchLogin / applyBattleResult / recordBattle (no reply) -> db-i: UPDATE / INSERT
db-i: pops a job; connects if needed (connect failure: error counted, 1 s pause, job runs against a
      disconnected handle and fails); mysql_real_query; on 2006/2013 reconnect and retry once;
      dbQueries/dbTimeUsTotal/dbReconnects/dbErrors updated; reply via lobbyStrand.submit(cb)
file backend: same calls run inline on the lobby strand; callbacks still posted; saveIfDirty every account_save_interval_sec
```

## 13. Dashboard request

```
browser -> acceptor (dashboard_port, plain) -> io-k adopt -> HttpHandler (idle 10 s)
io-k: GET /api/stats -> Dashboard::statsJson: Stats atomics, pool counters, per-loop connections,
                        battleWorkers (cached), lobby JSON (cached: queues, RTT avg/max, db, dbPending, dbErrors, loginsInFlight)
      GET /api/rooms, /api/players -> cached strings refreshed every second on the lobby strand
      response + Connection: close
```

## 14. Shutdown

```
main: SIGINT/SIGTERM or Ctrl-C -> GameServer::stop -> teardown
  Acceptor::stop
  GatewayService / BattleNodeService / LobbyClusterService stop (timers)
  Lobby::shutdownAll(preserveRemote = role == lobby) (<= 5 s):
     role all  : local rooms terminate(ServerStop) -> BattleEnd, remote rooms RoomTerminate; kickAll(ServerShutdown); file save
     role lobby: local rooms only; remote rooms and gateway sessions are kept for the next incarnation (section 19); direct clients kicked
  sleep 300 ms ; MeshNode::stop (links closed; peers apply their grace rules)
  IoLoop closeAll, 100 ms, stop + join
  Scheduler::stop ; BattleWorkerPool::stop (drain) ; ThreadPool::stop (drain) ; Lobby::stop
  AccountRepository::stop (MySQL threads finish queued jobs incl. registry upserts; file backend saves)
```

## 15. Client frame through a gateway

```
client            gateway-1 (io-k)                         lobby node (io-j -> lobby strand)
LoginReq -------> GatewayClientHandler::onData
                  Ping? answered here (Pong), lastRttMs -> ClientRtt every <= 10 s
                  BattleInput? -> section 16
                  else sendToLobby:
                    no lobby link -> LoginRes(InternalError) straight back, droppedNoLobby++
                    first frame of this socket -> ClientOpen{connId, peer}
                    ClientFrame{connId, msgId, body} ---------> MeshLink::onData -> onPeerMessage
                                                                 post gatewayMessage:
                                                                   sessionFor(gw, connId) -> RemoteSession (created on first use)
                                                                   dispatchClientFrame(lobby, session, LoginReq) -> LoginManager::login (section 3)
                  ClientFrame{connId, LoginRes} <------------- RemoteSession::send -> wrapClientFrame -> mesh.send(gw)
LoginRes <------- Connection::send
```

The lobby never sees TLS or socket errors for gateway clients; `ClientClose` from the gateway
(or the gateway link dropping) is what turns into `LoginManager::sessionClosed`.

## 16. Battle input through a gateway

```
client            gateway-1                      battle-2 (io -> service strand -> battle-w)
BattleInput ----> clientFrame: routeNode set by RouteSet (section 17)
                  ClientFrame{connId, 40, body} -> onPeerMessage: decode on the I/O thread
                                                  post clientFrame(owner=gateway-1, m):
                                                    members_[SessionKey{gateway-1, connId}] -> (roomId, accountId)
                                                    only C2S_BattleInput accepted; unknown member -> inputsDropped++
                                                    room->strand->post(handleInput(accountId, in))   (20/s limit, then Battle::applyInput)
                  no route (room on no node yet, or node down) -> droppedNoRoute++, frame dropped
snapshots / events: Room::broadcast -> RemoteSession::send -> ClientFrame to gateway-1 -> client socket
```

The lobby is not on the input path. A direct client of the lobby (`lobby_accepts_clients`) uses
`Lobby::forwardBattleFrame` instead: the lobby wraps the input and sends it to the battle node; the
battle node answers to the lobby, which delivers through `direct_`.

## 17. Room created on a battle node

```
lobby (BattleCoordinator::createRoom)                     battle-1 (service strand)                 gateways
node = remote->pickBattleNode()  (fewest rooms; "" -> local workers on role all, or 0 on role lobby)
RoomRef{id, size, node}; players: InRoom, roomId, slot, battleNode=node, registry upsert
RemoteMember{accountId, slot, name, ownerNode, connId} per human (+ bots)
remote->roomCreate(node, id, size, members) ---RoomCreate---> leastLoaded() worker; Room(host = service)
                                                             RemoteSession per human member keyed (owner, connId)
                                                             addMember x N; start(): RoomEnter via RemoteSession
                                                               -> ClientFrame to each owner -------------------> client sockets
remote->routeSet(session, node, id) per human:
   gateway client ---RouteSet{connId, node, roomId}-----------------------------------------------------------> routeNode set
   direct client   -> session.setRemoteRoute(node, id); direct_[connId] = session
ReadyReq -> doReady -> remote->roomReady ---RoomReady---> room->memberReady -> RoomReady broadcast
                                                          countdown ends -> RoomHost::onRoomRunning -> RoomRunning ---> coordinator.onRoomRunning (InRoom -> InBattle)
```

Bots never have sessions; their `ownerNode` is empty.

## 18. Reconnect through another gateway

```
client            gateway-2                lobby                                              battle-1
drop on gateway-1: gateway-1 sends ClientClose{connId} to the lobby and to battle-1
                                           sessionClosed -> onPlayerDisconnected -> coordinator.detach:
                                             remote->roomMemberSession(node, roomId, aid, "", 0) ---> memberDisconnected (seat kept)
                                           markDisconnectedInBattle; registry upsert (connected=false)
ReconnectReq ---> ClientOpen + ClientFrame -> LoginManager::reconnect: token ok
                                           bindSession(new RemoteSession{gateway-2, connId2}); registry upsert
                                           ReconnectRes(Ok, InBattle, roomId) -> gateway-2 -> client
                                           onPlayerBound -> coordinator.attach:
                                             remote->roomMemberSession(node, roomId, aid, gateway-2, connId2) ---> new RemoteSession, memberReconnected:
                                                                                                                   RoomEnter, BattleStart (if countdown began), snapshot
                                             remote->routeSet(session, node, roomId) ---RouteSet---> gateway-2 routes inputs to battle-1
```

The same sequence runs when the client comes back through the *same* gateway with a new socket, or
to the lobby's direct port; only the `ownerNode`/`connId` pair differs.

## 19. Lobby restart (transparent to clients and battles)

```
old lobby (SIGINT)                          gateways                                     battle nodes
GameServer::teardown -> Lobby::shutdownAll(preserveRemote = true):
  stopping_ = true
  terminateAll(ServerStop, localOnly)       (no RoomTerminate leaves the lobby)
  kickAll(ServerShutdown, directOnly)       direct clients of :7779 only
  log "keeping N rooms on battle nodes and M gateway sessions for the next incarnation"
MeshNode::stop -> links close               onPeerDown(lobby): lobbyDownSinceMs            onPeerDown(lobby): lobbyDownSinceMs
  LobbyClusterService::peerDown: stopping() -> peer tables only, registry rows untouched
                                            clients kept; LoginReq/MatchReq -> InternalError  rooms keep ticking
                                            BattleInput -> battle node (routeNode kept)       snapshots -> gateway -> client
                                                                                             room finishes meanwhile -> RoomFinished queued (pendingResults_)
                                            grace 5 s not reached: nothing closed             grace 10 s not reached: nothing terminated
new lobby (same node_id, MySQL)
  Lobby::start -> registry.load(reconnect_grace_sec):
     SELECT ... FROM sessions WHERE lobby_node = node_id AND updated_ms >= now - grace
     restoreSessions -> LoginManager::restore per row:
        Player{accountId, name, token, restoredOwner = owner_node, restoredConnId = conn_id}, connected=false, grace restarts
        row InRoom/InBattle with room_id + battle_node -> keeps roomId/battleNode/state, coordinator.attachRestored (roomRestoredAtMs = now)
        other rows (incl. Matching) -> Lobby
     log "session registry: restored N sessions, K seated in rooms on battle nodes"
  dialers reconnect (every 2 s) -> onPeerUp(lobby)
                                                                                             announceRooms(): RoomAdopt{roomId, size, phase, createdWallMs, roster} per room
                                                                                                              RoomAdoptDone{rooms}; queued RoomFinished flushed
  coordinator.adoptRoom(node, room): RoomRef (remote), roomPlayers_, restored players linked (slot, InBattle/InRoom), registry upsert
  coordinator.nodeReported(node): restored seats in rooms the node did not list -> BattleEnd(ServerStop) if connected, Lobby
  onRoomFinished(unknown room): result recorded, players referencing it released with the real BattleEnd
                                            hadLobby_ -> resetAllClients: SessionReset("lobby restarted, resume your session") to every client
                                            openSent reset (next frame -> ClientOpen first)
client: ReconnectReq(accountId, token) on the SAME socket -> ClientOpen + ClientFrame -> LoginManager::reconnect: token ok
  bindSession; ReconnectRes(Ok, InBattle, roomId) ; reconnectsOk++
  onPlayerBound -> coordinator.attach:
     same gateway + connId as the registry row -> NO RoomMemberSession (the battle node still holds the session: no RoomEnter replay)
     different connection                     -> RoomMemberSession -> memberReconnected -> RoomEnter, BattleStart, snapshot (section 18)
     remote->routeSet(session, node, roomId) ---RouteSet---> gateway refreshes routeNode
  restoredOwner/restoredConnId cleared
```

Measured on the development cluster (MySQL, lobby + 2 battle nodes + 2 gateways, 200 bots in 50
rooms of 4, `tools/run_cluster.sh restart lobby`): lobby down 2.4 s, 50 rooms adopted (25 per battle
node), 200 `SessionReset`, 200 resumes ok, 0 kicks, 0 client disconnects, 0 rooms terminated; the 50
battles ended normally and were recorded. If the lobby stays down longer than the graces the old
rules apply: gateways kick with "lobby unavailable" after 5 s, battle nodes terminate their rooms
after 10 s; their queued results still reach the next lobby. With `db_type=file` the registry is
memory-only: no sessions are restored, clients fall back to `LoginReq` when `ReconnectReq` returns
`TokenExpired`, and the adopted rooms have no players linked to them.

## 20. Battle node loss

```
battle-1 crashes            lobby (LobbyClusterService::peerDown -> coordinator.onBattleNodeDown)         gateways
                            battles_.erase; for every RoomRef on battle-1:
                              BattleEnd{roomId, winner = 255 (draw), reason = ServerStop, players}
                                 -> connected members (RemoteSession / GameSession)
                              onRoomFinished(roomId, end, {}, recordStats = false):
                                 players -> Lobby, room pointers and routes cleared, registry upsert
                                 no applyBattleResult / recordBattle
                            pushNodeList (battle-1 removed) ------------------------------------------------> undial battle-1
                                                                                                             onPeerDown(battle-1): routes cleared
                                                                                                             stray inputs -> droppedNoRoute
players MatchReq again -> rooms placed on the remaining battle nodes
battle-1 returns: dials the lobby -> peerUp -> NodeList -> gateways dial it -> eligible for new rooms
```
