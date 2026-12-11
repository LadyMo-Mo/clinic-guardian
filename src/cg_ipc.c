/* SPDX-License-Identifier: MIT */
#include "cg_ipc.h"
#include <stdlib.h>
#include <string.h>

#if defined(__QNX__) || defined(__QNXNTO__)
/* ======================= QNX native message passing ==================== */
#include <errno.h>
#include <sys/neutrino.h>

struct cg_chan { int chid; };
struct cg_conn { int coid; };

cg_chan *cg_chan_create(void)
{
    cg_chan *ch = calloc(1, sizeof *ch);
    if (!ch)
        return NULL;
    ch->chid = ChannelCreate(0);
    if (ch->chid == -1) {
        free(ch);
        return NULL;
    }
    return ch;
}

void cg_chan_destroy(cg_chan *ch)
{
    if (!ch)
        return;
    ChannelDestroy(ch->chid);
    free(ch);
}

cg_conn *cg_conn_open(cg_chan *ch)
{
    cg_conn *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    /* nd 0 = local node, pid 0 = this process */
    c->coid = ConnectAttach(0, 0, ch->chid, _NTO_SIDE_CHANNEL, 0);
    if (c->coid == -1) {
        free(c);
        return NULL;
    }
    return c;
}

void cg_conn_close(cg_conn *c)
{
    if (!c)
        return;
    ConnectDetach(c->coid);
    free(c);
}

int cg_send(cg_conn *c, const void *msg, size_t msg_len,
            void *reply, size_t reply_len)
{
    return MsgSend(c->coid, msg, msg_len, reply, reply_len) == -1 ? -1 : 0;
}

cg_rcvid cg_receive(cg_chan *ch, void *msg, size_t msg_len)
{
    for (;;) {
        cg_rcvid rcvid = MsgReceive(ch->chid, msg, msg_len, NULL);
        if (rcvid > 0)
            return rcvid;      /* a real message                    */
        if (rcvid == 0)
            continue;          /* a pulse: not used in this layer    */
        if (errno == EINTR)
            continue;
        return -1;
    }
}

int cg_reply(cg_chan *ch, cg_rcvid rcvid, const void *reply, size_t reply_len)
{
    (void)ch;
    return MsgReply(rcvid, EOK, reply, reply_len) == -1 ? -1 : 0;
}

const char *cg_ipc_backend(void) { return "QNX native message passing"; }

#else
/* ============== Host shim: same semantics with pthreads ================ */
#include <pthread.h>

struct cg_chan {
    pthread_mutex_t lock;
    pthread_cond_t  cv;
    pthread_mutex_t send_lock;   /* one sender in flight at a time  */
    const void     *msg;
    size_t          msg_len;
    void           *reply;
    size_t          reply_len;
    int             pending;     /* message waiting to be received  */
    int             replied;     /* reply delivered                 */
    cg_rcvid        next_rcvid;
    cg_rcvid        cur_rcvid;
};

struct cg_conn { cg_chan *ch; };

cg_chan *cg_chan_create(void)
{
    cg_chan *ch = calloc(1, sizeof *ch);
    if (!ch)
        return NULL;
    pthread_mutex_init(&ch->lock, NULL);
    pthread_mutex_init(&ch->send_lock, NULL);
    pthread_cond_init(&ch->cv, NULL);
    ch->next_rcvid = 1;
    return ch;
}

void cg_chan_destroy(cg_chan *ch)
{
    if (!ch)
        return;
    pthread_cond_destroy(&ch->cv);
    pthread_mutex_destroy(&ch->send_lock);
    pthread_mutex_destroy(&ch->lock);
    free(ch);
}

cg_conn *cg_conn_open(cg_chan *ch)
{
    cg_conn *c = calloc(1, sizeof *c);
    if (c)
        c->ch = ch;
    return c;
}

void cg_conn_close(cg_conn *c) { free(c); }

int cg_send(cg_conn *c, const void *msg, size_t msg_len,
            void *reply, size_t reply_len)
{
    cg_chan *ch = c->ch;
    pthread_mutex_lock(&ch->send_lock);
    pthread_mutex_lock(&ch->lock);
    ch->msg = msg;
    ch->msg_len = msg_len;
    ch->reply = reply;
    ch->reply_len = reply_len;
    ch->replied = 0;
    ch->pending = 1;
    pthread_cond_broadcast(&ch->cv);
    while (!ch->replied)
        pthread_cond_wait(&ch->cv, &ch->lock);
    pthread_mutex_unlock(&ch->lock);
    pthread_mutex_unlock(&ch->send_lock);
    return 0;
}

cg_rcvid cg_receive(cg_chan *ch, void *msg, size_t msg_len)
{
    cg_rcvid rcvid;
    pthread_mutex_lock(&ch->lock);
    while (!ch->pending)
        pthread_cond_wait(&ch->cv, &ch->lock);
    memcpy(msg, ch->msg, msg_len < ch->msg_len ? msg_len : ch->msg_len);
    ch->pending = 0;
    rcvid = ch->next_rcvid++;
    if (ch->next_rcvid <= 0)
        ch->next_rcvid = 1;
    ch->cur_rcvid = rcvid;
    pthread_mutex_unlock(&ch->lock);
    return rcvid;
}

int cg_reply(cg_chan *ch, cg_rcvid rcvid, const void *reply, size_t reply_len)
{
    pthread_mutex_lock(&ch->lock);
    if (rcvid != ch->cur_rcvid) {
        pthread_mutex_unlock(&ch->lock);
        return -1;
    }
    if (ch->reply && reply)
        memcpy(ch->reply, reply,
               reply_len < ch->reply_len ? reply_len : ch->reply_len);
    ch->replied = 1;
    ch->cur_rcvid = 0;
    pthread_cond_broadcast(&ch->cv);
    pthread_mutex_unlock(&ch->lock);
    return 0;
}

const char *cg_ipc_backend(void) { return "host pthread shim (development build)"; }

#endif
