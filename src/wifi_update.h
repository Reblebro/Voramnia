#ifndef VORAMNIA_WIFI_UPDATE_H
#define VORAMNIA_WIFI_UPDATE_H
#include <stddef.h>
#include <stdint.h>
#include "signed_update.h"

/* Bounded manual network fetch for the existing VORAUSB1 signed package.
 * The caller supplies the destination payload buffer and the staging
 * callback. This module never runs by itself and never follows redirects. */
#define WIFI_UPDATE_URL_MAX 256
#define WIFI_UPDATE_HOST_MAX 254
#define WIFI_UPDATE_PATH_MAX 192
#define WIFI_UPDATE_HEADER_MAX 1024
#define WIFI_UPDATE_PAYLOAD_LIMIT SIGNED_UPDATE_PAYLOAD_LIMIT
#define WIFI_UPDATE_MANIFEST_SIZE SIGNED_UPDATE_MANIFEST_SIZE
#define WIFI_UPDATE_SIGNATURE_SIZE SIGNED_UPDATE_SIGNATURE_SIZE
#define WIFI_UPDATE_RETRIES 4

enum wifi_update_status {
 WU_IDLE=0,
 WU_FETCHING,
 WU_FETCHED,
 WU_STAGED,
 WU_BAD_URL,
 WU_HTTPS_UNSUPPORTED,
 WU_DNS_FAILED,
 WU_TCP_FAILED,
 WU_TIMEOUT,
 WU_HTTP_ERROR,
 WU_REDIRECT_REFUSED,
 WU_TOO_LARGE,
 WU_BAD_RESPONSE,
 WU_STORE_ERROR,
 WU_VERIFY_REFUSED,
 WU_NO_ACTION
};

enum wifi_update_stage {
 WU_STAGE_NONE=0,
 WU_STAGE_URL,
 WU_STAGE_DNS,
 WU_STAGE_TCP_SYN,
 WU_STAGE_TCP_ESTABLISHED,
 WU_STAGE_HTTP_REQUEST,
 WU_STAGE_HTTP_HEADER,
 WU_STAGE_HTTP_BODY,
 WU_STAGE_MANIFEST,
 WU_STAGE_SIGNATURE,
 WU_STAGE_PAYLOAD,
 WU_STAGE_STORE,
 WU_STAGE_VERIFY,
 WU_STAGE_DONE
};

struct wifi_update_url {
 char host[WIFI_UPDATE_HOST_MAX+1];
 uint16_t port;
 char path[WIFI_UPDATE_PATH_MAX];
 uint32_t ip;
 uint8_t has_ip;
};

struct wifi_update_request {
 const char *url;
 uint32_t local_ip;
 unsigned char *payload;
 size_t payload_cap;
 int (*stage)(void*,const unsigned char*,size_t,const unsigned char*,size_t,
              const unsigned char*,size_t,struct signed_update_report*);
 void *stage_ctx;
};

struct wifi_update {
 struct wifi_update_url url;
 uint8_t status,stage,error,su_status;
 uint8_t file,tcp_state,http_state;
 uint8_t tx_kind,retries,restarts,fin_sent,stage_called;
 uint8_t have_length,has_ip,start_next_after_fin,send_get_after_ack;
 uint32_t src,dst;
 uint16_t sport,dport;
 uint32_t iss,snd_nxt,snd_una,rcv_nxt,server_iss;
 uint16_t window;
 uint8_t last_tx[1500];
 size_t last_tx_len;
 uint8_t last_flags;
 uint32_t last_seq;
 uint8_t tx_buf[1500];
 size_t tx_len;
 uint8_t header[WIFI_UPDATE_HEADER_MAX];
 size_t header_len;
 size_t content_length;
 uint8_t *body;
 size_t body_cap,body_len;
 unsigned char manifest[WIFI_UPDATE_MANIFEST_SIZE];
 size_t manifest_len;
 unsigned char sig[WIFI_UPDATE_SIGNATURE_SIZE];
 size_t sig_len;
 unsigned char *payload;
 size_t payload_cap,payload_len;
 int (*stage_fn)(void*,const unsigned char*,size_t,const unsigned char*,size_t,
              const unsigned char*,size_t,struct signed_update_report*);
 void *stage_ctx;
 struct signed_update_report report;
};

/* Parse an owner-designated base URL. Only http:// is accepted; https:// is
 * refused explicitly because no TLS stack is linked. The base path is
 * normalized to end with '/'. */
int wifi_update_parse_url(const char *url,struct wifi_update_url *out,uint8_t *status);
void wifi_update_begin(struct wifi_update*,const struct wifi_update_url*,
                       const struct wifi_update_request*);
void wifi_update_set_ip(struct wifi_update*,uint32_t ip);
int wifi_update_has_tx(const struct wifi_update*);
int wifi_update_next_tx(struct wifi_update*,uint8_t*,size_t,size_t*);
int wifi_update_rx(struct wifi_update*,const uint8_t*,size_t);
int wifi_update_timeout(struct wifi_update*);
int wifi_update_done(const struct wifi_update*);
int wifi_update_failed(const struct wifi_update*);
const char *wifi_update_status_text(uint8_t status);
const char *wifi_update_stage_text(uint8_t stage);
#endif
