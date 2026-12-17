#include "usb_trial_menu.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct input_key { uint16_t scan, unicode; };
struct text_in {
    void *reset;
    status (*read)(struct text_in *, struct input_key *);
    handle wait_for_key;
};

static struct input_key keys[8];
static unsigned key_count, key_index;
static unsigned update_calls;
static unsigned output_calls;

static status mock_output(struct text_out *out, const uint16_t *text) {
    (void)out; (void)text;
    output_calls++;
    return 0;
}

static status mock_read(struct text_in *in, struct input_key *out) {
    (void)in;
    if (!out || key_index >= key_count) return 1;
    *out = keys[key_index++];
    return 0;
}

static status mock_create(uint32_t type, size_t pages, void *data, void *notify, handle *out) {
    (void)type; (void)pages; (void)data; (void)notify;
    if (!out) return 1;
    *out = (handle)1;
    return 0;
}
static status mock_timer(handle event, uint32_t type, uint64_t time) {
    (void)event; (void)type; (void)time; return 0;
}
static status mock_wait(size_t count, handle *events, size_t *index) {
    (void)events;
    if (!count || !index) return 1;
    *index = key_index < key_count ? 1 : 0;
    return 0;
}
static status mock_close(handle event) { (void)event; return 0; }
static status mock_locate(struct guid *id, void *reg, void **out) {
    (void)id; (void)reg; (void)out;
    return 0x800000000000000eULL; /* EFI_NOT_FOUND */
}

void efi_signed_update_screen(handle image, struct system_table *s) {
    (void)image; (void)s;
    update_calls++;
}

static void queue_key(uint16_t scan, uint16_t unicode) {
    assert(key_count < sizeof keys / sizeof keys[0]);
    keys[key_count++] = (struct input_key){scan, unicode};
}

int main(void) {
    struct text_out out = {0};
    out.output = mock_output;
    struct text_in in = {0};
    in.read = mock_read;
    in.wait_for_key = (handle)0x1000;
    struct boot_services boot = {0};
    boot.fn[7] = (void *)mock_create;
    boot.fn[8] = (void *)mock_timer;
    boot.fn[9] = (void *)mock_wait;
    boot.fn[11] = (void *)mock_close;
    boot.fn[37] = (void *)mock_locate;
    struct system_table s = {0};
    s.conout = &out;
    s.conin = &in;
    s.boot = &boot;
    unsigned keyboard = 0, pointer = 0;

    /* No key: timeout boots the current build. No update is selected. */
    key_count = key_index = 0;
    update_calls = 0;
    assert(usb_trial_menu((handle)1, &s, &keyboard, &pointer) == TRIAL_BOOT_AUTO);
    assert(update_calls == 0);

    /* W selects the manual network screen only; nothing is fetched here. */
    key_count = key_index = 0;
    queue_key(0, 'w');
    update_calls = 0;
    assert(usb_trial_menu((handle)1, &s, &keyboard, &pointer) == TRIAL_BOOT_NET_UPDATE);
    assert(update_calls == 0);

    /* U remains the existing local signed update screen. */
    key_count = key_index = 0;
    queue_key(0, 'u');
    update_calls = 0;
    assert(usb_trial_menu((handle)1, &s, &keyboard, &pointer) == TRIAL_BOOT_AUTO);
    assert(update_calls == 1);
    key_count = key_index = 0;
    queue_key(0, 'U');
    update_calls = 0;
    assert(usb_trial_menu((handle)1, &s, &keyboard, &pointer) == TRIAL_BOOT_AUTO);
    assert(update_calls == 1);

    /* ESC still cancels to firmware; ENTER boots without any update. */
    key_count = key_index = 0;
    queue_key(0x17, 0x1b);
    update_calls = 0;
    assert(usb_trial_menu((handle)1, &s, &keyboard, &pointer) == TRIAL_BOOT_CANCEL);
    assert(update_calls == 0);
    key_count = key_index = 0;
    queue_key(0, '\r');
    update_calls = 0;
    assert(usb_trial_menu((handle)1, &s, &keyboard, &pointer) == TRIAL_BOOT_AUTO);
    assert(update_calls == 0);

    assert(output_calls != 0);
    puts("PASS: boot menu requires explicit W for network update, keeps U local, and never auto-downloads or auto-installs");
    return 0;
}
