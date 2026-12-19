# Photos: media service + SeaweedFS (offline)

```
 client ──(game TLS)──► game server: takePhoto → photo row 'uploading' + signed upload URL (5 min)
   │
   └──(HTTPS PUT image)──► virtualcity-media :9444 ──S3 API (SigV4)──► SeaweedFS (S3 gateway → filer → volume servers)
                            validate → decode → EXIF-rotate → re-encode JPEG (display ≤1280, thumb ≤320, NO metadata)
                            → status 'pending' (pre-moderation) or 'approved' (post-moderation)
 moderator ──► Monitor (moderation page) ──► game server admin API photoModerate ──► owner gets 'photoStatus'
 viewers  ──(HTTPS GET signed URL, 10 min)──► virtualcity-media ──► SeaweedFS
```

## Security properties
* Clients never get storage credentials; upload/download URLs are HMAC-signed (shared `signingKey`) and short-lived.
* The media service never stores or serves the uploaded file itself: images are decoded and **re-encoded**, which removes
  EXIF/GPS data and anything hidden in the file. Type is detected from the bytes; limits: 2 MiB, 8000 px per side, 24 MP
  (checked from the header before decoding → no decompression bombs).
* Images never travel over the game connection (no 3G head-of-line blocking of movement/chat).
* Others only see `approved` + exhibited photos. Deleted photos stop being served within 5 s; files of deleted, rejected and
  failed photos are purged after `retentionDays` (default 30). Every moderation action is in the audit log.

## Configuration
| File | Keys |
|------|------|
| `server/config/server.json` → `photos` | `mediaBaseUrl` (URL clients use to reach the media service), `signingKey`, `uploadTokenTtlSec`, `downloadUrlTtlSec`, `maxPhotosPerUser`, `uploadsPerHour`, `maxUploadBytes` |
| `server/config/media.json` | `signingKey` (same as game servers), `adminToken` (Monitor), `moderationMode` `pre`/`post`, `database` (same DB as the game servers), `storage` (`s3` or `filesystem`), limits, `workers`, `maxQueue`, `retentionDays`, `purgeIntervalSec` |

Secrets can come from environment variables instead of files: `VC_MEDIA_SIGNING_KEY`, `VC_MEDIA_ADMIN_TOKEN`,
`VC_S3_ACCESS_KEY`, `VC_S3_SECRET_KEY`, `VC_DB_PASSWORD`.

## SeaweedFS – offline installation
1. The server binary is already in the repository: `server/third_party/seaweedfs/seaweedfs-4.58-linux_amd64.tar.gz`
   (official release, MD5 + SHA-256 next to it). `sudo server/scripts/install-seaweedfs.sh` verifies it, installs
   `/usr/local/bin/weed`, creates the `seaweedfs` user, generates S3 credentials (step 2) and installs
   `server/deploy/seaweedfs.service` (single machine, step 3): `sudo systemctl enable --now seaweedfs`.
   Newer versions: download from `https://github.com/seaweedfs/seaweedfs/releases` on a connected machine and verify the `.md5`.
2. S3 credentials file (`/etc/seaweedfs/s3.json`):
   ```json
   { "identities": [ { "name": "virtualcity-media",
       "credentials": [ { "accessKey": "<random>", "secretKey": "<random 40 chars>" } ],
       "actions": ["Read", "Write", "List", "Tagging"] } ] }
   ```
3. Development / single machine:
   `weed server -dir=/data/seaweed -s3 -s3.config=/etc/seaweedfs/s3.json` (S3 on port 8333)
4. Production (example, 3 hosts with local disks):
   * 3 masters: `weed master -mdir=/data/master -peers=h1:9333,h2:9333,h3:9333 -defaultReplication=010`
     (`010` = one extra copy on a different rack; use `001` for a different server in the same rack)
   * volume server on every storage host: `weed volume -dir=/data/vol1,/data/vol2 -mserver=h1:9333,h2:9333,h3:9333 -rack=rackN`
   * 2+ filers with a shared metadata store (e.g. the MySQL cluster, `filer.toml` → `[mysql2]`) and the S3 gateway:
     `weed filer -master=... -s3 -s3.config=/etc/seaweedfs/s3.json`
   * point `media.json → storage.endpoint` at the S3 gateway (or a load balancer in front of several); use TLS
     (`https://` + `caFile`) when traffic leaves the host.
   * run as systemd services; monitor with the master UI (`:9333`) and `weed shell` → `volume.list`, `volume.fix.replication`.
5. Size: ~300 KB per photo (display + thumbnail); 10 M photos ≈ 3 TB × replication.

## Running the media service
```bash
server/out/build/linux-release/virtualcity-media --config server/config/media.json
curl --cacert server/certs/ca.crt https://localhost:9444/v1/health
```
systemd unit: `server/deploy/virtualcity-media.service`. Several media instances can run behind a load balancer (stateless;
all state is in the database and SeaweedFS). Without SeaweedFS set `storage.type` to `filesystem` (local disk or NAS mount).
