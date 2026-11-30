# Backend drain evidence (v1)

This is a **point-in-time receipt under an independently proved admission
fence**, not a fence. Collect it alongside the existing r3 frontend socket.
The rank-0 container's existing r3 entrypoint provisions `/run/dsfront-admin`;
the sockets are mode 0600 in that owner-only directory. Connect with a fresh
AF_UNIX stream, send no bytes (do not shut down the write side), read one JSON
line, and close. Missing response, timeout, incomplete JSON, `busy`, or a
generation change invalidates the receipt.

## Rank scheduler: counts and acknowledgement

`rank-drain.sock` reports integer `queued` and `active` counts on each reply.
`queued` counts complete rank IPC submits before they enter prefill, including
requests held for their session or waiting for a slot. `active` counts started
requests through completion and scheduler cleanup, including paused flights.
Closing the frontend connection does not decrement either count by itself.
A socket worker can report these counts as `busy` during synchronous scheduler
work. Even `busy` with zero counts is not a drain receipt: partial input,
control frames, buffered output, and deferred session releases are not counts
of requests. The scheduler serves a drain probe only at its own boundary,
with its ready, held, wait and rotation queues, flights, deferred releases,
and the rank-owned engine IPC listener, reader, parsed event queue and writer
all idle.

Only then does the scheduler send a dedicated ordered command to its peers.
Every rank waits for model steps and device-wide CUDA completion, submitted
Engram reads/CQEs and spill writer completion. In each distributed ring the
proxy posts all direct/relay traffic through the final device sequence and
reaps the successful completion of a signaled marker appended to each RC
send queue. An ordered host collective exchanges each rank's PID and
per-process generation **after** those local barriers. Before sending the
receipt, rank 0 checks the scheduler and IPC state again, with the same ingress
epoch. Rank order in `rank_generations` is 0–3; require four distinct nonzero
generations and verify process identity independently. Never use a local-mode
receipt (one participant) for production.

Require `state: "drained"`, `queued: 0`, `active: 0`, and the expected rank PIDs
and generations. A dead/cancelled client does not short-circuit the device/IPC
proof. Query only a homogeneous rank group running the same image: the command
extends the internal rank protocol. The per-step watchdog bounds a stuck proof
as it bounds a stuck rank command; rank failure does not give a receipt.

## Boundaries

The rank receipt cannot rule out future submissions, queued-but-not-yet-accepted
TCP connections, work upstream or in unrelated processes/CUDA contexts, or
future housekeeping (e.g. Engram SSD keepalives). Rank reply checks are for
engine work, not proof that a disconnected peer received output. Do not use
separately sampled zeros as a cluster drain unless the same proven fence covers
all native and frontend paths, including already connected clients, for the
entire sampling window. Use unchanged backend process generations with the
r3 frontend and independent native-bypass/refusal checks. No admission or
inference setting is changed by these endpoints.
