#include "netprov.h"
#include <WebServer.h>
#include <WiFi.h>
#include "netcfg.h"
#include "logbuf.h"

static WebServer server(80);
static bool started = false;

// Scan cache: the page loads instantly and polls /scan; the first poll kicks an
// async scan (AP+STA so the provisioning hotspot stays up, channel hops may
// briefly stall it), later polls return the cached result.
static bool scanRunning = false;
static String scanJson;  // cached [{"s":ssid,"r":rssi,"e":encrypted},...]
static uint32_t scanAt = 0;

static String jsonEsc(const String &s) {
  String o;
  for (char ch : s) {
    if (ch == '"' || ch == '\\') o += '\\';
    if ((uint8_t)ch < 0x20) continue;
    o += ch;
  }
  return o;
}

static void startScan() {
  if (scanRunning) return;
  WiFi.mode(WIFI_AP_STA);  // AP config survives; STA side only scans
  int16_t n = WiFi.scanNetworks(true /*async*/, false /*hidden*/);
  scanRunning = (n == WIFI_SCAN_RUNNING);
  if (!scanRunning) board_log("netprov: scan start failed %d", n);
}

static void pollScan() {
  if (!scanRunning) return;
  int16_t n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) return;
  scanRunning = false;
  if (n < 0) { board_log("netprov: scan failed %d", n); return; }
  // Dedupe by SSID keeping strongest, sort by RSSI desc (insertion, n is small).
  struct Ap { String ssid; int32_t rssi; bool enc; };
  Ap aps[32];
  int cnt = 0;
  for (int i = 0; i < n; i++) {
    String ssid = WiFi.SSID(i);
    if (!ssid.length()) continue;
    int32_t rssi = WiFi.RSSI(i);
    bool enc = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
    int j = 0;
    while (j < cnt && aps[j].ssid != ssid) j++;
    if (j < cnt) {
      if (rssi > aps[j].rssi) { aps[j].rssi = rssi; aps[j].enc = enc; }
    } else if (cnt < 32) {
      aps[cnt++] = {ssid, rssi, enc};
    }
  }
  WiFi.scanDelete();
  for (int i = 1; i < cnt; i++) {
    Ap t = aps[i];
    int j = i - 1;
    while (j >= 0 && aps[j].rssi < t.rssi) { aps[j + 1] = aps[j]; j--; }
    aps[j + 1] = t;
  }
  String j = "[";
  for (int i = 0; i < cnt; i++) {
    if (i) j += ",";
    j += "{\"s\":\"" + jsonEsc(aps[i].ssid) + "\",\"r\":" + aps[i].rssi +
         ",\"e\":" + (aps[i].enc ? "1" : "0") + "}";
  }
  scanJson = j + "]";
  scanAt = millis();
  board_log("netprov: scan found %d networks", cnt);
}

static const char *kPage =
    "<!doctype html><html lang=zh><head><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>ESP32 Agent 配网</title>"
    "<style>body{font-family:sans-serif;max-width:420px;margin:32px auto;padding:0 16px}"
    "input{width:100%;font-size:18px;padding:8px;box-sizing:border-box}"
    "#list{border:1px solid #ccc;border-radius:8px;overflow:hidden;margin:8px 0}"
    ".ap{display:flex;justify-content:space-between;padding:12px;font-size:17px;cursor:pointer}"
    ".ap+.ap{border-top:1px solid #eee}.ap:active{background:#eef}"
    ".sig{color:#888;font-size:14px}</style></head><body>"
    "<h2>ESP32 Agent 配网</h2>"
    "<p>点选家里 Wi-Fi，输密码保存。板子连上后手机连回家里 Wi-Fi，"
    "屏幕镜像里就会出现 ESP32 Agent。</p>"
    "<div id=list><div class=ap>正在扫描附近 Wi-Fi…</div></div>"
    "<form method=POST action=/save>"
    "<p><label>Wi-Fi 名字<br><input id=ssid name=ssid required></label></p>"
    "<p><label>Wi-Fi 密码<br><input id=pass name=pass type=password></label></p>"
    "<p><button style='font-size:18px;padding:10px 28px'>保存并连接</button></p>"
    "</form><script>"
    "function bars(r){return r>-55?'▂▄▆█':r>-65?'▂▄▆':r>-75?'▂▄':'▂'}"
    "function load(){fetch('/scan').then(r=>r.json()).then(d=>{"
    "if(d.scanning){setTimeout(load,800);return}"
    "var L=document.getElementById('list');L.innerHTML='';"
    "if(!d.aps.length){L.innerHTML='<div class=ap>没扫到，手动填名字</div>';return}"
    "d.aps.forEach(a=>{var div=document.createElement('div');div.className='ap';"
    "var n=document.createElement('span');n.textContent=a.s;"
    "var s=document.createElement('span');s.className='sig';"
    "s.textContent=(a.e?'🔒 ':'')+bars(a.r)+' '+a.r;"
    "div.appendChild(n);div.appendChild(s);"
    "div.onclick=function(){document.getElementById('ssid').value=a.s;"
    "document.getElementById('pass').focus()};"
    "L.appendChild(div)})}).catch(()=>setTimeout(load,1500))}"
    "load();"
    "</script></body></html>";

void netprov_begin() {
  server.on("/", HTTP_GET, [] {
    if (!net_provisioning()) { server.send(403, "text/plain", "not provisioning"); return; }
    server.send(200, "text/html; charset=utf-8", kPage);
    startScan();  // pre-scan while the user reads the page
  });
  server.on("/scan", HTTP_GET, [] {
    if (!net_provisioning()) { server.send(403, "text/plain", "not provisioning"); return; }
    pollScan();
    if (!scanRunning && (!scanJson.length() || millis() - scanAt > 30000)) startScan();
    if (scanJson.length())
      server.send(200, "application/json", "{\"aps\":" + scanJson + "}");
    else
      server.send(200, "application/json", "{\"scanning\":1,\"aps\":[]}");
  });
  server.on("/save", HTTP_POST, [] {
    if (!net_provisioning()) { server.send(403, "text/plain", "not provisioning"); return; }
    String ssid = server.arg("ssid"), pass = server.arg("pass");
    if (!ssid.length() || ssid.length() > 32 || pass.length() > 63) {
      server.send(400, "text/plain; charset=utf-8", "Wi-Fi 名字或密码太长");
      return;
    }
    server.send(200, "text/html; charset=utf-8",
                "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
                "<body style='font-family:sans-serif;max-width:420px;margin:40px auto;padding:0 16px'>"
                "<h2>已保存</h2><p>板子正在连接家里 Wi-Fi。手机连回家里 Wi-Fi 后，"
                "在控制中心-屏幕镜像里选 ESP32 Agent。</p></body>");
    board_log("netprov: provisioning to ssid %s", ssid.c_str());
    scanJson = "";
    net_request(String("{\"mode\":\"sta\",\"ssid\":\"") + jsonEsc(ssid) +
                "\",\"pass\":\"" + jsonEsc(pass) + "\"}");
  });
  server.begin();
  started = true;
}

void netprov_poll() {
  if (!started) return;
  pollScan();
  server.handleClient();
}
