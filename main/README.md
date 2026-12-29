# main: device composition root

app_main() initializes NVS and Recovery, reads Vibe Mode shared Wi-Fi credentials,
starts app_media with a RAM-only credential copy, opens the GSP bundle, attaches
the embedded FreeType font, initializes CO5300/CST9217, starts GSP and screen
mirroring, then creates app_ham.

The composition root contains no page, input, animation or drawing rules and
exports no headers. Private dependencies include app_config, app_display,
app_ham, app_media, Iris, Recovery, Mbed TLS, NVS and logging. Missing Wi-Fi
keeps the UI and Recovery available; bundle/display failure returns with Recovery
RPC active. The controller lives until reboot.
