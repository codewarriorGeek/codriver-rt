#!/usr/bin/env python3
"""Builds secpol/codriver.pol from secpol/generated.pol.

generated.pol is what QNX's secpolgenerate learned while the full CoDriver RT
stack ran normally on a develop-mode image (voice questions, all tools, crash
and restart of guardian and brain). It already gives every service only what
it used. This script applies the few hand edits below, each one printed, so
that a reader can see exactly what was not learned:

  1. brain runs as the unprivileged user 1001: its abilities get "nonroot",
     so it keeps the ones the policy grants (and nothing else) without root.
  2. warden (the root login type, user_root_t) may launch a child as 1001.
  3. A note on the custom "vehicle send" permission: granted to no type.
"""
import re, sys

src = open(sys.argv[1] if len(sys.argv) > 1 else "secpol/generated.pol").read()
out = src
edits = []

# 1. brain keeps its granted abilities as a non-root user
m = re.search(r"(allow user_root_t__brain self:ability \{\n)", out)
assert m, "brain ability rule not found"
out = out[:m.end()] + "    nonroot\n" + out[m.end():]
edits.append("brain: abilities marked nonroot (brain runs as uid 1001)")

# 2. user_root_t may set the child's uid/gid to 1001 (only inside its own rules)
def widen_block(mm):
    block = mm.group(0)
    block = re.sub(r"(\n\s+)setuid:0(?=\n)", r"\1setuid:0,1001", block)
    return re.sub(r"(\n\s+)setgid:0(?=\n)", r"\1setgid:0,1001", block)
out = re.sub(r"allow user_root_t self:ability \{[^}]*\};", widen_block, out)
# spawning a child as another user is its own ability in QNX; it goes in the
# root-only block (the block without "nonroot")
def add_spawn_cred(mm):
    block = mm.group(0)
    if "\n    nonroot\n" in block or "spawn_setuid" in block:
        return block
    return block.replace("{\n", "{\n    spawn_setuid:1001\n    spawn_setgid:1001\n", 1)
out = re.sub(r"allow user_root_t self:ability \{[^}]*\};", add_spawn_cred, out, count=0)
assert out.count("spawn_setuid:1001") == 1, "expected exactly one root-only user_root_t block"
blocks = re.findall(r"allow user_root_t self:ability \{[^}]*\};", out)
assert any("setuid:0,1001" in b for b in blocks) and any("setgid:0,1001" in b for b in blocks)
assert out.count(",1001") == sum(b.count(",1001") for b in blocks), "edited outside user_root_t"
edits.append("user_root_t (warden): setuid/setgid and spawn_setuid/spawn_setgid may be 1001")

# 3. A type may only start a type whose non-root abilities it holds itself
#    (secpolcompile's privilege-gain check). So the root login, which warden
#    runs as, also holds brain's abilities in their non-root form.
BRAIN_CONNECT = "user_root_t__vbusd,user_root_t__cabaudio,user_root_t__guardian,user_root_t__hosd,user_root_t__ttsd"
def widen_nonroot(mm):
    block = mm.group(0)
    if "\n    nonroot\n" not in block:
        return block
    block = block.replace("\n    nonroot\n", "\n    nonroot\n    prot_exec\n    map_fixed\n    public_channel\n", 1)
    return re.sub(r"(\n\s+channel_connect:)([^\n]+)", lambda c: c.group(1) + c.group(2) + "," + BRAIN_CONNECT, block, count=1)
out = re.sub(r"allow user_root_t self:ability \{[^}]*\};", widen_nonroot, out, count=1)
edits.append("user_root_t (warden): holds brain's abilities as non-root too, so it may start brain as uid 1001")

# 4. In this development VM the stack is started from an ssh login, so sshd
#    is at the top of the chain and must hold the same non-root abilities.
#    A production image has no sshd and starts warden at boot instead.
def widen_sshd(mm):
    block = mm.group(0)
    if "\n    nonroot\n" not in block:
        return block
    block = block.replace("\n    nonroot\n", "\n    nonroot\n    public_channel\n", 1)
    if "channel_connect:" in block:
        return re.sub(r"(\n\s+channel_connect:)([^\n]+)", lambda c: c.group(1) + c.group(2) + "," + BRAIN_CONNECT, block, count=1)
    return block.replace("\n};", "\n    channel_connect:" + BRAIN_CONNECT + "\n};", 1)
out = re.sub(r"allow sshd_t self:ability \{[^}]*\};", widen_sshd, out, count=1)
edits.append("sshd_t (development login only): public_channel and the CoDriver service connections as non-root, "
             "because the stack is started from an ssh login here; a production image has no sshd")

out += '''
# ==== CoDriver RT hand edits (secpol/make_policy.py) ====================
''' + "".join(f"# - {e}\n" for e in edits) + '''# - The class "vehicle" (permission "send") is the custom permission vbusd
#   checks with secpol_check_permission() before it puts a frame on the
#   vehicle bus. No type is granted it, so no process can send. Granting it
#   to root would also give it to sshd, which can switch to root, and
#   secpolcompile refuses that as a privilege gain.
'''
open("secpol/codriver.pol", "w").write(out)
for e in edits:
    print("edit:", e)
