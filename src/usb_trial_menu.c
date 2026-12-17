#include "usb_trial_menu.h"
#ifdef VORAMNIA_SIGNED_USB_UPDATE
#include "uefi_signed_update.h"
#endif

struct input_key { uint16_t scan, unicode; };
struct text_in {
    void *reset;
    status (*read)(struct text_in *, struct input_key *);
    handle wait_for_key;
};
_Static_assert(offsetof(struct text_in, wait_for_key) == 16, "UEFI input ABI");

enum { BS_CREATE_EVENT = 7, BS_SET_TIMER = 8, BS_WAIT_FOR_EVENT = 9,
       BS_CLOSE_EVENT = 11, BS_LOCATE_PROTOCOL = 37 };
#define EVT_TIMER 0x80000000u
enum { TIMER_RELATIVE = 2, SCAN_ESCAPE = 0x17 };
enum check_mode { BOOT_MENU, INPUT_TEST, RESULT_PAUSE, LAB_CONFIRM };
enum choice { CONTINUE, ENTER_DIAGNOSTIC, KEY_RECEIVED, CANCEL, ENTER_FIRMWARE, ENTER_NATIVE, ENTER_UPDATE, ENTER_NET_UPDATE };

typedef status (*event_create)(uint32_t, size_t, void *, void *, handle *);
typedef status (*event_timer)(handle, uint32_t, uint64_t);
typedef status (*event_wait)(size_t, handle *, size_t *);
typedef status (*event_close)(handle);

static void say(struct system_table *s, const uint16_t *text) {
    s->conout->output(s->conout, text);
}

static enum choice read_choice(struct system_table *s, struct text_in *in,
                              unsigned seconds, enum check_mode mode) {
    struct boot_services *b = s->boot;
    handle deadline = 0;
    if (EFI_ERROR(((event_create)b->fn[BS_CREATE_EVENT])(EVT_TIMER, 0, 0, 0, &deadline))
        || !deadline) return CONTINUE;
    enum choice result = CONTINUE;
    if (!EFI_ERROR(((event_timer)b->fn[BS_SET_TIMER])(
            deadline, TIMER_RELATIVE, (uint64_t)seconds * 10000000u))) {
        /* Give the deadline precedence so a continuously held key cannot
         * starve it. Bound spurious-key/error handling as a second guard. */
        handle events[2] = { deadline, in->wait_for_key };
        for (unsigned attempt = 0; attempt < 128; ++attempt) {
            size_t index = 0;
            if (EFI_ERROR(((event_wait)b->fn[BS_WAIT_FOR_EVENT])(2, events, &index)) || index != 1)
                break;
            struct input_key key = {0, 0};
            if (EFI_ERROR(in->read(in, &key))) continue;
            if (key.scan == SCAN_ESCAPE) { result = CANCEL; break; }
            if (mode == INPUT_TEST && (key.unicode || key.scan)) { result = KEY_RECEIVED; break; }
            if (key.unicode == '\r') break;
#ifdef VORAMNIA_RELAY_LAB
            if (mode == LAB_CONFIRM && (key.unicode == 'u' || key.unicode == 'U')){
                result = KEY_RECEIVED;
                break;
            }
#endif
#ifdef VORAMNIA_FIRMWARE_DESKTOP
            if(mode==BOOT_MENU&&(key.unicode=='r'||key.unicode=='R')){
                result=ENTER_FIRMWARE;break;
            }
            if(mode==BOOT_MENU&&(key.unicode=='n'||key.unicode=='N')){
                result=ENTER_NATIVE;break;
            }
#endif
            if (mode == BOOT_MENU && (key.unicode == 'd' || key.unicode == 'D')) {
                result = ENTER_DIAGNOSTIC;
                break;
            }
#ifdef VORAMNIA_SIGNED_USB_UPDATE
            if(mode==BOOT_MENU&&(key.unicode=='u'||key.unicode=='U')){
                result=ENTER_UPDATE;break;
            }
#endif
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
            if(mode==BOOT_MENU&&(key.unicode=='w'||key.unicode=='W')){
                result=ENTER_NET_UPDATE;break;
            }
#endif
        }
    }
    ((event_close)b->fn[BS_CLOSE_EVENT])(deadline);
    return result;
}

static int pointer_present(struct system_table *s) {
    struct guid simple = {0x31878c87,0x0b75,0x11d5,{0x9a,0x4f,0,0x90,0x27,0x3f,0xc1,0x4d}};
    struct guid absolute = {0x8d59d32b,0xc655,0x4ae9,{0x9b,0x15,0xf2,0x59,0x04,0x99,0x2a,0x43}};
    void *protocol = 0;
    locate_fn locate = (locate_fn)s->boot->fn[BS_LOCATE_PROTOCOL];
    if (!locate) return 0;
    if (!EFI_ERROR(locate(&simple, 0, &protocol)) && protocol) return 1;
    protocol = 0;
    return !EFI_ERROR(locate(&absolute, 0, &protocol)) && protocol;
}

int usb_trial_menu(handle image,struct system_table *s,unsigned *keyboard,unsigned *pointer) {
#ifndef VORAMNIA_SIGNED_USB_UPDATE
    (void)image;
#endif
    struct text_in *in = s->conin;
    *keyboard = in&&in->read&&in->wait_for_key ? 1 : 0;
    *pointer = pointer_present(s);
    if (!s->conout || !s->conout->output || !in || !in->read || !in->wait_for_key)
        return 1; /* A missing console is not permission to prevent boot. */
    struct boot_services *b = s->boot;
    if (!b->fn[BS_CREATE_EVENT] || !b->fn[BS_SET_TIMER] ||
        !b->fn[BS_WAIT_FOR_EVENT] || !b->fn[BS_CLOSE_EVENT]) return 1;
#ifdef VORAMNIA_SIGNED_USB_UPDATE
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
    say(s,L"\r\nVoramnia WIFI LAB 43 - manual signed update\r\n");
#else
    say(s,L"\r\nVoramnia Signed USB Update 1\r\n");
#endif
    say(s,L"Local owner action only. No automatic download or install.\r\n");
#ifdef VORAMNIA_FIRMWARE_DESKTOP
    say(s,L"R: firmware input desktop  N: native desktop\r\n");
#endif
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
    say(s,L"W: Wi-Fi fetch signed update (stage on USB, then apply)\r\n");
#endif
    say(s,L"U: signed update (stage, apply, factory restore)\r\n");
#elif defined(VORAMNIA_FIRMWARE_DESKTOP)
    say(s,L"\r\nVoramnia USB Trial 10 - no disk writes\r\n");
    say(s,L"R: firmware input desktop  N: native desktop\r\n");
#else
    say(s, L"\r\nVoramnia USB Trial 5 - no disk writes\r\n");
#endif
    say(s, L"ENTER: boot  D: input diagnostics  ESC: exit to firmware\r\n");
    say(s, L"Starting in 6 seconds if no key is pressed.\r\n");
    enum choice choice = read_choice(s, in, 6, BOOT_MENU);
    if (choice == ENTER_DIAGNOSTIC) {
        say(s, L"Input diagnostics (firmware, before Voramnia starts)\r\n");
        if (*pointer)
            say(s, L"Firmware pointer interface detected; movement not tested.\r\n");
        else
            say(s, L"No firmware pointer interface exposed.\r\n");
        say(s, L"Press a letter on the keyboard to test input (10 seconds).\r\n");
        choice = read_choice(s, in, 10, INPUT_TEST);
        if (choice != CANCEL) {
            *keyboard = choice == KEY_RECEIVED ? 2 : 3;
            say(s, choice == KEY_RECEIVED ? L"Firmware keyboard: key received.\r\n"
                                          : L"Firmware keyboard: no key received.\r\n");
            say(s, L"ENTER: boot  ESC: exit to firmware (otherwise boots in 10 seconds)\r\n");
            choice = read_choice(s, in, 10, RESULT_PAUSE);
        }
    }
#ifdef VORAMNIA_SIGNED_USB_UPDATE
    if(choice==ENTER_UPDATE){
        efi_signed_update_screen(image,s);
        say(s,L"Update screen closed. Press ENTER to boot the current build, or power off to boot an applied update.\r\n");
        choice=read_choice(s,in,10,RESULT_PAUSE);
    }
#endif
#ifdef VORAMNIA_8265_PERSIST_UPDATE_LAB
    if(choice==ENTER_NET_UPDATE)return TRIAL_BOOT_NET_UPDATE;
#endif
    if (choice == CANCEL) {
        say(s, L"Voramnia trial canceled; returning to firmware.\r\n");
        return 0;
    }
    say(s, L"Starting Voramnia desktop...\r\n");
    if(choice==ENTER_FIRMWARE)return TRIAL_BOOT_FIRMWARE;
    if(choice==ENTER_NATIVE)return TRIAL_BOOT_NATIVE;
    return TRIAL_BOOT_AUTO;
}


#ifdef VORAMNIA_RELAY_LAB
int usb_trial_lab_confirm(struct system_table *s) {
    struct text_in *in=s->conin;
    struct boot_services *b=s->boot;
    if(!s->conout||!s->conout->output||!in||!in->read||!in->wait_for_key||
       !b->fn[BS_CREATE_EVENT]||!b->fn[BS_SET_TIMER]||!b->fn[BS_WAIT_FOR_EVENT]||!b->fn[BS_CLOSE_EVENT])return 0;
#ifdef VORAMNIA_SIGNED_RELAY_LAB
    say(s,L"VORA RELAY LAB: PRESS U TO BOOT VERIFIED CANDIDATE ONCE (5 SECONDS)\r\n");
#else
    say(s,L"VORA RELAY LAB: PRESS U TO DOWNLOAD TEST FILE (5 SECONDS)\r\n");
#endif
    return read_choice(s,in,5,LAB_CONFIRM)==KEY_RECEIVED;
}
#endif
