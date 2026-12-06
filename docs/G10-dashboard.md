# G10: the cab display

Date: 2026-12-05. A live view of what CoDriver RT is doing on QNX, for the
demo video and for anyone reproducing it. It is read-only: nothing on the
display can affect the cab.

```
QNX: telemetryd (priority 12) --UDP JSON--> host: tools/dashboard/server.py --SSE--> browser
       reads /dev/vehicle, /dev/hos, cabaudio status every 200 ms
       follows the services' event logs (questions, answers, alerts, crashes)
```

- **telemetryd** (`src/telemetry/telemetryd.c`) only reads: devctl to vbusd,
  hosd and cabaudio, and the JSON event lines warden collects in
  `/tmp/<service>.log`. It runs below everything on the safety path.
- **server.py** relays to the page with server-sent events; standard library
  only, listening on localhost.
- **The page** (`tools/dashboard/index.html`) shows speed and the lead
  vehicle, the hours-of-service clocks with the duty log's hash-chain check,
  fuel, the conversation (each answer marked "AI phrased, fact-checked" or
  "template"), the safety alerts with their latency, a live latency
  histogram, and warden's crash and restart events.

![Cab display during the collision warning](evidence/G10-dashboard/cab_display_collision_warning.png)

## Run it

```
python3 tools/dashboard/server.py           # then open http://127.0.0.1:8088
tools/qnx/stack_up.sh                       # telemetryd is the last service in data/warden.conf
```
