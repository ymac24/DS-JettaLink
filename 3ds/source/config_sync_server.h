#ifndef CONFIG_SYNC_SERVER_H
#define CONFIG_SYNC_SERVER_H

#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CONFIG_SYNC_DEFAULT_PORT 8080

typedef struct {
    bool     enabled;         // STRICT DEFAULT: FALSE (opt-in Wi-Fi HTTP sync server)
    bool     persist_enabled; // STRICT DEFAULT: FALSE (option to remember server ON across boots)
    uint16_t port;
    int      listen_fd;
    uint32_t requests_served;
    char     ip_str[32];
    char     status_str[64];
} config_sync_state_t;

void config_sync_init(void);
void config_sync_cleanup(void);

bool config_sync_start(void);
void config_sync_stop(void);
void config_sync_toggle(void);
void config_sync_set_enabled(bool enabled);
bool config_sync_is_enabled(void);

void config_sync_toggle_persist(void);
void config_sync_set_persist_enabled(bool persist);
bool config_sync_is_persist_enabled(void);

void config_sync_update(void);

extern config_sync_state_t g_config_sync;

#ifdef __cplusplus
}
#endif

#endif // CONFIG_SYNC_SERVER_H
