# G8: the assistant is sandboxed by a QNX security policy

Date: 2026-12-04. Result: **under the enforced QNX security policy, the
running assistant process was refused 400 of 400 forbidden actions while
everything it needs kept working.** brain tried, 100 times each, to put a
frame on the vehicle bus, open a network socket, start a program and signal
the safety monitor: all refused. Without the policy, all 400 got through.
Under the policy the full voice run still answered every question, the
collision warning fired in 216 µs, and a crashed guardian was back in 48 ms.

## How the policy was made

1. **Learn.** A development image (`mkqnximage --secpol=develop`) runs QNX's
   `secpolgenerate`, which watches every process and writes a policy that
   allows exactly what was used. The full stack ran its normal job on it: a
   voice drive using every tool, typed questions, and guardian and brain
   crashing and being restarted. warden starts each service as its own
   security type (`secpol_posix_spawnattr_settypeid`), so the generator
   wrote separate rules per service: `secpol/generated.pol`.
2. **Edit by hand, in the open.** `secpol/make_policy.py` turns the learned
   policy into `secpol/codriver.pol` with a few printed edits, all about
   running brain as the unprivileged user 1001 (see below). Nothing is added
   for brain beyond what it used.
3. **Enforce.** A secure image (`mkqnximage --secpol=secure
   --policy=secpol/codriver.pol`) loads the compiled policy at boot.
   `tools/qnx/secure_rebuild.sh` does all of it.

`secpolcompile` checks that no type can switch to a more privileged type.
It caught two escalation paths during this work (below), which is exactly
the kind of mistake a hand-written policy invites.

## What brain may do

From the learned rules (`allow user_root_t__brain ...` in the policy):

- attach its own named channel, `codriver/brain`, where voiced sends requests
- connect to **vbusd, cabaudio, guardian, hosd and ttsd**, and nothing else
- map executable memory and create a public channel (to run, and to be reached)

Everything else is refused by default, including the network stack
(`io_sock_t`), starting programs and changing its own type. brain gets
requests from voiced over QNX message passing instead of UDP, so it needs
no network at all. It runs as user 1001: under a policy even root keeps only
the abilities its type is granted, and a different user also means brain
cannot signal the root services (that needs the `signal` ability, which
brain does not have).

## The custom permission: who may write to the vehicle

vbusd now offers a "send a CAN frame" command and checks the custom
permission `vehicle send` with `secpol_check_permission()` before acting.
The policy grants it to **no type**. Granting it to the root login was
tried first: secpolcompile refused, because sshd can switch to the root
login type, so sshd would gain the permission too.

## Results

| Probe (100 tries each, from the running brain) | No policy | Enforced policy |
|---|---|---|
| read the vehicle state (control: must work) | allowed 100 | allowed 100 |
| send a CAN frame on the vehicle bus | allowed 100 | **refused 100** (vbusd's custom permission) |
| open a network socket and send | allowed 100 | **refused 100** (kernel: no connection to the network stack) |
| start a program | allowed 100 | **refused 100** (no spawn ability) |
| signal guardian | allowed 100 | **refused 100** (other user, no signal ability) |

Evidence: `docs/evidence/G8-secpol/probe_results.txt`.

Under the policy, the normal run (`voice_loop_and_crash_under_policy.log`):
three spoken questions answered correctly, the fuel answer refused during
the collision warning and repeated after it, the warning's first audio
216 µs after the vehicle frame, and guardian crashed at t = 20 s and back in
48 ms.

## The hand edits (secpol/make_policy.py)

1. brain's abilities are marked `nonroot`, so it keeps them as user 1001.
2. The root login (warden runs as it here) may set a child's user to 1001
   (`setuid`, `setgid`, `spawn_setuid`, `spawn_setgid`).
3. The root login also holds brain's abilities in non-root form: a type may
   only start a type whose rights it holds itself.
4. **Development-image trade-off:** the stack is started from an ssh login,
   so sshd heads the chain and gets `public_channel` and the CoDriver service
   connections as a non-root process. A production image has no sshd and
   would start warden at boot.

## Limits

- QEMU VM; the policy and the image are for this demo, not a product.
- Under the policy, the root login cannot signal brain either, so the
  "crash brain" test is run on the image without a policy (G7).
- Libraries are loaded only from trusted paths when a type changes during
  launch (pathtrust), so the probe runs inside the running brain (`ask
  --probe N`) rather than as a separately launched copy.

## Run it

```
tools/qnx/secure_rebuild.sh                 # build, boot, provision, start
ssh ... root@127.0.0.1 '/data/codriver/ask --probe 100; sleep 4; grep probe /tmp/brain.log'
```
