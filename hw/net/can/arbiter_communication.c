
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/notify.h"
#include "qemu/timer.h"
#include <stdint.h>
#include "arbiter_communication.h"
#include <inttypes.h>

#define _GNU_SOURCE


#include <string.h>
#include <errno.h>

/*
 * Wird beim Ablauf des Timers aufgerufen.
 */
static void ptp_timer_dispatch(union sigval value)
{
    PtpTimer *ts = value.sival_ptr;

    if (ts && ts->callback) {
        ts->callback(ts->opaque);
    }
}


/*
 * Timer initialisieren.
 */
int ptp_timer_init(PtpTimer *ts,
                   PtpTimerCB callback,
                   void *opaque)
{
    struct sigevent sev;

    memset(ts, 0, sizeof(*ts));

    ts->callback = callback;
    ts->opaque = opaque;

    memset(&sev, 0, sizeof(sev));

    sev.sigev_notify = SIGEV_THREAD;
    sev.sigev_notify_function = ptp_timer_dispatch;
    sev.sigev_value.sival_ptr = ts;

    if (timer_create(CLOCK_TAI, &sev, &ts->timer) != 0) {
        return -errno;
    }

    ts->initialized = true;

    return 0;
}


/*
 * Timer auf absoluten PTP-Zeitpunkt setzen.
 */
int ptp_timer_mod_ns(PtpTimer *ts,
                     int64_t expire_time_ns)
{
    struct itimerspec its = {0};

    if (!ts || !ts->initialized) {
        return -EINVAL;
    }

    its.it_value.tv_sec =
        expire_time_ns / 1000000000LL;

    its.it_value.tv_nsec =
        expire_time_ns % 1000000000LL;

    if (timer_settime(ts->timer,
                      TIMER_ABSTIME,
                      &its,
                      NULL) != 0) {
        return -errno;
    }

    return 0;
}


/*
 * Timer deaktivieren.
 */
void ptp_timer_del(PtpTimer *ts)
{
    struct itimerspec its = {0};

    if (ts && ts->initialized) {
        timer_settime(ts->timer, 0, &its, NULL);
    }
}


/*
 * Timer freigeben.
 */
void ptp_timer_cleanup(PtpTimer *ts)
{
    if (ts && ts->initialized) {
        ptp_timer_del(ts);
        timer_delete(ts->timer);
        ts->initialized = false;
    }
}


uint64_t start_transmission;
uint64_t start_tx;
bool tx_pending;
uint64_t end_transmission;


void can_log_timestamp(FILE *f)
{
    struct timespec ts;
    struct tm tm;

    clock_gettime(CLOCK_REALTIME, &ts);
    localtime_r(&ts.tv_sec, &tm);

    fprintf(f,
            "[%04d-%02d-%02d %02d:%02d:%02d.%09ld] ",
            tm.tm_year + 1900,
            tm.tm_mon + 1,
            tm.tm_mday,
            tm.tm_hour,
            tm.tm_min,
            tm.tm_sec,
            ts.tv_nsec);
}




static int can_notify_arbiter_tx_complete(CanSJA1000State *s)
{
    ArbiterRequest msg = {
        .type = ARBITER_MSG_TX_COMPLETE};



    if (s->arbiter_fd < 0)
    {
        // CAN_LOG("TX_COMPLETE ERROR: invalid arbiter_fd");
        return -1;
    }

    /* Nachricht als SOCK_SEQPACKET senden */
    ssize_t n;

    do
    {
        // CAN_LOG("TX_COMPLETE: calling send()");

        n = send(s->arbiter_fd,
                 &msg,
                 sizeof(msg),
                 MSG_NOSIGNAL);

    } while (n < 0 && errno == EINTR);

    // CAN_LOG("TX_COMPLETE: send returned %zd", n);

    // if (n < 0)
    // {
    //     // CAN_LOG("TX_COMPLETE ERROR: send failed: %s",
    //     //         strerror(errno));
    //     return -1;
    // }

    if (n != sizeof(msg))
    {
        // CAN_LOG("TX_COMPLETE ERROR: invalid sent size: %zd (expected %zu)",
        //         n, sizeof(msg));
        return -1;
    }

    // CAN_LOG("TX_COMPLETE: successfully sent %zd bytes", n);

    /* Gesendete Bytes ausgeben */
    // uint8_t *p = (uint8_t *)&msg;

    // CAN_LOG("TX_COMPLETE DATA: %02X %02X %02X %02X",
    //         p[0], p[1], p[2], p[3]);

    // CAN_LOG("TX_COMPLETE: send finished");
    // CAN_LOG("========================================");

    return 0;
}

uint64_t get_ptp_clock_time(CanSJA1000State *s)
{
    return (uint64_t)qemu_clock_get_ns(QEMU_CLOCK_HOST);
}




void can_start_transmission_timer(
    CanSJA1000State *s,
    qemu_can_frame *frame,
    int64_t transmission_end_time)
{

    s->transmission_frame = *frame;
    tx_pending = true;

    /* Timer auf das Übertragungsende setzen */
    CAN_LOG("%" PRIu64 ", ", transmission_end_time + 20000);
    timer_mod_ns(
        s->tx_timer,
        transmission_end_time);
}

void can_tx_complete(void *opaque)
{
    CanSJA1000State *s = opaque;

    /* Frame an die QEMU-CAN-Backends weitergeben */
    can_bus_client_send(
        &s->bus_client,
        &s->transmission_frame,
        1);

    tx_pending = false;

    /* Transmission complete und Transmit Buffer Status */
    if (s->clock & 0x80)
    {
        /* PeliCAN */
        s->status_pel |= (3 << 2);
        s->status_pel &= ~(1 << 5);

        s->interrupt_pel |= 0x02;
        can_sja_update_pel_irq(s);
    }
    else
    {
        /* BasicCAN */
        s->status_bas |= (3 << 2);
        s->status_bas &= ~(1 << 5);

        s->interrupt_bas |= 0x02;
        can_sja_update_bas_irq(s);
    }

    can_notify_arbiter_tx_complete(s);
    end_transmission = get_ptp_clock_time(s);
    CAN_LOG("%" PRIu64 ", ", end_transmission);

    uint64_t duration = end_transmission - start_tx;
    CAN_LOG("%" PRIu64 "\n", duration);
    /* Arbiter über abgeschlossene Übertragung informieren */
    // can_notify_arbiter_tx_complete(s);
}

int can_send_to_arbiter(qemu_can_frame frame,
                               ArbiterResponse *response,
                               CanSJA1000State *s)
{

    ArbiterRequest msg = {
        .frame = frame,
        .type = ARBITER_MSG_TX_REQUEST,
        .start_transmission = start_transmission
    };
    // unsigned int len = frame.can_dlc;
    // if (len > 64)
    //     len = 64;

    // CAN_LOG("PERF TEST A: CAN_LOG first call");
    // CAN_LOG("PERF TEST B: CAN_LOG second call");

    // CAN_LOG("TX: before send()");
    // CAN_LOG("TX: before send() confirmation");

    ssize_t sent;

    do
    {
        sent = send(s->arbiter_fd, &msg, sizeof(msg), 0);
    } while (sent < 0 && errno == EINTR);

    // CAN_LOG("TX: after send(), sent=%zd", sent);
    // CAN_LOG("TX: after send() confirmation, sent=%zd", sent);

    if (sent != sizeof(msg))
    {
        // CAN_LOG("TX ERROR: send failed: %s",
        //         sent < 0 ? strerror(errno) : "incomplete packet");
        // CAN_LOG("TX ERROR: send failed confirmation");

        close(s->arbiter_fd);
        s->arbiter_fd = -1;
        return -1;
    }

    // CAN_LOG("RX: before blocking recv()");
    // CAN_LOG("RX: before blocking recv() confirmation");

    ssize_t received;

    do
    {
        received = recv(
            s->arbiter_fd,
            response,
            sizeof(*response),
            MSG_TRUNC);
    } while (received < 0 && errno == EINTR);

    // CAN_LOG("RX: after recv(), received=%zd", received);
    // CAN_LOG("RX: after recv() confirmation, received=%zd", received);

    if (received <= 0 || (size_t)received != sizeof(*response))
    {
        // CAN_LOG("RX ERROR: %s",
        //         received < 0 ? strerror(errno) :
        //         received == 0 ? "connection closed" :
        //         "invalid response packet size");
        // CAN_LOG("RX ERROR: confirmation");

        close(s->arbiter_fd);
        s->arbiter_fd = -1;
        return -1;
    }

    // CAN_LOG("FUNCTION: before return");
    // CAN_LOG("FUNCTION: before return confirmation");

    return 0;
}

void can_setup_later_transmission_retry(CanSJA1000State *s,
                                        qemu_can_frame frame,
                                        int64_t transmission_end_time)
{
    s->transmission_frame = frame;

    // CAN_LOG("later transmission retry\n");
    /* Controller verlässt den Sendestatus */
    if (s->clock & 0x80)
    {
        /* PeliCAN */
        s->status_pel &= ~(1 << 5);
    }
    else
    {
        /* BasicCAN */
        s->status_bas &= ~(1 << 5);
    }


    timer_mod_ns(
        s->wait_timer,
        transmission_end_time);
}

void can_transmission_retry(void *opaque)
{
    ArbiterResponse response;

    CanSJA1000State *s = opaque;

    // CAN_LOG("transmission retry\n");

    start_transmission = get_ptp_clock_time(s);

    can_send_to_arbiter(s->transmission_frame, &response, s);

    if (response.arbitration_lost)
    {
        printf("Arbitration verloren!\n");
        can_setup_later_transmission_retry(s, s->transmission_frame, response.timestamp);
        return;
    }

    can_start_transmission_timer(s, &(s->transmission_frame), response.timestamp);

    // if (DEBUG_FILTER)
    // {
    //     can_display_msg("[cansja]: Tx request ", s.transmission_frame);
    // }

    /*
     * Clear transmission complete status,
     * and Transmit Buffer Status.
     * write to the backends.
     */
    s->status_pel &= ~(3 << 2);
}

