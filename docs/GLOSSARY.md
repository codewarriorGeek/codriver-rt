# Glossary

Plain-language meanings of the QNX, trucking and tooling terms used in this
repository. Written for readers who know software but not QNX or trucks.

## QNX

| Term | Meaning |
|---|---|
| **QNX** | A real-time operating system used in cars, medical devices and industrial machines. It is built so that the most important task always gets the CPU when it needs it. CoDriver RT runs on QNX 8.0. |
| **SDP** | QNX Software Development Platform: the toolkit installed on a development PC to build programs for QNX. |
| **qcc / q++** | The QNX C and C++ compilers (wrappers around GCC). `qcc -Vgcc_ntox86_64` builds for 64-bit x86 QNX. |
| **Microkernel** | QNX keeps the kernel tiny. Drivers, file systems and services run as ordinary separate programs, so one crashing does not take down the others, and it can be restarted. |
| **Message passing** (`MsgSend`, `MsgReceive`, `MsgReply`) | How QNX programs talk to each other: the client sends a message and waits; the server receives it, does the work and replies. Almost everything in QNX, including file access, is built on this. |
| **Priority inheritance** | When a high-priority program sends a message to a lower-priority server, the server thread temporarily runs at the sender's priority. An urgent request is never stuck behind less important work. `pidin` shows vbusd and cabaudio serving guardian at priority 50. |
| **Resource manager** | A program that appears as a path in the file system, such as `/dev/vehicle`. Other programs use normal file calls (`open`, `read`, `write`) on it, and QNX turns those calls into messages to the resource manager. |
| **devctl** | "Device control": a command sent to a resource manager through an open file, for example "give me the vehicle state" or "play the collision alert". |
| **Pulse** | A tiny one-way QNX notification (a few bytes, no reply). vbusd pulses guardian after every vehicle frame. |
| **`MsgDeliverEvent` / `MsgRegisterEvent`** | How a server notifies a client (for example with a pulse). In QNX 8 the client must first register the event with the kernel, so a different server cannot send it fake notifications. |
| **Timer pulse** | A pulse sent by a kernel timer at a fixed interval (`timer_create` with `SIGEV_PULSE`): every 10 ms for guardian, every 20 ms for the speaker. |
| **Channel / connection** | The endpoints of QNX message passing: a server creates a channel, a client attaches a connection to it. |
| **SCHED_FIFO** | Strict priority scheduling: the highest-priority ready thread runs until it finishes or waits. guardian 50, cabaudio 45, vbusd 40. |
| **SCHED_SPORADIC** | Priority with a CPU budget: voiced may use 60 ms of CPU in every 100 ms at priority 15, then drops to priority 5 until the budget refills, so speech recognition can never hog the CPU. |
| **`mlockall`** | Keeps all of a program's memory in RAM, so nothing on the alert path waits for memory to be loaded. |
| **secpol** | QNX security policy: rules that say what each program may do (open which paths, use the network, change priorities). CoDriver RT will use it to keep the AI away from the vehicle bus and the network. |
| **Security type** | secpol's label for a process (for example `user_root_t__brain`). Rules are written per type, and the kernel checks them. warden launches each service as its own type. |
| **Ability** | A privileged operation in QNX (map executable memory, create a public channel, start a program, set a user ID...). Under a security policy a process has only the abilities its type is granted, even as root. |
| **`nonroot`** | In a policy, marks abilities a type keeps when it runs as an ordinary (non-root) user. brain runs as user 1001 with only these. |
| **Channel connect rule** | Which types a process may open a connection to. brain may connect to vbusd, cabaudio, guardian, hosd and ttsd, and to nothing else, not even the network stack. |
| **Custom permission** | A permission a resource manager defines and checks itself (`secpol_check_permission`); vbusd's "vehicle send" decides who may put a frame on the bus. |
| **`secpolgenerate`** | QNX's policy generator: on a development image it watches what every process does and writes a policy that allows exactly that. |
| **Develop / secure image** | A develop image runs secpolgenerate to learn; a secure image enforces a compiled policy (`secpolcompile`, loaded at boot by `secpolpush`). |
| **Privilege-gain check** | secpolcompile refuses a policy in which a type could switch to a more privileged type, so a login service cannot be used to gain extra rights. |
| **`pidin`** | The QNX process and thread viewer, like Task Manager. It shows each thread's priority and state. |
| **`name_attach` / `name_open`** | QNX's way to give a message channel a name (here `codriver/guardian`) so another process can find it and send to it. |
| **Death pulse** | A notification the QNX process manager sends when a process dies (`procmgr_event_notify_add`); warden uses it to restart a crashed service at once. |
| **SIGSEGV** | The signal a program gets when it crashes on a bad memory access; used to simulate a crash. |
| **MTTR** | Mean time to recovery: from a crash until the restarted service is ready again. |
| **`slay`** | The QNX command to stop a running program by name. |
| **`procnto`** | The QNX kernel and process manager. |
| **QEMU / KVM** | The virtual machine software used to run QNX on the development laptop. Timings measured in it show how the design behaves; a given truck computer would have its own numbers. |

## Trucking and vehicle data

| Term | Meaning |
|---|---|
| **J1939** | The data standard trucks use on their CAN bus (speed, engine, brakes, radar). vbusd decodes it. |
| **CAN bus** | The wiring network that a vehicle's computers use to talk to each other. |
| **PGN** | Parameter Group Number: identifies which kind of J1939 message a frame carries. |
| **HOS** | Hours of Service: the US federal (FMCSA) limits on how long a truck driver may drive and work before resting (11 hours driving, 14-hour window, 30-minute break, 60/70-hour week). |
| **FMCSA** | The US Federal Motor Carrier Safety Administration, which sets the HOS rules. |
| **ELD** | Electronic Logging Device: records a driver's duty status for HOS. Our duty log is hash-chained so edits are detectable. |
| **TTC** | Time to collision: the gap to the vehicle ahead divided by the closing speed. |
| **Service plaza** | A rest stop built into a toll road, with fuel, food and truck parking. The Ohio Turnpike has 14. |
| **Milepost** | The distance marker along a highway; brain works out the truck's milepost from the odometer and the trip plan. |
| **DD, VDHR, LFE** | J1939 messages for fuel level (Dash Display), the odometer (High Resolution Vehicle Distance) and fuel economy (Fuel Economy, Liquid). |
| **FCW** | Forward collision warning: the alert raised when TTC drops below 2.7 seconds. |

## Speech and AI

| Term | Meaning |
|---|---|
| **ASR** | Automatic speech recognition (speech to text). CoDriver RT uses NVIDIA Parakeet. |
| **VAD** | Voice activity detection: tells speech from silence and noise. CoDriver RT uses Silero VAD. |
| **TTS** | Text to speech. The voice is Phonon (Trevor). |
| **Wake word** | The name that makes the assistant listen: "Loomy". |
| **LLM** | Large language model; here a small one (Qwen3.5 2B) running on QNX, with no network. |
| **Grammar-constrained output** | The language model is only allowed to produce text matching a fixed pattern, here one of five tool names, so a wrong format is impossible. |
| **KV cache / state snapshot** | The model's working memory of the text it has read. brain reads its fixed instructions once, saves that memory, and restores it for each question, so it only has to read the new words. |
| **Fact check** | brain's rule that the model's sentence may only contain numbers from the tool's facts (or the driver's words); otherwise a fixed sentence is spoken. |
| **Driver workload** | guardian's judgement that the driver is busy (a hazard, hard braking or heavy braking, and 5 s after); the assistant waits until it is low. |
| **PCM** | Raw, uncompressed audio samples. |

## Tooling

| Term | Meaning |
|---|---|
| **ASan** (AddressSanitizer) | A compiler mode that catches memory mistakes at run time: reading past the end of a buffer, using freed memory, leaks. |
| **UBSan** (UndefinedBehaviorSanitizer) | A compiler mode that catches operations C leaves undefined, such as integer overflow or misaligned pointers. "Clean under ASan/UBSan" means the host tests ran with both on and nothing was found. |
| **Rust** | A systems programming language. Phonon, the TTS engine, is written in it; CoDriver RT calls it through its C interface. |
| **Tier-3 Rust target** | A platform Rust can compile for but does not ship a prebuilt standard library for. QNX 8 (`x86_64-pc-qnx`) is one, so the standard library is compiled from source (`-Zbuild-std`). |
| **Crate** | A Rust library package, like a C library. |
| **RDRAND** | An x86 CPU instruction that returns hardware random numbers; the Phonon port uses it as its random source on QNX. |
| **Real-time factor (RTF)** | Time taken to synthesise speech divided by the length of the speech. 0.25 means a 4-second answer takes 1 second. |
| **Host tests** | Tests of the pure logic, run on the Linux development machine (`make test`). The same code runs on QNX. |
