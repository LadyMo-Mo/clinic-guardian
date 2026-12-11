/*
 * Clinic Guardian - synchronous message passing.
 *
 * On QNX this is a thin wrapper over the native microkernel primitives
 * (ChannelCreate / ConnectAttach / MsgSend / MsgReceive / MsgReply). The
 * sender blocks until the receiver replies, and QNX hands the receiving
 * thread the sender's priority, so a sensor frame is never stuck behind
 * less important work.
 *
 * On other systems (Linux/macOS, for development and tests) the same API is
 * provided by a small pthread-based shim with the same send/receive/reply
 * semantics, for a single process.
 *
 * Later layers can switch cg_chan_create() to name_attach()/name_open() so
 * the simulator, the brain and the dashboards run as separate processes
 * without changing the callers.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_IPC_H
#define CG_IPC_H
#include <stddef.h>

typedef struct cg_chan cg_chan;   /* receiving end (server)  */
typedef struct cg_conn cg_conn;   /* sending end (client)    */

/* Receive id: wide enough for a QNX rcvid_t on 64-bit targets. */
typedef long cg_rcvid;

/* Create a channel. Returns NULL on failure. */
cg_chan *cg_chan_create(void);
void     cg_chan_destroy(cg_chan *ch);

/* Connect to a channel in this process. Returns NULL on failure. */
cg_conn *cg_conn_open(cg_chan *ch);
void     cg_conn_close(cg_conn *c);

/* Send msg and block until the receiver replies. 0 on success, -1 on error. */
int cg_send(cg_conn *c, const void *msg, size_t msg_len,
            void *reply, size_t reply_len);

/* Block until a message arrives. Returns a receive id (> 0) or -1. */
cg_rcvid cg_receive(cg_chan *ch, void *msg, size_t msg_len);

/* Reply to a received message, unblocking its sender. 0 or -1. */
int cg_reply(cg_chan *ch, cg_rcvid rcvid, const void *reply, size_t reply_len);

/* Name of the transport in use, for the start-up banner. */
const char *cg_ipc_backend(void);

#endif
