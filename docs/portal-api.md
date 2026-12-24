# Portal HTTP API

JSON over HTTP/1.1 on `portal_port`. Times are Unix milliseconds, days are `YYYY-MM-DD`, ids are integers.

**Sign-in.** Browsers: `POST /api/auth/login` sets the cookie `arena_session`. Game clients: the token from
[`PortalInfo`](protocol.md) as `Authorization: Bearer <token>`.

**Changing requests** (`POST`, `PUT`, `DELETE`) with a cookie need the header `X-Arena-Portal: 1`.

**Errors** have a status and `{"error": "text for the user"}`: 400 invalid input, 401 not signed in, 403 not
allowed, 404, 409 conflict, 413 too large, 415 no image, 429 too many attempts, 503 storage unavailable.

**Lists** take `?page=1&limit=20` (at most 100) and return `{"items": [...], "total": n}`.

## Everybody

| Request | Body | Result |
|---|---|---|
| `GET /api/config` | | `allowRegister, maxUploadMb, maxImageMb` |
| `POST /api/auth/login` | `username, password` | `username, admin, rewards[]`, cookie |
| `POST /api/auth/register` | `username, password`, optional `nickname, email, birthday` | like login |
| `POST /api/auth/logout` | | |

## Players

| Request | Body / query | Result |
|---|---|---|
| `GET /api/home` | | `imageAds[], textAds[], news[]`: the start sequence in one request |
| `GET /api/me` | | `account, rewardsByKind, offer, newRewards[]`; counts the day (see [rewards](portal.md#rewards)) |
| `PUT /api/me` | any of `nickname, email, birthday` | like `GET`; 409 when the birthday is already set |
| `POST /api/me/password` | `currentPassword, newPassword` | |
| `GET /api/me/rewards`, `/api/me/logins` | page | `kind, amount, balance, atMs, day` / `atMs, source, ip` |
| `GET /api/news`, `/api/news/{id}` | page | `id, title, body, image, pinned, publishMs` |
| `GET /api/files` | | shared files: `id, name, size, createdMs, url` |
| `GET /api/files/{id}` | | an image, or a shared file as download |
| `GET /api/app/releases` | | newest version per platform: `platform, version, notes, mandatory, fileName, size, sha256, url` |
| `GET /api/app/update` | `platform=windows&version=1.2.0` | `updateAvailable`, `release`; `mandatory` when any newer version is required |
| `GET /api/app/releases/{id}/download` | `Range` allowed | the package |
| `GET /api/feedback` | page | own messages with `status` and `reply` |
| `POST /api/feedback` | `category, title, message` | 10 per hour |

`kind`: `random_login`, `birthday`, `winner`, `streak`. `platform`: `windows`, `android`, `linux`, `macos`,
`ios`. `category`: `bug`, `suggestion`, `account`, `other`. Versions are numbers separated by dots and
compared number by number (`1.10` is newer than `1.9`).

## Administrators

| Request | Body / query | |
|---|---|---|
| `GET /api/admin/stats` | `days=30` (1 to 366) | `daily[]`, `leaders[]` (10), `totals` |
| `GET /api/admin/accounts` | `search, filter=banned\|admins`, page | |
| `POST /api/admin/accounts` | `username, password`, optional `nickname, email, birthday, admin` | |
| `GET`, `PUT /api/admin/accounts/{id}` | `nickname, email, birthday, admin, banned, banReason` | |
| `POST /api/admin/accounts/{id}/password` | `newPassword` | |
| `GET /api/admin/accounts/{id}/logins` | page | |
| `GET`, `POST /api/admin/ads`; `PUT`, `DELETE .../{id}` | `type` (`image`, `text`), `title, text, imageId, sortOrder, active, startMs, endMs` | |
| `GET`, `POST /api/admin/news`; `PUT`, `DELETE .../{id}` | `title, body, imageId, pinned, published, publishMs` | |
| `GET /api/admin/files` | `kind` | |
| `POST /api/admin/files` | `?kind=image\|file\|app&name=<file name>&shared=1`, body = the file itself | not multipart |
| `PUT`, `DELETE /api/admin/files/{id}` | `shared` | |
| `GET`, `POST /api/admin/releases`; `PUT`, `DELETE .../{id}` | `platform, version, notes, fileId, mandatory, published` | |
| `GET`, `PUT /api/admin/reward-settings` | `randomLoginEnabled, randomLoginMin, randomLoginMax, birthdayEnabled, birthdayAmount, winnerEnabled, winnerAmount, winnerBotsCount, streakEnabled, streakAmount, streakDays` | |
| `GET /api/admin/rewards` | `accountId, kind`, page | |
| `GET /api/admin/feedback`; `PUT .../{id}` | `status=open\|in_progress\|closed`, page; `status, reply` | |

```bash
# upload an app package and publish it
curl -c jar -H 'X-Arena-Portal: 1' -d '{"username":"admin","password":"..."}' https://host:8090/api/auth/login
curl -b jar -H 'X-Arena-Portal: 1' --data-binary @setup.exe 'https://host:8090/api/admin/files?kind=app&name=setup.exe'   # -> "id": 12
curl -b jar -H 'X-Arena-Portal: 1' -d '{"platform":"windows","version":"1.2.0","fileId":12,"notes":"..."}' https://host:8090/api/admin/releases
```
