"""Local macOS VPN status and explicitly enabled controls."""
import hashlib
import hmac
import json
from pathlib import Path
import re
import secrets
from socket import create_connection
import ssl
import subprocess
import threading

APP = Path("/Applications/Tailscale.app")
CLI = APP / "Contents/MacOS/Tailscale"
SCUTIL = ("/usr/sbin/scutil", "--nc")
SERVICE = re.compile(
    r'\s*(\*?)\s*\(([^)]+)\)\s+'
    r'([\da-fA-F]{8}(?:-[\da-fA-F]{4}){3}-[\da-fA-F]{12})\s+'
    r'(VPN|IPSec|PPP)\s+(?:\(([^)]*)\)\s+)?"([^"]+)"\s+\[([^\]]+)\]\s*'
)


def run(*argv):
    return subprocess.run(argv, check=True, timeout=5, stdin=subprocess.DEVNULL,
                          stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                          env={"LC_ALL": "C", "TAILSCALE_BE_CLI": "1"}).stdout.decode()


def tail_state():
    try:
        data = json.loads(run(str(CLI), "status", "--json", "--peers=false"))
        return {"Running": "connected", "Starting": "connecting", "Stopped": "disconnected",
                "NeedsLogin": "login", "NeedsMachineAuth": "login"}.get(data["BackendState"])
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError):
        return None


class VPN:
    def __init__(self, control, endpoint):
        self.control = control
        self.endpoint = endpoint
        self.token = secrets.token_hex(32)
        self.secret = secrets.token_bytes()
        self.lock = threading.Lock()

    def profiles(self):
        installed = CLI.is_file()
        tail = dict(id="tailscale", name="Tailscale", state="unknown" if installed else "unavailable",
                    actions=["open"] if installed and self.control else [])
        profiles = [tail]
        commands = {}
        try:
            lines = run(*SCUTIL, "list").splitlines()
        except (OSError, ValueError, subprocess.SubprocessError):
            lines = []
        for line in lines:
            match = SERVICE.fullmatch(line)
            if not match:
                continue
            enabled, state, uuid, kind, subtype, name, detail = match.groups()
            state = state.lower()
            if state not in ("connected", "disconnected", "connecting", "disconnecting"):
                state = "unknown"
            if "tailscale" in (str(subtype) + detail + name).lower():
                tail["state"] = state
                continue
            if kind == "PPP" and "l2tp" not in detail.lower():
                continue
            # Bind the UI handle to this server and the observed service identity.
            handle = hmac.new(self.secret, (uuid + name).encode(), hashlib.sha256).hexdigest()
            actions = []
            if enabled and self.control and state in ("connected", "disconnected"):
                action = "disconnect" if state == "connected" else "connect"
                actions.append(action)
                commands[handle, action] = (*SCUTIL, "stop" if action == "disconnect" else "start", uuid)
            profiles.append(dict(id=handle, name=name, state=state, actions=actions))
        if installed:
            tail["state"] = tail_state() or tail["state"]
        if tail["actions"]:
            commands["tailscale", "open"] = ("/usr/bin/open", str(APP))
        return profiles, commands

    def status(self):
        profiles, _ = self.profiles()
        return dict(token=self.token, control=self.control, probe=bool(self.endpoint), profiles=profiles)

    def act(self, handle, action):
        # Re-enumerate under lock so stale buttons cannot target a removed service.
        _, commands = self.profiles()
        command = commands.get((handle, action))
        if command is None:
            return False
        run(*command)
        return True

    def probe(self):
        host, port = self.endpoint
        try:
            context = ssl.create_default_context()
            with create_connection((host, port), timeout=5) as raw:
                with context.wrap_socket(raw, server_hostname=host):
                    return True
        except OSError:
            return False
