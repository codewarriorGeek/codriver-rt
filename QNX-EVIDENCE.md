# QNX evidence

Where each QNX 8.0 feature is used in CoDriver RT, and the file that shows it
working on the target. Paths are in this repository; line numbers drift, so
search for the function named. Video timestamps are added with the video.

## Platform

| What | Where | Evidence |
|---|---|---|
| QNX SDP 8.0, `qcc` / `q++` (`-Vgcc_ntox86_64`) | `Makefile` (`make BUILD=build-qnx ...`) | every `docs/G*` "Run it" section |
| QEMU/KVM image from `mkqnximage` (4 vCPU, 6 GB, 8 GB /data) | `tools/qnx/secure_rebuild.sh` (options), `tools/qnx/provision.sh` | `docs/G0-llm-on-qnx.md` |
| Ports to QNX 8.0: llama.cpp, whisper.cpp, Phonon (Rust, `x86_64-pc-qnx`, `-Zbuild-std`) | `ports/llama.cpp/`, `ports/whisper.cpp/`, `ports/phonon/` | `docs/G0`, `docs/G1`, `docs/G5`, `ports/phonon/README.md` |

## Microkernel services and IPC

| QNX feature | Where (file, function) | Evidence |
|---|---|---|
| Resource managers (`resmgr_attach`, `iofunc_*`, `devctl`, `read`, `write`) | `src/vbus/vbusd.c` (`/dev/vehicle`), `src/cabaudio/cabaudio.c` (`/dev/cabaudio`), `src/ttsd/ttsd.c` (`/dev/tts`), `src/hos/hosd.c` (`/dev/hos`) | `docs/evidence/G4-safety/money_shot_qnx.log` (`cat /dev/vehicle`, `cabctl status`) |
| Message passing with priority inheritance | guardian's `devctl` to vbusd and cabaudio (`src/guardian/guardian.c`, `main`) | `docs/evidence/G4-safety/pidin_priorities.txt`: server threads at guardian's 50 |
| Pulses and registered events (`MsgRegisterEvent`, `MsgDeliverEvent`) | vbusd `rx_thread` delivers; guardian `main` registers | `docs/G4-safety-path-on-qnx.md` |
| Timers that deliver pulses (`timer_create` + `SIGEV_PULSE`) | guardian 10 ms watchdog; cabaudio `playback` 20 ms clock; warden 50 ms | `docs/G4`, `docs/G7` |
| `MsgSendPulse` to preempt playback | cabaudio `kick` | `docs/evidence/G4-safety/preempt_test.txt` (alert 75 µs after the request) |
| Named channels (`name_attach`, `name_open`, `MsgSend`, `ConnectServerInfo`) | `codriver/brain` (brain `receiver`, voiced `Out::emit`, `ask`), `codriver/guardian` (guardian `query_server`, brain `Services::workload`) | `docs/G6-brain-on-qnx.md`, `docs/G8-secpol-on-qnx.md` |
| Process isolation (one process per service) | all of `src/` | `docs/evidence/G7-warden/fault_money_shot_qnx.log`: brain crashes, the safety path keeps running |

## Scheduling

| QNX feature | Where | Evidence |
|---|---|---|
| SCHED_FIFO priorities: guardian 50, cabaudio 45, vbusd 40, hosd 30 | `set_fifo` in each service; `src/ipc/codriver_ipc.h` (`PRIO_*`) | `docs/evidence/G9-latency/summary.md` |
| SCHED_SPORADIC budgets: voiced 15/5, ttsd 12/4, brain 10/3, 60 ms per 100 ms; worker threads inherit | `set_sporadic` in `src/voiced/voiced.cpp`, `src/ttsd/ttsd.c`, `src/brain/brain.cpp` | `docs/evidence/G3-voiced/sporadic_threads.txt`; G9: the model drops below the hogs, the alert path does not |
| The design versus one shared priority | `cd_flat` / `cd_prio` in `src/ipc/codriver_ipc.h` (harness only) | `docs/evidence/G9-latency/`: median 19 ms and 30 missed hazards at one priority, 64 to 198 µs with the design |
| `mlockall`: no page faults on the alert path | guardian `main`, cabaudio `main` | `docs/G4-safety-path-on-qnx.md` |

## Fault containment

| QNX feature | Where | Evidence |
|---|---|---|
| Death pulses (`procmgr_event_notify_add`, `PROCMGR_EVENT_PROCESS_DEATH`) | `src/warden/warden.c` (`main`, `reap`) | `docs/evidence/G7-warden/fault_money_shot_qnx.log`: guardian back in 48 ms, brain in 12.9 s |
| `posix_spawn` with QNX extended flags (`posix_spawnattr_setxflags`, `POSIX_SPAWN_SETCRED`) | warden `start` | brain runs as user 1001 under the policy (`docs/G8`) |

## Security policy (secpol)

| QNX feature | Where | Evidence |
|---|---|---|
| Learning a policy with `secpolgenerate` on a develop image | `secpol/generated.pol` | `docs/G8-secpol-on-qnx.md` |
| Hand edits, shown in the open | `secpol/make_policy.py` → `secpol/codriver.pol` | the edit list printed by the script |
| A type per service (`secpol_posix_spawnattr_settypeid`, derived types) | warden `start` | `docs/G8` |
| Channel-connect rules: brain may reach five services only | `allow user_root_t__brain self:ability` in `secpol/codriver.pol` | `docs/evidence/G8-secpol/probe_results.txt`: network refused 100 of 100 |
| Custom permission (`secpol_get_permission`, `secpol_check_permission`) | vbusd `VBUS_DCMD_SEND_CAN` ("vehicle send", granted to no type) | CAN send refused 100 of 100 |
| `nonroot` abilities, privilege-gain checks in `secpolcompile` | `secpol/make_policy.py` edits 1 to 4 | `docs/G8`, "The hand edits" |
| Enforced (secure) image | `tools/qnx/secure_rebuild.sh` | `docs/evidence/G8-secpol/voice_loop_and_crash_under_policy.log`: normal operation under the policy |
