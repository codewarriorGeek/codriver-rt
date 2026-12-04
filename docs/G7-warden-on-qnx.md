# G7: warden, crash and restart on QNX

Date: 2026-12-04. Result: **a crashed service is back without the driver
losing the safety path.** During the money-shot drive, guardian was crashed
(SIGSEGV) at t = 20 s: warden restarted it 1 ms later and it was watching
again **48 ms** after the crash. The collision warning at t = 35.7 s fired as
usual, with the first alert audio **137 µs** after the vehicle frame.
brain was then crashed mid-answer: it was back **12.9 s** later (most of
that is reloading the language model) and the driver heard "Assistant
restarted."

## How it works

- **warden** (`src/warden/warden.c`, SCHED_FIFO 20) starts the services
  listed in `data/warden.conf` in order, each only after the one before
  prints its ready marker in its log (`/tmp/<name>.log`).
- **Death pulses:** warden asks the QNX process manager for a pulse whenever
  a process dies (`procmgr_event_notify_add` with
  `PROCMGR_EVENT_PROCESS_DEATH`, the event registered with
  `MsgRegisterEvent` against the process manager). It wakes at once, reaps
  the child with `waitpid`, and restarts it.
- **Time to recovery** is measured from the death to the ready marker of
  the new instance.
- **Back-off:** a service that dies 5 times within a minute is restarted
  only every 5 s after that.
- After brain comes back, warden asks cabaudio to play "Assistant
  restarted."
- The microkernel design is what makes this safe: each service is its own
  process with its own memory, so a crash in brain cannot corrupt guardian
  or cabaudio, and the safety path keeps running while brain reloads.

## Results on QNX (QEMU/KVM, 4 vCPU, all seven services running)

Log: `docs/evidence/G7-warden/fault_money_shot_qnx.log`.

| Event (drive time) | Result |
|---|---|
| Stack start under warden | vbusd, cabaudio, guardian, hosd ready in about 50 ms each; ttsd 1.8 s; brain 14.8 s; voiced 6.1 s |
| t = 20 s: `slay -s SIGSEGV guardian` | death pulse, restart after 1 ms, guardian ready **48 ms** after the crash |
| t = 30 s: "What is my fuel range?" | answer playing |
| t = 33.2 s: `slay -s SIGSEGV brain` | restart after 1 ms; the answer already handed to ttsd kept playing |
| t = 35.7 s: lead vehicle braking | FCW by the restarted guardian, alert audio 137 µs after the frame, assistant cut |
| brain back | **12.9 s** after the crash; "Assistant restarted." played |

Limit: an answer that is interrupted and then lost with a crashed brain is
not repeated after the restart.

## Run it

```
make BUILD=build-qnx warden CC="qcc -Vgcc_ntox86_64"
tools/qnx/stack_up.sh                       # starts everything under warden
# on QNX, during a drive:
slay -s SIGSEGV guardian                    # or brain, ttsd, ...
cat /tmp/warden.log
```
