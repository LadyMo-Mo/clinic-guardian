/* Stand-in for syntax checks only - see ../README.md */
#ifndef STUB_NEUTRINO_H
#define STUB_NEUTRINO_H
#include <stddef.h>
#include <stdint.h>
#include <signal.h>
#define EOK 0
#define _PULSE_CODE_DISCONNECT (-33)
struct _msg_info;
struct _pulse {
    uint16_t type;
    uint16_t subtype;
    int8_t code;
    uint8_t zero[3];
    union sigval value;
    int32_t scoid;
};
long MsgReceive(int chid, void *msg, size_t bytes, struct _msg_info *info);
int MsgReply(long rcvid, long status, const void *msg, size_t bytes);
int MsgError(long rcvid, int err);
long MsgSend(int coid, const void *smsg, size_t sbytes, void *rmsg, size_t rbytes);
int ConnectDetach(int coid);
#endif
