#pragma once

#include "bootinfo.h"

// Minimal in-order blocking-capable TCP sessions on top of the M4 stack.
// No retransmission timers, no out-of-order reassembly, no listening, no
// half-close state machine.  One stream per session; sockets above pick a
// session slot.  Connections are outbound (connect) only.

constexpr U32 kTcpSessionMax = 4;
constexpr U32 kTcpSessionRxSize = 8192;

int tcp_session_connect(U32 ip, U16 port, U32 timeout_ticks);  // slot or -1
int tcp_session_send(U32 slot, const void* data, U32 length);
int tcp_session_recv(U32 slot, void* data, U32 length, U32 timeout_ticks);
void tcp_session_close(U32 slot);

// Pumps any incoming data (ACKs, FIN, payload); returns readable status.
bool tcp_session_readable(U32 slot);          // pending data or closed
U32 tcp_session_pending(U32 slot);            // bytes buffered
bool tcp_session_closed(U32 slot);            // peer sent FIN or reset
bool tcp_session_active(U32 slot);