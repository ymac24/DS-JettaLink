#include "config_sync_server.h"
#include "layout_manager.h"
#include "telemetry.h"
#include "battery_monitor.h"
#include "dead_reckoning.h"
#include "day_night_adapter.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

config_sync_state_t g_config_sync;

void config_sync_init(void) {
    memset(&g_config_sync, 0, sizeof(g_config_sync));
    // STRICT DEFAULTS: Server OFF and Persistence OFF
    g_config_sync.enabled = false;
    g_config_sync.persist_enabled = false;
    g_config_sync.port = CONFIG_SYNC_DEFAULT_PORT;
    g_config_sync.listen_fd = -1;
    strncpy(g_config_sync.ip_str, "http://<3DS-IP>:8080", sizeof(g_config_sync.ip_str) - 1);
    strncpy(g_config_sync.status_str, "Sync Server: OFF (Port 8080)", sizeof(g_config_sync.status_str) - 1);
}

void config_sync_cleanup(void) {
    config_sync_stop();
}

bool config_sync_start(void) {
    if (g_config_sync.listen_fd >= 0) {
        g_config_sync.enabled = true;
        return true;
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        g_config_sync.enabled = false;
        snprintf(g_config_sync.status_str, sizeof(g_config_sync.status_str), "Sync Error: SOC unavailable");
        return false;
    }

    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(g_config_sync.port ? g_config_sync.port : CONFIG_SYNC_DEFAULT_PORT);

    if (bind(fd, (struct sockaddr*)&addr, sizeof(addr)) < 0 || listen(fd, 4) < 0) {
        close(fd);
        g_config_sync.listen_fd = -1;
        g_config_sync.enabled = false;
        snprintf(g_config_sync.status_str, sizeof(g_config_sync.status_str), "Sync Bind Failed (:%u)", g_config_sync.port);
        return false;
    }

    g_config_sync.listen_fd = fd;
    g_config_sync.enabled = true;
    snprintf(g_config_sync.status_str, sizeof(g_config_sync.status_str),
             "LIVE :%u (%lu reqs)", g_config_sync.port, (unsigned long)g_config_sync.requests_served);
    return true;
}

void config_sync_stop(void) {
    if (g_config_sync.listen_fd >= 0) {
        close(g_config_sync.listen_fd);
        g_config_sync.listen_fd = -1;
    }
    g_config_sync.enabled = false;
    snprintf(g_config_sync.status_str, sizeof(g_config_sync.status_str),
             g_config_sync.persist_enabled ? "Sync Server: OFF (Persist ON)" : "Sync Server: OFF (Port 8080)");
}

void config_sync_toggle(void) {
    if (g_config_sync.enabled) {
        config_sync_stop();
    } else {
        config_sync_start();
    }
}

void config_sync_set_enabled(bool enabled) {
    if (enabled) {
        config_sync_start();
    } else {
        config_sync_stop();
    }
}

bool config_sync_is_enabled(void) {
    return g_config_sync.enabled;
}

void config_sync_toggle_persist(void) {
    g_config_sync.persist_enabled = !g_config_sync.persist_enabled;
    if (!g_config_sync.enabled) {
        snprintf(g_config_sync.status_str, sizeof(g_config_sync.status_str),
                 g_config_sync.persist_enabled ? "Sync Server: OFF (Persist ON)" : "Sync Server: OFF (Port 8080)");
    }
}

void config_sync_set_persist_enabled(bool persist) {
    g_config_sync.persist_enabled = persist;
}

bool config_sync_is_persist_enabled(void) {
    return g_config_sync.persist_enabled;
}

static void send_http_response(int client_fd, const char* status, const char* content_type, const char* body) {
    if (!body) body = "";
    char header[256];
    int body_len = (int)strlen(body);
    int hlen = snprintf(header, sizeof(header),
                        "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %d\r\nConnection: close\r\n\r\n",
                        status, content_type, body_len);
    if (hlen > 0) send(client_fd, header, hlen, 0);
    if (body_len > 0) send(client_fd, body, body_len, 0);
}

static void url_decode_in_place(char* s) {
    char* src = s;
    char* dst = s;
    while (*src) {
        if (*src == '%' && src[1] && src[2]) {
            char hex[3] = { src[1], src[2], '\0' };
            *dst++ = (char)strtol(hex, NULL, 16);
            src += 3;
        } else if (*src == '+') {
            *dst++ = ' ';
            src++;
        } else {
            *dst++ = *src++;
        }
    }
    *dst = '\0';
}

static void handle_http_client(int client_fd) {
    char req[1024];
    ssize_t n = recv(client_fd, req, sizeof(req) - 1, 0);
    if (n <= 0) return;
    req[n] = '\0';

    if (strncmp(req, "GET /config", 11) == 0) {
        char qr_buf[512];
        if (layout_export_qr_string(qr_buf, sizeof(qr_buf))) {
            send_http_response(client_fd, "200 OK", "text/plain", qr_buf);
        } else {
            send_http_response(client_fd, "500 Internal Server Error", "text/plain", "Export failed");
        }
    } else if (strncmp(req, "GET /controls", 13) == 0) {
        FILE* f = fopen("sdmc:/3ds/jetta_telemetry_v3_2_bluetooth/controls.cfg", "r");
        if (f) {
            char buf[3072];
            size_t rd = fread(buf, 1, sizeof(buf) - 1, f);
            buf[rd] = '\0';
            fclose(f);
            send_http_response(client_fd, "200 OK", "text/plain", buf);
        } else {
            send_http_response(client_fd, "404 Not Found", "text/plain", "controls.cfg not saved yet");
        }
    } else if (strncmp(req, "GET /status.json", 16) == 0) {
        char json[512];
        snprintf(json, sizeof(json),
                 "{\"rpm\":%.0f,\"speed_kmh\":%.0f,\"batt_v\":%.2f,\"ripple_mv\":%.0f,"
                 "\"crank_min_v\":%.2f,\"cca_pct\":%d,\"dr_active\":%s,\"night_mode\":%s,"
                 "\"lcd_pct\":%d,\"requests\":%lu}",
                 g_telemetry.values[PID_ENGINE_RPM],
                 g_telemetry.values[PID_VEHICLE_SPEED],
                 g_battery_monitor.current_voltage_v,
                 g_battery_monitor.ripple_mv,
                 g_battery_monitor.crank_min_voltage_v,
                 g_battery_monitor.cca_health_pct,
                 g_dead_reckoning.dr_active ? "true" : "false",
                 g_day_night.is_night_mode ? "true" : "false",
                 g_day_night.internal_brightness_pct,
                 (unsigned long)g_config_sync.requests_served);
        send_http_response(client_fd, "200 OK", "application/json", json);
    } else if (strncmp(req, "GET /import?qr=", 15) == 0 || strncmp(req, "POST /import", 12) == 0) {
        char* payload = strstr(req, "VW32");
        if (!payload) payload = strstr(req, "VW315");
        if (!payload) payload = strstr(req, "VW31");
        if (!payload) payload = strstr(req, "VW30");
        if (!payload) payload = strstr(req, "VW25");
        if (!payload) payload = strstr(req, "VW24");
        if (!payload) payload = strstr(req, "VW23");
        if (payload) {
            char import_buf[512];
            int idx = 0;
            while (payload[idx] != '\0' && payload[idx] != ' ' && payload[idx] != '\r' &&
                   payload[idx] != '\n' && payload[idx] != '&' && idx < 511) {
                import_buf[idx] = payload[idx];
                idx++;
            }
            import_buf[idx] = '\0';
            url_decode_in_place(import_buf);
            if (layout_import_qr_string(import_buf)) {
                send_http_response(client_fd, "200 OK", "text/plain", "IMPORT OK");
            } else {
                send_http_response(client_fd, "400 Bad Request", "text/plain", "INVALID PAYLOAD");
            }
        } else {
            send_http_response(client_fd, "400 Bad Request", "text/plain", "MISSING VW32 PAYLOAD");
        }
    } else {
        char qr_buf[512] = "";
        layout_export_qr_string(qr_buf, sizeof(qr_buf));
        char html[1536];
        snprintf(html, sizeof(html),
                 "<!DOCTYPE html><html><head><title>Jetta 3DS Config Sync</title></head>"
                 "<body style='font-family:sans-serif;background:#101520;color:#fff;padding:16px'>"
                 "<h2>VW Jetta 3DS v3.2_Bluetooth Config Sync</h2>"
                 "<p><a href='/config' style='color:#4cf'>/config</a> | "
                 "<a href='/controls' style='color:#4cf'>/controls</a> | "
                 "<a href='/status.json' style='color:#4cf'>/status.json</a></p>"
                 "<p><b>Active Config:</b><br><textarea rows='3' cols='64' readonly>%s</textarea></p>"
                 "<form action='/import' method='get'>"
                 "<input name='qr' size='64' placeholder='Paste VW24:... string here'/>"
                 "<button type='submit'>Import Config</button></form></body></html>",
                 qr_buf);
        send_http_response(client_fd, "200 OK", "text/html", html);
    }

    g_config_sync.requests_served++;
    snprintf(g_config_sync.status_str, sizeof(g_config_sync.status_str),
             "LIVE :%u (%lu reqs)", g_config_sync.port, (unsigned long)g_config_sync.requests_served);
}

void config_sync_update(void) {
    if (!g_config_sync.enabled || g_config_sync.listen_fd < 0) return;

    struct sockaddr_in cli_addr;
    socklen_t cli_len = sizeof(cli_addr);
    int client_fd = accept(g_config_sync.listen_fd, (struct sockaddr*)&cli_addr, &cli_len);
    if (client_fd >= 0) {
        handle_http_client(client_fd);
        close(client_fd);
    }
}
