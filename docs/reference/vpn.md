# VPN

[`sumios/vpn.h`](../../sdk/include/sumios/vpn.h).

**Only for the official app `vpn`, on a system built with VPN.** For any other app the state is `OS_VPN_UNAVAILABLE` and every request returns `false`. The simulator does the same, and plays an invented connection for `vpn`.

## os_vpn_status_t

```c type
typedef struct {
    os_vpn_state_t state;
    char ip[16];
    char login_url[256];
    unsigned peers;
} os_vpn_status_t;
```

`ip` is the address in the VPN. `login_url` is set only in state `OS_VPN_LOGIN`: whoever opens it can add the device to an account, so do not save or log it. `peers` is how many other devices are known.

| `state` | Meaning |
| --- | --- |
| `OS_VPN_UNAVAILABLE` (0) | Not this app, or not in this system |
| `OS_VPN_OFF` (1), `OS_VPN_STARTING` (2), `OS_VPN_STOPPING` (5) | |
| `OS_VPN_LOGIN` (3) | Waits for the user to open `login_url` |
| `OS_VPN_CONNECTED` (4) | |
| `OS_VPN_NO_WIFI` (6), `OS_VPN_NO_MEMORY` (7), `OS_VPN_AUTH_FAILED` (8), `OS_VPN_ERROR` (9) | |
| `OS_VPN_PORTAL` (10) | The Portal is on, and the two cannot run together |
| `OS_VPN_NO_PROFILE` (11), `OS_VPN_INVALID_PROFILE` (12), `OS_VPN_UNSUPPORTED` (13) | The profile on the card is missing, broken, or uses something SumiOS does not have |
| `OS_VPN_DNS_FAILED` (14), `OS_VPN_TIMEOUT` (15) | The server's name was not found, or it did not answer |

## os_vpn_status

```c
void os_vpn_status(os_vpn_status_t *out);
```

Copies the state as it is now.

## os_vpn_start

```c
bool os_vpn_start(os_vpn_mode_t mode);
```

Asks for a connection: `OS_VPN_TAILSCALE` (0), `OS_VPN_WIREGUARD` (1) or `OS_VPN_OPENVPN` (2). `true` means the request was accepted, not that it is connected.

## os_vpn_connect

```c
bool os_vpn_connect(void);
```

The same as `os_vpn_start(OS_VPN_TAILSCALE)`. Kept for apps from before there were other modes.

## os_vpn_mode

```c
os_vpn_mode_t os_vpn_mode(void);
```

Returns the mode last chosen. For an app that may not use the VPN it is `OS_VPN_TAILSCALE`.

## os_vpn_disconnect

```c
bool os_vpn_disconnect(void);
```

Asks for the connection to end.

## os_vpn_forget

```c
bool os_vpn_forget(void);
```

Asks to forget the login, so that the next connection needs a new one.
