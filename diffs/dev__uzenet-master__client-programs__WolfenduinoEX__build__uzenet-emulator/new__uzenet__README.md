# Portable Uzenet core

These files are copied **without modification** from
`uzenet-master/custom-firmware/src` and `include`. `manifest.json` records the
source paths and SHA-256 digests. Protocol changes belong in the firmware first.

Run `python3 tools/sync_uzenet_core.py` to update, or add `--check` to verify the
copy. Use `--source /path/to/custom-firmware` for a different repository layout.
Normal CUzeBox builds do not require the firmware checkout or ESP SDK.

Platform adapters live outside this directory:

- `cu_esp_un.c`: PA7 qualification, open-drain ACK, UART ownership and batching.
- `cu_esp_un_net.c`: existing AT TLS socket, independent UDP socket, profiles.
- `cu_esp_at.c`: stock AT commands. There is no AT+UN command.

See `docs/uzenet-pa7.md` for build and validation details.
