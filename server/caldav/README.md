# CalDAV server (Radicale)

Stores the editable data of the InkPad planner: task lists (VTODO) and a calendar
for events created on the device. The Proton calendar itself is not stored here;
the device reads it from the Proton share link.

## Setup

Requirements: Docker with Compose, and an HTTPS reverse proxy (Caddy, nginx,
Traefik) with a valid certificate. The device trusts the usual public roots, so
Let's Encrypt works.

1. Copy this folder to the server.
2. Create the user file (bcrypt):
   ```sh
   mkdir -p data
   htpasswd -B -c config/users niklas
   ```
   No local `htpasswd`? The Radicale image contains it:
   `docker run --rm -it --entrypoint htpasswd ghcr.io/kozea/radicale:3.9 -nB niklas >> config/users`.
3. The container runs as UID 1000: `sudo chown -R 1000:1000 data`.
4. Start: `docker compose up -d`.
5. Point the reverse proxy at `127.0.0.1:5232`, e.g. Caddy:
   ```
   caldav.example.org {
       reverse_proxy 127.0.0.1:5232
   }
   ```
6. Open `https://caldav.example.org/` and log in. In the web UI create:
   - a task list named `Tasks` (type: tasks), more lists as needed,
   - a calendar named `InkPad` (type: calendar) for events created on the device.

## Check from a shell

```sh
curl -u niklas -X PROPFIND -H 'Depth: 1' https://caldav.example.org/niklas/
```
The answer lists the collections created above.

## Other clients

- Android: DAVx5 plus Tasks.org (or jtx Board) for tasks.
- Proton Calendar: to show device-created events in Proton, Radicale must offer the
  `InkPad` calendar as a URL Proton can fetch without a login. Radicale has no
  public-link feature in this configuration; this is planned for a later phase.

## Backup

All data are plain `.ics` files under `data/collections`. Back up that folder.
