/* The device side of the mDNS responder. On a computer this file is empty: the rules it runs are
 * in mdns.c and tested there. */
#ifdef ESP_PLATFORM

#include "portal/mdns_device.h"

#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_random.h"
#include "lwip/sockets.h"
#ifdef SUMIOS_USB_PORTAL
#include "portal/transport.h"
#endif

enum {
    STACK = 3072, /* Bytes. Reading a packet takes about one kilobyte of it. */
    PRIORITY = 3,
    CORE = 0,
    /* A packet on Wi-Fi is never larger; the rest of a bigger one is dropped and the packet with
     * it, as its counts then run past its end. */
    BUFFER = 1500,
    /* How long the task sleeps at most, and so how long a stop waits at most for it to see it. */
    POLL_MS = 100,
};

typedef struct {
    portal_mdns_t machine;
    portal_mdns_packet_t out;
    uint8_t in[BUFFER];
    int socket;
    uint32_t address; /* What the socket sends from. */
    TaskHandle_t task;
    SemaphoreHandle_t done;
    StaticSemaphore_t done_buffer;
    /* Set by the portal's task, read by the responder's, under the lock. */
    bool stopping;
    uint32_t next_address;
} responder_t;

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static responder_t *responder;
static portal_mdns_state_t shown_state;
static char shown_name[PORTAL_MDNS_NAME_MAX + 1];

static void show(const portal_mdns_t *m)
{
    const char *name = portal_mdns_held(m);
    taskENTER_CRITICAL(&lock);
    shown_state = m->state;
    strcpy(shown_name, name ? name : "");
    taskEXIT_CRITICAL(&lock);
}

/* Multicast leaves by the station whatever its address. */
static void send_from(responder_t *r, uint32_t address)
{
    struct in_addr from = {.s_addr = htonl(address)};
    setsockopt(r->socket, IPPROTO_IP, IP_MULTICAST_IF, &from, sizeof from);
    r->address = address;
}

/* The group is joined on any interface rather than at the station's address. lwIP keeps a
 * membership under the address it was joined at, so after DHCP gives another one it could no
 * longer be left. USB has a fixed address and must never join on the Wi-Fi station. */
static int open_socket(uint32_t address)
{
    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s < 0)
        return -1;
    struct sockaddr_in local = {
        .sin_family = AF_INET,
        .sin_port = htons(PORTAL_MDNS_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    struct ip_mreq group = {
        .imr_multiaddr.s_addr = htonl(PORTAL_MDNS_GROUP),
        .imr_interface.s_addr = htonl(INADDR_ANY),
    };
#ifdef SUMIOS_USB_PORTAL
    if (portal_over_usb()) {
        struct ifreq iface;
        if (!portal_usb_interface(&iface) ||
            setsockopt(s, SOL_SOCKET, SO_BINDTODEVICE, &iface, sizeof iface) < 0) {
            close(s);
            return -1;
        }
        group.imr_interface.s_addr = htonl(address);
    }
#endif
    struct in_addr from = {.s_addr = htonl(address)};
    /* RFC 6762 section 11: packets go out with a TTL of 255, so that receivers can tell they came
     * from the same link. Our own multicast is not handed back. */
    uint8_t ttl = 255, loop = 0;
    int unicast_ttl = 255;
    if (bind(s, (struct sockaddr *)&local, sizeof local) < 0 ||
        setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, &group, sizeof group) < 0 ||
        setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, &from, sizeof from) < 0 ||
        setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl) < 0 ||
        setsockopt(s, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof loop) < 0 ||
        setsockopt(s, IPPROTO_IP, IP_TTL, &unicast_ttl, sizeof unicast_ttl) < 0) {
        close(s);
        return -1;
    }
    return s;
}

static void close_socket(int s)
{
    struct ip_mreq group = {
        .imr_multiaddr.s_addr = htonl(PORTAL_MDNS_GROUP),
        .imr_interface.s_addr = htonl(INADDR_ANY),
    };
#ifdef SUMIOS_USB_PORTAL
    if (portal_over_usb())
        group.imr_interface.s_addr = htonl(portal_usb_address());
#endif
    setsockopt(s, IPPROTO_IP, IP_DROP_MEMBERSHIP, &group, sizeof group);
    close(s);
}

static void send_out(responder_t *r)
{
    const portal_mdns_packet_t *p = &r->out;
    struct sockaddr_in to = {
        .sin_family = AF_INET,
        .sin_port = htons(p->port),
        .sin_addr.s_addr = htonl(p->address),
    };
    sendto(r->socket, p->data, p->size, 0, (struct sockaddr *)&to, sizeof to);
}

static void wait_for(responder_t *r, uint32_t ms)
{
    struct timeval t = {.tv_sec = ms / 1000, .tv_usec = (ms % 1000) * 1000};
    setsockopt(r->socket, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof t);
}

static void run(void *arg)
{
    responder_t *r = arg;
    /* RFC 6762 section 8.1: a random wait of up to 250 ms before the first probe, so devices that
     * start together, such as after a power cut, do not probe in step. */
    vTaskDelay(pdMS_TO_TICKS(esp_random() % 250));
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        taskENTER_CRITICAL(&lock);
        bool stopping = r->stopping;
        uint32_t next = r->next_address;
        r->next_address = 0;
        taskEXIT_CRITICAL(&lock);
        if (stopping)
            break;
        if (next && next != r->address) {
            send_from(r, next);
            portal_mdns_moved(&r->machine, next);
        }

        TickType_t now = xTaskGetTickCount();
        uint32_t ms = (uint32_t)(now - last) * portTICK_PERIOD_MS;
        last = now;
        while (portal_mdns_time(&r->machine, ms, &r->out)) {
            send_out(r);
            ms = 0;
        }
        show(&r->machine);

        uint32_t wait = portal_mdns_wait(&r->machine);
        /* Zero would mean no limit at all to lwIP. */
        wait_for(r, wait < 1 ? 1 : wait < POLL_MS ? wait : POLL_MS);
        struct sockaddr_in from;
        socklen_t size = sizeof from;
        int n = recvfrom(r->socket, r->in, sizeof r->in, 0, (struct sockaddr *)&from, &size);
#ifdef SUMIOS_USB_PORTAL
        if (portal_over_usb() && n > 0 &&
            (from.sin_family != AF_INET || !portal_usb_peer(ntohl(from.sin_addr.s_addr))))
            continue;
#endif
        if (n > 0 && from.sin_family == AF_INET &&
            portal_mdns_receive(&r->machine, r->in, (size_t)n, ntohl(from.sin_addr.s_addr),
                                ntohs(from.sin_port), &r->out))
            send_out(r);
    }
    if (portal_mdns_goodbye(&r->machine, &r->out))
        send_out(r);
    show(&r->machine);
    close_socket(r->socket);
    /* The portal's task deletes this one once it is suspended, which frees its stack at once;
     * a task that deleted itself would leave that to the idle task, some time later. */
    xSemaphoreGive(r->done);
    vTaskSuspend(NULL);
}

bool portal_mdns_start(uint32_t address)
{
    if (responder)
        return true;
    responder_t *r = calloc(1, sizeof *r);
    if (!r)
        return false;
    if (!portal_mdns_begin(&r->machine, "sumi", address) ||
        (r->socket = open_socket(address)) < 0) {
        free(r);
        return false;
    }
    r->address = address;
    r->done = xSemaphoreCreateBinaryStatic(&r->done_buffer);
    show(&r->machine);
    if (xTaskCreatePinnedToCore(run, "mdns", STACK, r, PRIORITY, &r->task, CORE) != pdPASS) {
        close_socket(r->socket);
        free(r);
        return false;
    }
    taskENTER_CRITICAL(&lock);
    responder = r;
    taskEXIT_CRITICAL(&lock);
    return true;
}

void portal_mdns_stop(void)
{
    taskENTER_CRITICAL(&lock);
    responder_t *r = responder;
    responder = NULL;
    if (r)
        r->stopping = true;
    taskEXIT_CRITICAL(&lock);
    if (!r)
        return;
    xSemaphoreTake(r->done, portMAX_DELAY);
    while (eTaskGetState(r->task) != eSuspended)
        vTaskDelay(1);
    vTaskDelete(r->task);
    vSemaphoreDelete(r->done);
    free(r);
    taskENTER_CRITICAL(&lock);
    shown_state = PORTAL_MDNS_OFF;
    shown_name[0] = 0;
    taskEXIT_CRITICAL(&lock);
}

void portal_mdns_address(uint32_t address)
{
    taskENTER_CRITICAL(&lock);
    if (responder && address)
        responder->next_address = address;
    taskEXIT_CRITICAL(&lock);
}

portal_mdns_state_t portal_mdns_name(char name[PORTAL_MDNS_NAME_MAX + 1])
{
    taskENTER_CRITICAL(&lock);
    portal_mdns_state_t state = shown_state;
    strcpy(name, shown_name);
    taskEXIT_CRITICAL(&lock);
    return state;
}

#endif
