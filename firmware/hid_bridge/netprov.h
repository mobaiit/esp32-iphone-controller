#pragma once
// Wi-Fi provisioning web page, served only while the board is its own
// hotspot (net_mode() == "ap"). The phone joins the hotspot, opens
// http://192.168.4.1 and submits the home Wi-Fi; that goes through the
// upstream net_request() path (same as the app's BLE net write).
void netprov_begin();
void netprov_poll();  // call from loop()
