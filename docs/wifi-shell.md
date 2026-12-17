# Wi-Fi control for dashboard shells

The dashboard owns the Wi-Fi list, controller navigation, connection states and retry flow. The platform owns the radio, authentication, regional policy and storage of derived keys. Games continue to use net_info for link information.

Include pinstant/pin_wifi.h and request the optional WFI1 table from the shell entry point.

```c
const struct pin_wifi_api *wifi = boot && boot->get_abi
    ? (const struct pin_wifi_api *)boot->get_abi(PIN_WIFI_ABI, sizeof *wifi)
    : NULL;
```

Check the boot structure size before using get_abi on older systems. Check the returned major, size and callbacks. If absent, use sys_open_page(PIN_SYSPAGE_WIFI) where available. Embedded dashboards can pass the same table directly to ui_wifi_bind. Its lifetime must cover the shell.

1. Read status. A connected radio supplies an SSID and RSSI. The IPv4 address may be empty while DHCP runs.
2. Call scan on an idle radio. Continue polling events and status until scanning ends. Implementations may complete the operation inside the call.
3. Copy the available access points with get. The dashboard takes up to 32 entries. Do not use result indices after a new scan.
4. Call join with a saved key request (NULL), an empty string for an open network or a printable ASCII passphrase of 8 to 63 bytes. Erase temporary copies on return. Never log passwords. Poll for UP or a return to IDLE. A successful submission alone does not establish connectivity.
5. Call leave to disconnect. Back closes the page and preserves an active connection.

The Pi binds WFI1 through the shell ABI and uses OSK1 for text input. Advanced Wi-Fi settings retains country, power and saved-network management. The PS101 binds WFI1 directly and renders the same keyboard core with handheld controls. Its 2.4 GHz provider accepts visible ASCII SSIDs and WPA2 Personal. Local joins last for the session. Pairing developer tools still requires USB provisioning.

The dashboard host harness runs the mock provider with UI_HOST_WIFI=1. It covers asynchronous scanning, unsupported security, cancellation, short input, saved-key failure, retry, disconnect and Back. Keep the freestanding kernel and dashboard copies of pin_wifi.h identical to this SDK header.
