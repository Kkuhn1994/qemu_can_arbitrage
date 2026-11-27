#ifndef ARBITER_COMMUNICATION_H
#define ARBITER_COMMUNICATION_H

/* Standard C headers zuerst */
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <errno.h>
#include <string.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <time.h>
#include <sys/time.h>

/* QEMU headers danach */
#include "qemu/timer.h"
#include "net/can_emu.h"
#include "can_sja1000.h"

#include <stdint.h>
#include <signal.h>
#include <time.h>
#include <stdbool.h>

typedef void (*PtpTimerCB)(void *opaque);

typedef struct PtpTimer {
    timer_t timer;
    PtpTimerCB callback;
    void *opaque;
    bool initialized;
} PtpTimer;

int ptp_timer_init(PtpTimer *ts,
                   PtpTimerCB callback,
                   void *opaque);

int ptp_timer_mod_ns(PtpTimer *ts,
                     int64_t expire_time_ns);

void ptp_timer_del(PtpTimer *ts);

void ptp_timer_cleanup(PtpTimer *ts);

extern bool tx_pending;

extern uint64_t start_transmission;
extern uint64_t start_tx;
extern uint64_t end_transmission;

typedef enum
{
    ARBITER_MSG_TX_REQUEST = 1,
    ARBITER_MSG_TX_COMPLETE,
} ArbiterMessageType;



typedef struct
{
    qemu_can_frame frame;
    ArbiterMessageType type;
    uint64_t start_transmission;
} ArbiterRequest;

typedef struct
{
    uint8_t arbitration_lost;
    uint64_t timestamp;
} ArbiterResponse;

#define CAN_DEBUG_LOG "/tmp/can-arbiter-debug.log"

#define CLOCKFD 3
#define FD_TO_CLOCKID(fd) ((~(clockid_t)(fd) << 3) | CLOCKFD)

void can_log_timestamp(FILE *f);

#define CAN_LOG(fmt, ...)                                      \
    do {                                                       \
        const char *_log_path = getenv("CAN_DEBUG_LOG");       \
        if (_log_path == NULL)                                 \
            _log_path = CAN_DEBUG_LOG;                         \
        FILE *_f = fopen(_log_path, "a");                      \
        if (_f) {                                              \
            fprintf(_f, fmt, ##__VA_ARGS__);                   \
            fclose(_f);                                        \
        }                                                      \
    } while (0)


/* Funktionsdeklarationen */

void can_tx_complete(void *opaque);

int can_send_to_arbiter(
    qemu_can_frame frame,
    ArbiterResponse *response,
    CanSJA1000State *s);

void can_setup_later_transmission_retry(CanSJA1000State *s,
                                        qemu_can_frame frame,
                                        int64_t transmission_end_time);

void can_transmission_retry(void *opaque);

void can_start_transmission_timer(
    CanSJA1000State *s,
    qemu_can_frame *frame,
    int64_t transmission_end_time);

void can_sja_update_bas_irq(CanSJA1000State *s);

void can_sja_update_pel_irq(CanSJA1000State *s);

uint64_t get_ptp_clock_time(CanSJA1000State *s);

#endif
