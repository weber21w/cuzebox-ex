#!/usr/bin/env python3
"""Small standard-library client for the CUzeboxEX localhost command API."""

from __future__ import annotations

import json
import socket
import time
from typing import Any, Dict, List


class CUzeboxEXApi:
    def __init__(self, host: str = "127.0.0.1", port: int = 24680, timeout: float = 5.0):
        self.host = host
        self.port = port
        self.timeout = timeout
        self.sock: socket.socket | None = None
        self.hello: Dict[str, Any] | None = None

    def connect(self) -> None:
        if self.sock is not None:
            return
        self.sock = socket.create_connection((self.host, self.port), timeout=self.timeout)
        self.sock.settimeout(self.timeout)
        self.hello = self._recv_json()

    def close(self) -> None:
        if self.sock is not None:
            self.sock.close()
            self.sock = None

    def _recv_line(self) -> str:
        if self.sock is None:
            raise RuntimeError("API socket not connected")
        chunks: List[bytes] = []
        while True:
            ch = self.sock.recv(1)
            if not ch:
                raise RuntimeError("API connection closed")
            if ch == b"\n":
                break
            chunks.append(ch)
        return b"".join(chunks).decode("utf-8", errors="replace").strip()

    def _recv_json(self) -> Dict[str, Any]:
        line = self._recv_line()
        if not line:
            return {}
        return json.loads(line)

    def command(self, text: str) -> Dict[str, Any]:
        if self.sock is None:
            self.connect()
        assert self.sock is not None
        self.sock.sendall(text.encode("utf-8") + b"\n")
        return self._recv_json()

    def wait_ready(self, timeout: float = 10.0) -> Dict[str, Any]:
        deadline = time.time() + timeout
        last_err: Exception | None = None
        while time.time() < deadline:
            try:
                self.close()
                self.connect()
                return self.hello or {}
            except Exception as exc:  # noqa: BLE001
                last_err = exc
                time.sleep(0.1)
        raise RuntimeError(f"API did not become ready: {last_err}")

    def get_state(self) -> Dict[str, Any]:
        return self.command("GET_STATE")

    def wait_run_complete(self, timeout: float = 10.0) -> Dict[str, Any]:
        deadline = time.time() + timeout
        state = self.get_state()
        while time.time() < deadline:
            remaining = int(state.get("run_frames_remaining", 0))
            paused = int(state.get("paused", 0)) != 0
            if remaining == 0 and paused:
                return state
            time.sleep(0.01)
            state = self.get_state()
        raise RuntimeError("Timed out waiting for RUN_FRAMES to complete")

    def read_audio_capture(self, kind: str = "SOURCE") -> List[int]:
        """Every sample of the current AUDIO_CAPTURE, paged in HEX.

        SOURCE: unsigned 8-bit guest DAC samples. OUTPUT: signed 16-bit
        host samples, interleaved left, right.
        """
        kind = kind.upper()
        out: List[int] = []
        pos = 0
        while True:
            reply = self.command(f"AUDIO_CAPTURE READ {kind} {pos} 0 HEX")
            if not reply.get("ok"):
                raise RuntimeError(reply.get("error", "AUDIO_CAPTURE READ failed"))
            if reply["count"] == 0:
                return out
            data = bytes.fromhex(reply["data"])
            if kind == "SOURCE":
                out.extend(data)
            else:
                out.extend(int.from_bytes(data[i:i + 2], "little", signed=True) for i in range(0, len(data), 2))
            pos = reply["next"]

    def read_audio_capture_frames(self) -> List[List[int]]:
        """[frame, source_start, source_count, output_start, source_rate] rows."""
        rows: List[List[int]] = []
        pos = 0
        while True:
            reply = self.command(f"AUDIO_CAPTURE FRAMES {pos}")
            if not reply.get("ok") or reply["count"] == 0:
                return rows
            rows.extend(reply["frames"])
            pos = reply["next"]

    def capture_audio(self, frames: int, kind: str = "SOURCE", timeout: float = 120.0) -> List[int]:
        """Run `frames` frames from a pause and return every sample they made.

        kind is SOURCE, OUTPUT or BOTH (BOTH returns the source samples; read
        OUTPUT afterwards with read_audio_capture). Leaves the emulator paused
        and the capture stopped but readable until AUDIO_CAPTURE CLEAR.
        """
        seconds = max(1, min(600, int(frames / 59.94) + 2))
        self.command("PAUSE")
        reply = self.command(f"AUDIO_CAPTURE START {kind.upper()} {seconds}")
        if not reply.get("ok"):
            raise RuntimeError(reply.get("error", "AUDIO_CAPTURE START failed"))
        self.command(f"RUN_FRAMES {int(frames)}")
        self.wait_run_complete(timeout)
        self.command("AUDIO_CAPTURE STOP")
        return self.read_audio_capture("OUTPUT" if kind.upper() == "OUTPUT" else "SOURCE")


# Earlier name, kept for existing scripts.
CUzeBoxApi = CUzeboxEXApi
