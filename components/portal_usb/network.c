/* One local Ethernet segment. It is never the default netif. The lwIP
 * task owns the interface and the UDP PCB. Only the USB task runs TinyUSB. */
#include "portal_usb.h"

#include "../../targets/s3/net/usb_dhcp.h"
#include "net.h"

#include "esp_mac.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "lwip/etharp.h"
#include "lwip/netif.h"
#include "lwip/tcpip.h"
#include "lwip/udp.h"

#if IP_FORWARD || LWIP_IPV6_FORWARD
#error The USB Portal needs an isolated link without IP forwarding
#endif

static struct netif usb;
static struct udp_pcb *dhcp;
static char name[NETIF_NAMESIZE];
static QueueHandle_t tx;

uint32_t portal_usb_address(void)
{
    return USB_ADDRESS;
}

bool portal_usb_peer(uint32_t address)
{
    return address == USB_PEER;
}

const char *portal_usb_ifname(void)
{
    return name;
}

static void request(void *arg, struct udp_pcb *pcb, struct pbuf *p, const ip_addr_t *addr,
                    u16_t port)
{
    (void)arg;
    (void)addr;
    uint8_t data[USB_DHCP_LIMIT];
    uint16_t n = p->tot_len;
    bool ok = port == 68 && n <= sizeof data && pbuf_copy_partial(p, data, n, 0) == n;
    pbuf_free(p);
    if (!ok || !usb_dhcp(data, n))
        return;
    struct pbuf *reply = pbuf_alloc(PBUF_TRANSPORT, USB_DHCP_REPLY, PBUF_RAM);
    if (reply) {
        if (pbuf_take(reply, data, USB_DHCP_REPLY) == ERR_OK)
            udp_sendto_if(pcb, reply, IP_ADDR_BROADCAST, 68, &usb);
        pbuf_free(reply);
    }
}

/* The stack may reclaim or reuse all original buffers immediately. */
static err_t enqueue(struct netif *netif, struct pbuf *p)
{
    (void)netif;
    if (!portal_usb_ready() || p->tot_len > 1514)
        return ERR_IF;
    struct pbuf *copy = pbuf_clone(PBUF_RAW, PBUF_RAM, p);
    if (!copy)
        return ERR_MEM;
    if (xQueueSend(tx, &copy, 0) == pdTRUE)
        return ERR_OK;
    pbuf_free(copy);
    return ERR_MEM;
}

struct pbuf *usb_output(void)
{
    struct pbuf *p;
    return xQueueReceive(tx, &p, 0) == pdTRUE ? p : NULL;
}

void usb_input(const uint8_t *data, uint16_t len)
{
    /* ARP or IPv4. No routing of traffic addressed to other interfaces. */
    if (len < 14 || len > 1514 || data[12] != 8)
        return;
    if (data[13] == 0) {
        if (len < 34)
            return;
        uint32_t src, dst;
        memcpy(&src, data + 26, 4);
        memcpy(&dst, data + 30, 4);
        dst = lwip_ntohl(dst);
        if ((src && !portal_usb_peer(lwip_ntohl(src))) ||
            (dst != USB_ADDRESS && dst != UINT32_MAX && dst != 0xe00000fbu && dst != USB_PEER + 1))
            return;
    } else if (data[13] != 6) {
        return;
    }
    struct pbuf *p = pbuf_alloc(PBUF_RAW, len, PBUF_RAM);
    if (p && (pbuf_take(p, data, len) != ERR_OK || tcpip_input(p, &usb) != ERR_OK))
        pbuf_free(p);
}

static err_t configure(struct netif *n)
{
    n->name[0] = 'u';
    n->name[1] = 's';
    n->hwaddr_len = 6;
    if (esp_read_mac(n->hwaddr, ESP_MAC_BASE) != ESP_OK)
        return ERR_IF;
    n->hwaddr[0] = (n->hwaddr[0] | 2) & 0xfe; /* Local unicast. */
    n->hwaddr[5] ^= 0x80;
    n->mtu = 1500;
    n->output = etharp_output;
    n->linkoutput = enqueue;
    n->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET | NETIF_FLAG_IGMP;
    return ERR_OK;
}

static void detach(void *arg)
{
    (void)arg;
    if (dhcp)
        udp_remove(dhcp);
    dhcp = NULL;
    netif_set_link_down(&usb);
    netif_set_down(&usb);
    netif_remove(&usb);
    name[0] = 0;
}

static void attach(void *arg)
{
    (void)arg;
    ip4_addr_t ip = {.addr = lwip_htonl(USB_ADDRESS)};
    ip4_addr_t mask = {.addr = lwip_htonl(0xfffffffcu)};
    ip4_addr_t gateway = {0};
    memset(&usb, 0, sizeof usb);
    if (!netif_add(&usb, &ip, &mask, &gateway, NULL, configure, tcpip_input))
        return;
    dhcp = udp_new_ip_type(IPADDR_TYPE_V4);
    if (!dhcp || !netif_index_to_name(netif_get_index(&usb), name)) {
        detach(NULL);
        return;
    }
    udp_bind_netif(dhcp, &usb);
    ip_set_option(dhcp, SOF_BROADCAST);
    if (udp_bind(dhcp, IP_ADDR_ANY, 67) != ERR_OK) {
        detach(NULL);
        return;
    }
    udp_recv(dhcp, request, NULL);
    netif_set_up(&usb);
    netif_set_link_up(&usb);
}

bool portal_usb_stop(void)
{
    if (!tx)
        return true;
    if (!ncm_stop())
        return false;
    /* After the USB task stops, this barrier drains all earlier input before
     * removing its netif. Retain the queue on failure so stop can retry. */
    if (dhcp && tcpip_callback_wait(detach, NULL) != ERR_OK)
        return false;
    struct pbuf *p;
    while ((p = usb_output()))
        pbuf_free(p);
    vQueueDelete(tx);
    tx = NULL;
    return true;
}

bool portal_usb_start(void)
{
    if (tx || esp_netif_init() != ESP_OK)
        return false;
    tx = xQueueCreate(4, sizeof(struct pbuf *));
    if (!tx)
        return false;
    if (tcpip_callback_wait(attach, NULL) == ERR_OK && dhcp && ncm_start(usb.hwaddr))
        return true;
    portal_usb_stop();
    return false;
}
