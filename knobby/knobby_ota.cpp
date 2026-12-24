/* Over-the-Air (OTA) Firmware Updater + GitHub Update Checker for Knobby (K518 & K718).
 * Supports:
 *   1) Automatic background check of a GitHub-hosted manifest.json when Wi-Fi connects
 *   2) 1-tap HTTPS pull-OTA install directly from GitHub Releases (follows 302 redirects)
 *   3) Local HTTP push-OTA server at http://<IP>/ (browser upload or PowerShell curl)
 * Zero external libraries — uses built-in ESP32 Arduino Core WebServer, HTTPClient, Update. */

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <Update.h>
#include <esp_heap_caps.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include "board_detect.h"
#include "ota_config.h"
#include "knobby_ota.h"
#include "knobby_scryfall.h"

static portMUX_TYPE ota_mux = portMUX_INITIALIZER_UNLOCKED;

static WebServer *ota_server = NULL;
static bool ota_active = false;
static bool ota_reboot_pending = false;
static uint32_t ota_reboot_at_ms = 0;
static volatile int ota_progress_pct = 0;
static size_t ota_total_written = 0;
static size_t ota_expected_size = 0;
static char ota_status_text[64] = "Idle";

/* GitHub manifest check & pull-OTA state */
static volatile bool ota_auto_checked_this_boot = false;
static volatile bool ota_checking = false;
static volatile bool ota_pull_busy = false;
static volatile bool ota_has_update = false;
static int  ota_remote_version = 0;
static char ota_remote_label[24] = "";
static char ota_remote_notes[64] = "";
static char ota_remote_bin_url[256] = "";

static void set_ota_status(const char *msg)
{
    portENTER_CRITICAL(&ota_mux);
    snprintf(ota_status_text, sizeof(ota_status_text), "%s", msg ? msg : "");
    portEXIT_CRITICAL(&ota_mux);
}

const char *knobby_ota_get_board_name(void)
{
    return (board != NULL && board->name != NULL) ? board->name : "ESP32-S3";
}

bool knobby_ota_has_manifest_url(void)
{
    return (KNOBBY_OTA_MANIFEST_URL[0] != '\0');
}

/* ---------- Minimal JSON helpers for manifest.json ---------- */

static bool ota_json_str(const char *json, const char *key, char *out, size_t out_sz)
{
    char pat[40];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return false;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == ':' || *p == '\r' || *p == '\n') p++;
    if (*p != '"') return false;
    p++;
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < out_sz) {
        if (*p == '\\' && *(p + 1)) p++;
        out[i++] = *p++;
    }
    out[i] = '\0';
    return i > 0;
}

static bool ota_json_int(const char *json, const char *key, int *out_val)
{
    char pat[40];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return false;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == ':' || *p == '\r' || *p == '\n') p++;
    if (*p < '0' || *p > '9') return false;
    *out_val = atoi(p);
    return true;
}

/* ---------- Background GitHub Manifest Check Task (Core 0) ---------- */

static void ota_check_task(void *param)
{
    (void)param;
    String cur_url = String(KNOBBY_OTA_MANIFEST_URL);
    bool ok = false;
    char body[1024];
    size_t body_len = 0;

    if (WiFi.status() == WL_CONNECTED && cur_url.length() > 8) {
        WiFi.setSleep(false);
        for (int hop = 0; hop < 4; hop++) {
            int code = -1;
            String loc = "";
            for (int attempt = 0; attempt < 3; attempt++) {
                if (attempt > 0) vTaskDelay(pdMS_TO_TICKS(600 * attempt));
                WiFiClientSecure *client = new WiFiClientSecure();
                if (!client) break;
                client->setInsecure();
                client->setHandshakeTimeout(20);
                client->setTimeout(15);

                HTTPClient http;
                http.useHTTP10(true);
                http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
                http.setTimeout(15000);
                http.setUserAgent("RotaryLifeCounterOTA/1.0");
                const char *hdrs[] = {"Location"};
                http.collectHeaders(hdrs, 1);

                if (!http.begin(*client, cur_url)) {
                    http.end();
                    client->stop();
                    delete client;
                    continue;
                }

                code = http.GET();
                if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
                    loc = http.header("Location");
                    if (loc.length() == 0) loc = http.getLocation();
                    http.end();
                    client->stop();
                    delete client;
                    break;
                }
                if (code == 200) {
                    WiFiClient *stream = http.getStreamPtr();
                    if (stream) {
                        uint32_t t0 = millis();
                        while ((http.connected() || stream->available() > 0) &&
                               body_len + 1 < sizeof(body) && (millis() - t0) < 8000UL) {
                            int avail = stream->available();
                            if (avail > 0) {
                                size_t room = sizeof(body) - 1 - body_len;
                                size_t take = ((size_t)avail < room) ? (size_t)avail : room;
                                int n = stream->readBytes((uint8_t *)(body + body_len), take);
                                if (n > 0) body_len += (size_t)n;
                            } else {
                                vTaskDelay(pdMS_TO_TICKS(10));
                            }
                        }
                        body[body_len] = '\0';
                        ok = (body_len > 10);
                    }
                    http.end();
                    client->stop();
                    delete client;
                    break;
                }
                http.end();
                client->stop();
                delete client;
                if (code >= 400) break; /* real HTTP error, don't retry */
            }
            if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
                if (loc.length() == 0) break;
                cur_url = loc;
                vTaskDelay(pdMS_TO_TICKS(150));
                continue;
            }
            break;
        }
    }

    if (ok) {
        int rver = 0;
        char rlbl[24] = "";
        char rnotes[64] = "";
        char rurl[256] = "";
        if (ota_json_int(body, "version", &rver) &&
            ota_json_str(body, "bin_url", rurl, sizeof(rurl))) {
            if (!ota_json_str(body, "label", rlbl, sizeof(rlbl))) {
                snprintf(rlbl, sizeof(rlbl), "v%d", rver);
            }
            ota_json_str(body, "notes", rnotes, sizeof(rnotes));

            portENTER_CRITICAL(&ota_mux);
            ota_remote_version = rver;
            snprintf(ota_remote_label, sizeof(ota_remote_label), "%s", rlbl);
            snprintf(ota_remote_notes, sizeof(ota_remote_notes), "%s", rnotes);
            snprintf(ota_remote_bin_url, sizeof(ota_remote_bin_url), "%s", rurl);
            ota_has_update = (rver > KNOBBY_FW_VERSION_NUM);
            portEXIT_CRITICAL(&ota_mux);

            if (rver > KNOBBY_FW_VERSION_NUM) {
                char msg[64];
                snprintf(msg, sizeof(msg), "Update %s available!", rlbl);
                set_ota_status(msg);
                Serial.printf("[OTA] Update available: %s (%s)\n", rlbl, rurl);
            } else {
                set_ota_status("Up to date (" KNOBBY_FW_VERSION ")");
                Serial.printf("[OTA] Up to date (remote=%d, local=%d)\n",
                              rver, KNOBBY_FW_VERSION_NUM);
            }
        } else {
            set_ota_status("Invalid manifest.json");
        }
    } else {
        set_ota_status("Check failed (offline?)");
    }

    ota_checking = false;
    vTaskDelete(NULL);
}

/* ---------- Background 1-Tap HTTPS Pull-OTA Install Task (Core 0) ---------- */

static void ota_pull_task(void *param)
{
    (void)param;
    char url_copy[256];
    portENTER_CRITICAL(&ota_mux);
    snprintf(url_copy, sizeof(url_copy), "%s", ota_remote_bin_url);
    portEXIT_CRITICAL(&ota_mux);

    String cur_url = String(url_copy);
    bool success = false;
    ota_progress_pct = 0;
    set_ota_status("Connecting to GitHub...");

    if (WiFi.status() == WL_CONNECTED && cur_url.length() > 8) {
        WiFi.setSleep(false);
        for (int hop = 0; hop < 5; hop++) {
            WiFiClientSecure *client = NULL;
            HTTPClient http;
            int code = -1;
            String loc = "";
            bool got_200 = false;

            for (int attempt = 0; attempt < 3; attempt++) {
                if (attempt > 0) {
                    char rmsg[48];
                    snprintf(rmsg, sizeof(rmsg), "Retrying GitHub (%d/3)...", attempt + 1);
                    set_ota_status(rmsg);
                    vTaskDelay(pdMS_TO_TICKS(700 * attempt));
                }
                client = new WiFiClientSecure();
                if (!client) {
                    set_ota_status("TLS alloc failed");
                    break;
                }
                client->setInsecure();
                client->setHandshakeTimeout(20);
                client->setTimeout(25);

                http.useHTTP10(true);
                http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
                http.setTimeout(25000);
                http.setUserAgent("RotaryLifeCounterOTA/1.0");
                const char *hdrs[] = {"Location"};
                http.collectHeaders(hdrs, 1);

                if (!http.begin(*client, cur_url)) {
                    http.end();
                    client->stop();
                    delete client;
                    client = NULL;
                    continue;
                }

                code = http.GET();
                if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
                    loc = http.header("Location");
                    if (loc.length() == 0) loc = http.getLocation();
                    http.end();
                    client->stop();
                    delete client;
                    client = NULL;
                    break;
                }
                if (code == 200) {
                    got_200 = true;
                    break;
                }
                http.end();
                client->stop();
                delete client;
                client = NULL;
                if (code >= 400) break; /* real HTTP error, don't retry */
            }

            if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
                if (loc.length() == 0) {
                    set_ota_status("Bad redirect");
                    break;
                }
                cur_url = loc;
                vTaskDelay(pdMS_TO_TICKS(150));
                continue;
            }

            if (!got_200 || !client) {
                char msg[48];
                snprintf(msg, sizeof(msg), "Download HTTP %d", code);
                set_ota_status(msg);
                break;
            }

            int content_len = http.getSize();
            size_t begin_sz = (content_len > 0) ? (size_t)content_len : UPDATE_SIZE_UNKNOWN;
            if (!Update.begin(begin_sz, U_FLASH)) {
                set_ota_status("Flash begin failed");
                http.end();
                client->stop();
                delete client;
                break;
            }

            WiFiClient *stream = http.getStreamPtr();
            uint8_t *chunk_buf = (uint8_t *)heap_caps_malloc(4096, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (!chunk_buf) {
                Update.abort();
                set_ota_status("Out of PSRAM");
                http.end();
                client->stop();
                delete client;
                break;
            }

            size_t written_total = 0;
            uint32_t last_rx = millis();
            bool stream_err = false;
            set_ota_status("Downloading 0%...");

            while ((http.connected() || stream->available() > 0) &&
                   (content_len < 0 || (int)written_total < content_len)) {
                int avail = stream->available();
                if (avail > 0) {
                    size_t take = ((size_t)avail > 4096U) ? 4096U : (size_t)avail;
                    int n = stream->readBytes(chunk_buf, take);
                    if (n > 0) {
                        if (Update.write(chunk_buf, (size_t)n) != (size_t)n) {
                            stream_err = true;
                            set_ota_status("Flash write error");
                            break;
                        }
                        written_total += (size_t)n;
                        last_rx = millis();
                        if (content_len > 0) {
                            int pct = (int)((written_total * 100ULL) / (size_t)content_len);
                            if (pct > 99) pct = 99;
                            ota_progress_pct = pct;
                            char msg[40];
                            snprintf(msg, sizeof(msg), "Updating %d%%...", pct);
                            set_ota_status(msg);
                        }
                    }
                } else {
                    if ((millis() - last_rx) > 20000UL) {
                        stream_err = true;
                        set_ota_status("Download timed out");
                        break;
                    }
                    vTaskDelay(pdMS_TO_TICKS(5));
                }
            }

            heap_caps_free(chunk_buf);
            http.end();
            client->stop();
            delete client;

            if (!stream_err && Update.end(true)) {
                ota_progress_pct = 100;
                set_ota_status("Done! Rebooting...");
                success = true;
                ota_reboot_pending = true;
                ota_reboot_at_ms = millis() + 800UL;
            } else if (!stream_err) {
                Update.abort();
                set_ota_status("Verify failed");
            } else {
                Update.abort();
            }
            break;
        }
    } else {
        set_ota_status("Connect Wi-Fi first");
    }

    if (!success) {
        ota_pull_busy = false;
    }
    vTaskDelete(NULL);
}

void knobby_ota_check_now(void)
{
    if (!knobby_ota_has_manifest_url()) {
        set_ota_status("Set URL in ota_config.h");
        return;
    }
    if (ota_checking || ota_pull_busy) return;
    if (WiFi.status() != WL_CONNECTED) {
        set_ota_status("Connect Wi-Fi first");
        return;
    }
    ota_checking = true;
    ota_auto_checked_this_boot = true;
    set_ota_status("Checking GitHub...");
    if (xTaskCreatePinnedToCore(ota_check_task, "ota_chk", 12288, NULL, 1, NULL, 0) != pdPASS) {
        ota_checking = false;
        set_ota_status("Check task failed");
    }
}

void knobby_ota_maybe_auto_check(void)
{
    if (ota_auto_checked_this_boot) return;
    if (!knobby_ota_has_manifest_url()) return;
    if (WiFi.status() != WL_CONNECTED) return;
    if (knobby_scryfall_busy()) return;
    knobby_ota_check_now();
}

bool knobby_ota_is_checking(void)
{
    return ota_checking;
}

bool knobby_ota_update_available(void)
{
    return ota_has_update;
}

bool knobby_ota_start_pull_install(void)
{
    if (ota_pull_busy || !ota_has_update) return false;
    if (WiFi.status() != WL_CONNECTED) {
        set_ota_status("Connect Wi-Fi first");
        return false;
    }
    ota_pull_busy = true;
    if (xTaskCreatePinnedToCore(ota_pull_task, "ota_pull", 12288, NULL, 1, NULL, 0) != pdPASS) {
        ota_pull_busy = false;
        set_ota_status("Update task failed");
        return false;
    }
    return true;
}

bool knobby_ota_is_pull_installing(void)
{
    return ota_pull_busy;
}

void knobby_ota_get_remote_label(char *buf, size_t buf_sz)
{
    if (!buf || buf_sz == 0) return;
    portENTER_CRITICAL(&ota_mux);
    snprintf(buf, buf_sz, "%s", ota_remote_label);
    portEXIT_CRITICAL(&ota_mux);
}

void knobby_ota_get_remote_notes(char *buf, size_t buf_sz)
{
    if (!buf || buf_sz == 0) return;
    portENTER_CRITICAL(&ota_mux);
    snprintf(buf, buf_sz, "%s", ota_remote_notes);
    portEXIT_CRITICAL(&ota_mux);
}

/* ---------- Local HTTP Push-OTA Server (http://<IP>/) ---------- */

static void handle_ota_root(void)
{
    if (!ota_server) return;
    const char *bname = knobby_ota_get_board_name();
    String html = F(
        "<!DOCTYPE html><html><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>Rotary Life Counter Wi-Fi Update</title>"
        "<style>"
        "body{margin:0;padding:24px;font-family:system-ui,-apple-system,sans-serif;"
        "background:#081226;color:#e8f4ff;display:flex;justify-content:center;}"
        ".card{max-width:420px;width:100%;background:#0e1f3d;border:1px solid #4fd1ff;"
        "border-radius:14px;padding:22px;box-shadow:0 8px 30px rgba(0,0,0,.45);}"
        "h1{margin:0 0 6px;font-size:22px;color:#4fd1ff;}"
        ".meta{font-size:13px;color:#9cc4e4;margin-bottom:18px;}"
        "input[type=file]{width:100%;margin:12px 0;color:#e8f4ff;}"
        "button{width:100%;padding:12px;border:0;border-radius:8px;background:#4fd1ff;"
        "color:#061224;font-weight:700;font-size:15px;cursor:pointer;}"
        "button:disabled{opacity:.5;cursor:not-allowed;}"
        ".bar{height:10px;background:#162c52;border-radius:6px;overflow:hidden;margin-top:16px;}"
        ".fill{height:100%;width:0%;background:#4fd1ff;transition:width .15s;}"
        "#msg{margin-top:12px;font-size:13px;min-height:20px;color:#cde8ff;}"
        "</style></head><body><div class='card'>"
        "<h1>Rotary Life Counter</h1>"
        "<div class='meta'>Firmware " KNOBBY_FW_VERSION " &bull; Board: ");
    html += bname;
    html += F(
        "</div>"
        "<form id='f'><input id='file' type='file' name='firmware' accept='.bin' required>"
        "<button id='btn' type='submit'>Upload &amp; Flash .bin</button></form>"
        "<div class='bar'><div id='fill' class='fill'></div></div>"
        "<div id='msg'>Select rotary-life-counter.bin to flash over Wi-Fi.</div>"
        "<script>"
        "document.getElementById('f').onsubmit=function(e){"
        "e.preventDefault();var f=document.getElementById('file').files[0];if(!f)return;"
        "var btn=document.getElementById('btn'),msg=document.getElementById('msg'),"
        "fill=document.getElementById('fill');btn.disabled=true;msg.textContent='Uploading...';"
        "var fd=new FormData();fd.append('firmware',f);"
        "var xhr=new XMLHttpRequest();xhr.open('POST','/update?size='+f.size,true);"
        "xhr.upload.onprogress=function(ev){if(ev.lengthComputable){"
        "var p=Math.round(ev.loaded*100/ev.total);fill.style.width=p+'%';"
        "msg.textContent='Flashing '+p+'%...';}};"
        "xhr.onload=function(){if(xhr.status===200){fill.style.width='100%';"
        "msg.textContent='Success! Knob is rebooting...';}else{"
        "msg.textContent='Error: '+xhr.responseText;btn.disabled=false;}};"
        "xhr.onerror=function(){msg.textContent='Upload failed.';btn.disabled=false;};"
        "xhr.send(fd);};"
        "</script></div></body></html>");
    ota_server->send(200, "text/html", html);
}

static void handle_ota_upload_done(void)
{
    if (!ota_server) return;
    if (Update.hasError()) {
        String err = String("Update failed: ") + Update.errorString();
        set_ota_status("Flash failed!");
        ota_server->send(500, "text/plain", err);
    } else {
        ota_progress_pct = 100;
        set_ota_status("Done! Rebooting...");
        ota_server->send(200, "text/plain", "OK - Rebooting");
        ota_reboot_pending = true;
        ota_reboot_at_ms = millis() + 700UL;
    }
}

static void handle_ota_upload_chunk(void)
{
    if (!ota_server) return;
    HTTPUpload &upload = ota_server->upload();

    if (upload.status == UPLOAD_FILE_START) {
        ota_total_written = 0;
        ota_progress_pct = 0;
        ota_expected_size = 0;
        if (ota_server->hasArg("size")) {
            ota_expected_size = (size_t)ota_server->arg("size").toInt();
        }
        set_ota_status("Flashing 0%...");
        size_t begin_sz = (ota_expected_size > 0) ? ota_expected_size : UPDATE_SIZE_UNKNOWN;
        if (!Update.begin(begin_sz, U_FLASH)) {
            set_ota_status("OTA begin failed");
        }
    } else if (upload.status == UPLOAD_FILE_WRITE) {
        if (!Update.hasError()) {
            size_t written = Update.write(upload.buf, upload.currentSize);
            if (written != upload.currentSize) {
                set_ota_status("Flash write error");
            } else {
                ota_total_written += written;
                if (ota_expected_size > 0) {
                    int pct = (int)((ota_total_written * 100ULL) / ota_expected_size);
                    if (pct > 99) pct = 99;
                    ota_progress_pct = pct;
                    char msg[40];
                    snprintf(msg, sizeof(msg), "Flashing %d%%...", pct);
                    set_ota_status(msg);
                }
            }
        }
    } else if (upload.status == UPLOAD_FILE_END) {
        if (Update.end(true)) {
            ota_progress_pct = 100;
            set_ota_status("Done! Rebooting...");
        } else {
            set_ota_status("Verify failed");
        }
    } else if (upload.status == UPLOAD_FILE_ABORTED) {
        Update.abort();
        set_ota_status("Upload aborted");
    }
}

bool knobby_ota_start(void)
{
    if (ota_active && ota_server != NULL) {
        return true;
    }
    if (WiFi.status() != WL_CONNECTED) {
        set_ota_status("Connect Wi-Fi first");
        return false;
    }
    if (ota_server == NULL) {
        ota_server = new WebServer(80);
        if (!ota_server) {
            set_ota_status("Server alloc failed");
            return false;
        }
        ota_server->on("/", HTTP_GET, handle_ota_root);
        ota_server->on("/update", HTTP_POST, handle_ota_upload_done, handle_ota_upload_chunk);
    }
    ota_progress_pct = 0;
    ota_total_written = 0;
    ota_reboot_pending = false;
    ota_server->begin();
    ota_active = true;
    if (!ota_has_update && !ota_checking) {
        set_ota_status("Ready - open URL or Check");
    }
    return true;
}

void knobby_ota_stop(void)
{
    if (!ota_active) return;
    ota_active = false;
    if (ota_server != NULL) {
        ota_server->stop();
        delete ota_server;
        ota_server = NULL;
    }
}

void knobby_ota_process(void)
{
    knobby_ota_maybe_auto_check();

    if (ota_active && ota_server != NULL) {
        ota_server->handleClient();
    }
    if (ota_reboot_pending && (int32_t)(millis() - ota_reboot_at_ms) >= 0) {
        ota_reboot_pending = false;
        delay(50);
        ESP.restart();
    }
}

bool knobby_ota_is_active(void)
{
    return ota_active || ota_checking || ota_pull_busy;
}

int knobby_ota_get_progress(void)
{
    return ota_progress_pct;
}

void knobby_ota_get_ip(char *buf, size_t buf_sz)
{
    if (!buf || buf_sz == 0) return;
    if (WiFi.status() == WL_CONNECTED) {
        String ip = WiFi.localIP().toString();
        snprintf(buf, buf_sz, "%s", ip.c_str());
    } else {
        snprintf(buf, buf_sz, "Not connected");
    }
}

void knobby_ota_get_status(char *buf, size_t buf_sz)
{
    if (!buf || buf_sz == 0) return;
    portENTER_CRITICAL(&ota_mux);
    snprintf(buf, buf_sz, "%s", ota_status_text);
    portEXIT_CRITICAL(&ota_mux);
}
