/* One private IPv4 link. No default route, IP forwarding, fragments or
 * DNS proxy. All received lengths include the headers at this layer. */
#include "internal.h"

static const uint8_t broadcast[] = {255,255,255,255,255,255};
static const uint8_t group[] = {1,0,0x5e,0,0,0xfb};

static unsigned checksum(const uint8_t *p, unsigned size, unsigned sum)
{
    while (size >= 2) {
        sum += be16(p);
        p += 2;
        size -= 2;
    }
    if (size)
        sum += *p << 8;
    while (sum >> 16)
        sum = (sum & 65535) + (sum >> 16);
    return sum ^ 65535;
}

static unsigned pseudo(uint32_t src, uint32_t dst, unsigned protocol, unsigned size)
{
    return (src >> 16) + (src & 65535) + (dst >> 16) + (dst & 65535) + protocol + size;
}

static unsigned frame(s3_net_t *net, uint8_t *out, const uint8_t dst[6], unsigned type,
                      unsigned len)
{
    memcpy(out, dst, 6);
    memcpy(out + 6, net->mac, 6);
    put16(out + 12, type);
    if (len < 46)
        memset(out + 14 + len, 0, 46 - len);
    return len < 46 ? 60 : len + 14;
}

static unsigned arp(s3_net_t *net, const uint8_t *p, unsigned len, uint8_t *out)
{
    if (len < 28 || memcmp(p, "\0\1\10\0\6\4\0\1", 8) || memcmp(p + 8, net->peer, 6) ||
        (be32(p + 14) && be32(p + 14) != USB_PEER) || be32(p + 24) != USB_ADDRESS)
        return 0;
    uint8_t *a = out + 14;
    memcpy(a, p, 7);
    a[7] = 2;
    memcpy(a + 8, net->mac, 6);
    put32(a + 14, USB_ADDRESS);
    memcpy(a + 18, p + 8, 10);
    return frame(net, out, net->peer, 0x806, 28);
}

static unsigned ip(s3_net_t *net, uint8_t *out, uint32_t dst, unsigned proto, unsigned len)
{
    uint8_t *p = out + 14, *payload = p + 20;
    memset(p, 0, 20);
    p[0] = 0x45;
    put16(p + 2, 20 + len);
    put16(p + 4, net->serial++);
    p[8] = 255;
    p[9] = proto;
    put32(p + 12, USB_ADDRESS);
    put32(p + 16, dst);
    put16(p + 10, checksum(p, 20, 0));
    if (proto == 17 || proto == 6) {
        unsigned sum = checksum(payload, len, pseudo(USB_ADDRESS, dst, proto, len));
        put16(payload + (proto == 17 ? 6 : 16), !sum && proto == 17 ? 65535 : sum);
    }
    const uint8_t *mac = dst == UINT32_MAX ? broadcast : dst == PORTAL_MDNS_GROUP ? group : net->peer;
    return frame(net, out, mac, 0x800, len + 20);
}

static unsigned udp(s3_net_t *net, uint8_t *out, uint32_t dst, unsigned from, unsigned to,
                    unsigned size)
{
    uint8_t *u = out + 34;
    put16(u, from);
    put16(u + 2, to);
    put16(u + 4, size + 8);
    put16(u + 6, 0);
    return ip(net, out, dst, 17, size + 8);
}

static unsigned mdns(s3_net_t *net, uint8_t *out, const portal_mdns_packet_t *answer)
{
    if (answer->address != PORTAL_MDNS_GROUP && answer->address != USB_PEER)
        return 0;
    memcpy(out + 42, answer->data, answer->size);
    return udp(net, out, answer->address, PORTAL_MDNS_PORT, answer->port, answer->size);
}

static unsigned datagram(s3_net_t *net, uint32_t src, uint32_t dst, const uint8_t *p,
                         unsigned len, uint8_t *out)
{
    if (len < 8 || be16(p + 4) != len ||
        (be16(p + 6) && checksum(p, len, pseudo(src, dst, 17, len))))
        return 0;
    unsigned from = be16(p), to = be16(p + 2);
    p += 8;
    len -= 8;
    if (to == 67 && from == 68 && dst != PORTAL_MDNS_GROUP && len >= 240 &&
        len <= USB_DHCP_LIMIT && !memcmp(p + 28, net->peer, 6)) {
        uint8_t *reply = out + 42;
        memcpy(reply, p, len);
        if (usb_dhcp(reply, len))
            return udp(net, out, UINT32_MAX, 67, 68, USB_DHCP_REPLY);
    } else if (src == USB_PEER && to == PORTAL_MDNS_PORT && from &&
               (dst == PORTAL_MDNS_GROUP || dst == USB_ADDRESS)) {
        portal_mdns_packet_t answer;
        if (portal_mdns_receive(&net->dns, p, len, src, from, &answer))
            return mdns(net, out, &answer);
    }
    return 0;
}

static unsigned input(s3_net_t *net, const uint8_t *in, unsigned size, uint8_t *out)
{
    if (size < 14 || size > NCM_FRAME || memcmp(in + 6, net->peer, 6) ||
        (memcmp(in, net->mac, 6) && memcmp(in, broadcast, 6) && memcmp(in, group, 6)))
        return 0;
    const uint8_t *p = in + 14;
    if (be16(in + 12) == 0x806)
        return arp(net, p, size - 14, out);
    if (be16(in + 12) != 0x800 || size < 34 || p[0] != 0x45 || !p[8] ||
        (be16(p + 6) & 0xbfff) || checksum(p, 20, 0))
        return 0;
    unsigned len = be16(p + 2);
    uint32_t src = be32(p + 12), dst = be32(p + 16);
    if (len < 20 || len > size - 14 || (src && src != USB_PEER) ||
        (dst != USB_ADDRESS && dst != UINT32_MAX && dst != USB_PEER + 1 &&
         dst != PORTAL_MDNS_GROUP))
        return 0;
    unsigned proto = p[9];
    len -= 20;
    p += 20;
    if (proto == 17)
        return datagram(net, src, dst, p, len, out);
    if (src != USB_PEER || dst != USB_ADDRESS || memcmp(in, net->mac, 6))
        return 0;
    if (proto == 1 && len >= 8 && be16(p) == 0x800 && !checksum(p, len, 0)) {
        uint8_t *echo = out + 34;
        memset(echo, 0, 4);
        memcpy(echo + 4, p + 4, len - 4);
        put16(echo + 2, checksum(echo, len, 0));
        return ip(net, out, src, 1, len);
    }
    if (proto == 6 && len >= 20 && !checksum(p, len, pseudo(src, dst, 6, len))) {
        unsigned count = tcp_input(net, p, len, out + 34);
        if (count)
            return ip(net, out, src, 6, count);
    }
    return 0;
}

unsigned net_step(s3_net_t *net, const uint8_t *in, unsigned size, uint8_t *out)
{
    if (size) {
        unsigned length = input(net, in, size, out);
        if (length)
            return length;
    }
    unsigned count = tcp_tick(net, out + 34);
    if (count)
        return ip(net, out, USB_PEER, 6, count);
    uint32_t elapsed = net->now - net->last_dns;
    net->last_dns = net->now;
    portal_mdns_packet_t answer;
    return portal_mdns_time(&net->dns, elapsed, &answer) ? mdns(net, out, &answer) : 0;
}
