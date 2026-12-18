/* Exercise the open callback's address policy without using any network interface. */
#define _DARWIN_C_SOURCE
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <net/if.h>
#include <netinet/in.h>

#include "test.h"

static const char *stub_name;
static uint32_t address = 0xc0a84d01;
static bool ready = true;

static const char *portal_usb_ifname(void)
{
    return stub_name;
}

static uint32_t portal_usb_address(void)
{
    return address;
}

static bool portal_usb_peer(uint32_t peer)
{
    return peer == 0xc0a84d02;
}

static bool portal_usb_ready(void)
{
    return ready;
}

typedef struct {
    uint32_t address;
    int family;
    bool short_read, failed;
} endpoint_t;

static endpoint_t local_ep, remote_ep;

static int read_address(endpoint_t ep, int fd, struct sockaddr *out, socklen_t *n)
{
    CHECK_EQ(fd, 7);
    CHECK_EQ(*n, sizeof(struct sockaddr_in));
    if (ep.failed)
        return -1;
    struct sockaddr_in ip = {.sin_family = ep.family, .sin_addr.s_addr = htonl(ep.address)};
    *n = ep.short_read ? sizeof ip - 1 : sizeof ip;
    memcpy(out, &ip, *n);
    return 0;
}

#define getsockname(fd, out, n) read_address(local_ep, fd, out, n)
#define getpeername(fd, out, n) read_address(remote_ep, fd, out, n)
#include "portal/transport.h"

int main(void)
{
    struct ifreq iface;
    CHECK(!portal_usb_interface(&iface));
    stub_name = "";
    CHECK(!portal_usb_interface(&iface));
    char long_name[sizeof iface.ifr_name + 1];
    memset(long_name, 'u', sizeof long_name - 1);
    long_name[sizeof long_name - 1] = 0;
    stub_name = long_name;
    CHECK(!portal_usb_interface(&iface));
    stub_name = "us1";
    CHECK(portal_usb_interface(&iface));
    CHECK(!strcmp(iface.ifr_name, "us1"));

    local_ep = (endpoint_t){.family = AF_INET, .address = address};
    remote_ep = (endpoint_t){.family = AF_INET, .address = address + 1};
    CHECK(portal_usb_accept(7));
    ready = false;
    CHECK(!portal_usb_accept(7));
    ready = true;
    endpoint_t *ends[] = {&local_ep, &remote_ep};
    for (int i = 0; i < 2; i++) {
        endpoint_t *ep = ends[i];
        ep->failed = true;
        CHECK(!portal_usb_accept(7));
        ep->failed = false;
        ep->short_read = true;
        CHECK(!portal_usb_accept(7));
        ep->short_read = false;
        ep->family = AF_INET6;
        CHECK(!portal_usb_accept(7));
        ep->family = AF_INET;
        uint32_t saved = ep->address;
        ep->address = 0xc0a80101;
        CHECK(!portal_usb_accept(7));
        ep->address = address + 3;
        CHECK(!portal_usb_accept(7));
        ep->address = saved;
        CHECK(portal_usb_accept(7));
    }
    local_ep.address = address = 0;
    CHECK(!portal_usb_accept(7));
    TEST_END();
}
