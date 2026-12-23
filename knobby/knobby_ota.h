#ifndef KNOBBY_OTA_H
#define KNOBBY_OTA_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define KNOBBY_FW_VERSION_NUM 48
#define KNOBBY_FW_VERSION     "v0.48"

/* Local HTTP push-OTA server (http://<IP>/) */
bool knobby_ota_start(void);
void knobby_ota_stop(void);
void knobby_ota_process(void);
bool knobby_ota_is_active(void);

/* Automatic GitHub manifest checker + 1-tap HTTPS pull-OTA installer */
bool knobby_ota_has_manifest_url(void);
void knobby_ota_check_now(void);
void knobby_ota_maybe_auto_check(void);
bool knobby_ota_is_checking(void);
bool knobby_ota_update_available(void);
bool knobby_ota_start_pull_install(void);
bool knobby_ota_is_pull_installing(void);
void knobby_ota_get_remote_label(char *buf, size_t buf_sz);
void knobby_ota_get_remote_notes(char *buf, size_t buf_sz);

/* Shared UI status & progress */
int  knobby_ota_get_progress(void); /* 0..100 */
void knobby_ota_get_ip(char *buf, size_t buf_sz);
void knobby_ota_get_status(char *buf, size_t buf_sz);
const char *knobby_ota_get_board_name(void);

#ifdef __cplusplus
}
#endif

#endif /* KNOBBY_OTA_H */
