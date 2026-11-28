// Adapted from MacNativeGames games/totk/runtime/services.c (lines 208-302), applet_host.c, account.c, time_host.c and
// shared_font.c @ b75be8cf (MIT, Copyright (c) 2026 MacNativeGames contributors).
// System service overrides: nn::oe, applet, am, prepo, nfp, err, aoc, pctl, diag,
// account, time and pl, and the six observers. Nothing here talks to a Horizon service; each call is answered by the
// host. Stub rule: queries and initialisation succeed with neutral values, data paths stop with a named fatal.
//
// Environment:
//   TOTK_LANG=<Switch language code>   the game's language as given ("ja", "en-GB", "zh-Hant", ...)
//   TOTK_LOCALE=<BCP 47 tag>           else the language for this locale ("pt-BR"), else the Windows user locale;
//                                      a language the game does not ship becomes en-US
//   TOTK_OPERATION_MODE=docked|handheld   operation and performance mode reported to the game (default docked)
//   TOTK_ASSUME_FOCUS=1|0              1 (default, the Game tab's row): GetCurrentFocusState always reports in focus,
//                                      whatever the window says; 0: out of focus while the window is, as on a Switch
//   TOTK_SHARED_FONTS=<dir>            nn::pl shared fonts (tools/extract_fonts.py output), default
//                                      <romfs>/../../firmware/shared-fonts
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "aoc_romfs.h"
#include "cfg.h"
#include "host.h"
#include "input.h"
#include "input_map.h"
#include "nvn_api.h"
#include "ov.h"
#include "platform/platform.h"

#define NFP_R_DEVICE_NOT_FOUND 0x8073u     // nfp: no NFC reader on the host
#define LDN_R_DISABLED 0x2ccbu             // ldn: local communication off (module 203, description 22)
#define LDN_R_BAD_STATE 0x40cbu            // ldn: not in a state for the call (description 32)
#define ACCOUNT_R_INVALID 0x7c67u          // MacNativeGames' result for an unknown user handle or uid
#define ACCOUNT_R_REGISTRATION_REQUIRED 0x1907cu
#define TIME_R_INVALID 0x74u
#define TIME_R_SOURCE_MISMATCH 0x18074u

static void need(int ok, const char *what) {
    if (!ok) rt_fatal("%s", what);
}

static const char *caller(Cpu *c, char *buf, int n) { return ldr_describe(c->x[30] - 4, buf, n); }

// ==== nn::oe (services.c)
// TOTK_OPERATION_MODE, read once: 1 handheld (OperationMode 0, PerformanceMode Normal 0), 0 docked (1, Boost 1).
int ov_handheld(void) {
    static volatile int32_t v = -1;
    int32_t h = v;
    if (h < 0) {
        const char *e = cfg_value("TOTK_OPERATION_MODE");
        if (!strcmp(e, "docked")) h = 0;
        else if (!strcmp(e, "handheld")) h = 1;
        else rt_fatal("TOTK_OPERATION_MODE must be docked or handheld, not '%s'", e);
        if (plat_cas32(&v, h, -1) == -1)
            rt_log("oe: operation mode reported to the game: %s", h ? "handheld (performance normal)"
                                                                  : "docked (performance boost)");
    }
    return (int)h;
}

// The Switch language for a BCP 47 tag; en-US for a language the game does not ship.
static const char *switch_language(const char *tag) {
    char lang[8] = "", region[4] = "", script[8] = "";
    size_t n = strcspn(tag, "-_");
    if (n < sizeof lang)
        for (size_t i = 0; i < n; i++) lang[i] = (char)tolower((unsigned char)tag[i]);
    for (const char *p = tag + n; *p;) {
        p += strspn(p, "-_");
        size_t k = strcspn(p, "-_");
        if (k == 2 && isalpha((unsigned char)p[0]) && isalpha((unsigned char)p[1])) {
            region[0] = (char)toupper((unsigned char)p[0]);
            region[1] = (char)toupper((unsigned char)p[1]);
        } else if (k == 3 && isdigit((unsigned char)p[0])) {
            memcpy(region, p, 3);   // UN M.49 area, e.g. es-419
        } else if (k == 4 && !*script) {
            for (size_t i = 0; i < 4; i++) script[i] = (char)(i ? tolower((unsigned char)p[i]) : toupper((unsigned char)p[i]));
        }
        p += k;
    }
    // Bananza ships Portuguese only as Mals/USpt (the Americas), with no EUpt for plain "pt", so every Portuguese
    // locale, Portugal's included, asks for pt-BR; "pt" alone would fall back to English.
    if (!strcmp(lang, "pt") && !rt_game_version) return "pt-BR";
    if (!strcmp(lang, "ja") || !strcmp(lang, "de") || !strcmp(lang, "it") || !strcmp(lang, "nl") ||
        !strcmp(lang, "ru") || !strcmp(lang, "ko") || !strcmp(lang, "pt"))
        return !strcmp(lang, "ja") ? "ja" : !strcmp(lang, "de") ? "de" : !strcmp(lang, "it") ? "it"
             : !strcmp(lang, "nl") ? "nl" : !strcmp(lang, "ru") ? "ru" : !strcmp(lang, "ko") ? "ko" : "pt";
    if (!strcmp(lang, "fr")) return !strcmp(region, "CA") ? "fr-CA" : "fr";
    if (!strcmp(lang, "es")) return *region && strcmp(region, "ES") ? "es-419" : "es";
    if (!strcmp(lang, "zh"))
        return !strcmp(script, "Hant") || !strcmp(region, "TW") || !strcmp(region, "HK") || !strcmp(region, "MO")
                   ? "zh-Hant" : "zh-Hans";
    if (!strcmp(lang, "en"))
        return !strcmp(region, "GB") || !strcmp(region, "IE") || !strcmp(region, "AU") || !strcmp(region, "NZ")
                   ? "en-GB" : "en-US";
    return "en-US";
}

// The game's language as a Switch language code (TOTK_LANG, else TOTK_LOCALE, else the Windows user locale). TotK
// accepts "zh-Hans" and "zh-Hant" for Chinese and falls back to Japanese for "zh-CN" and "zh-TW", so those two
// spellings, which older totk.ini files and menus wrote, are mapped to them.
const char *ov_language(void) {
    static const char *const codes[] = {"ja", "en-US", "fr", "de", "it", "es", "ko", "nl", "pt", "ru",
                                        "en-GB", "fr-CA", "es-419", "zh-Hans", "zh-Hant", "pt-BR"};
    const char *code = cfg_get("TOTK_LANG");   // no fixed default: TOTK_LOCALE or the Windows user locale decides when unset
    if (code && *code) {
        if (!strcmp(code, "zh-CN")) return "zh-Hans";
        if (!strcmp(code, "zh-TW")) return "zh-Hant";
        for (size_t i = 0; i < sizeof codes / sizeof *codes; i++)
            if (!strcmp(code, codes[i])) return codes[i];
        rt_fatal("TOTK_LANG '%s' is not a Switch language code", code);
    }
    const char *tag = cfg_get("TOTK_LOCALE");
    // Kirby Air Riders: German unless TOTK_LANG or TOTK_LOCALE says otherwise (the user's choice; US English shows mph,
    // a European language km/h). An in-game language setting is on the roadmap.
    if ((!tag || !*tag) && rt_game_is_kar()) return "de";
    char sys[85] = "en-US";
    if (!tag || !*tag) {
        if (*plat_user_locale()) snprintf(sys, sizeof sys, "%s", plat_user_locale());
        tag = sys;
    }
    return switch_language(tag);
}

// LanguageCode GetDesiredLanguage(): char[8] in x0
static void ov_desired_language(Cpu *c) {
    const char *code = ov_language();
    uint64_t v = 0;
    memcpy(&v, code, strlen(code));
    ret_x(c, v);
}

static void ov_oe_initialize(Cpu *c) { (void)c; rt_log("oe: application environment: a local host process"); }

static void ov_nifm_initialize(Cpu *c) {
    (void)c;
    rt_log("nifm: offline host; network requests are unavailable");
}

static void ov_nifm_submit(Cpu *c) {
    (void)c;
    rt_log("nifm: network request refused (offline host)");
}

static void ov_nifm_unavailable(Cpu *c) {
    // No request is accepted and no system network applet can resolve an error on this host.
    ret_x(c, 0);
}

// Kirby Air Riders' asynchronous request forms. Eglantine found the game waiting forever on a request that never
// reached a final state (Djihads80/Eglantine PR #27), so the request ends at once, refused:
// - void SubmitNetworkRequest(): refused as SubmitNetworkRequestAndWait is (ov_nifm_submit).
// - bool IsNetworkRequestOnHold(): false, the request is no longer pending.
// - void CancelNetworkRequest(), void SetLocalNetworkMode(bool): nothing to cancel or switch.
// - Result GetCurrentPrimaryIpAddress(socket::InAddr *), GetCurrentProxySetting(ProxySetting *): no connection, so a
//   failure of the nifm module (110); the game only tests for success, and the exact description is unverified.
#define NIFM_R_NO_CONNECTION ((uint32_t)(110 | (300 << 9)))
static void ov_nifm_nothing(Cpu *c) { (void)c; }
static void ov_nifm_no_connection(Cpu *c) { ret_x(c, NIFM_R_NO_CONNECTION); }

static void ov_bcat_initialize(Cpu *c) {
    (void)c;
    rt_log("bcat: offline host; no delivery cache is installed");
}

static void ov_streamplay_memory(Cpu *c) {
    // No GameShare session or streaming buffers exist on the offline host.
    rt_log("streamplay: GameShare unavailable; no streaming work memory required");
    ret_x(c, 0);
}

static void ov_bcat_mount(Cpu *c) {
    // BCAT's FailedOpenEntity (module 122, description 2), not a successful mount of nonexistent content.
    ret_x(c, 0x47a);
}

static void ov_display_version(Cpu *c) {
    // The validated loose dump has no control metadata; do not invent a release version from its title version.
    char *out = arg_p(c, 0);
    memset(out, 0, 16);
    // Base 1.0.0 has a validated release name (expected-dkb100.json display_version); the update's is unverified.
    if (!strcmp(rt_game_target, "dkb100") && strlen(rt_game_display) < 16) {
        memcpy(out, rt_game_display, strlen(rt_game_display));
        return;
    }
    memcpy(out, "unknown", sizeof "unknown");
    rt_log("oe: display version unavailable (no control metadata)");
}

// void SetPerformanceConfiguration(PerformanceMode mode, int config)
static void ov_performance_config(Cpu *c) {
    int64_t mode = (int32_t)arg_x(c, 0);
    if (mode < 0 || mode > 1) rt_fatal("nn::oe::SetPerformanceConfiguration: invalid mode %lld", (long long)mode);
    rt_log("oe: performance request mode %lld configuration %#x: the host OS schedules the CPU", (long long)mode,
           (uint32_t)arg_x(c, 1));
}

// void SetCpuBoostMode(CpuBoostMode mode)
static void ov_cpu_boost(Cpu *c) {
    int64_t mode = (int32_t)arg_x(c, 0);
    if (mode < 0 || mode > 2) rt_fatal("nn::oe::SetCpuBoostMode: unknown mode %lld", (long long)mode);
}

static void ov_operation_mode(Cpu *c) { ret_x(c, ov_handheld() ? 0 : 1); }
static void ov_performance_mode(Cpu *c) { ret_x(c, ov_handheld() ? 0 : 1); }

// void SetFocusHandlingMode(FocusHandlingMode mode): the nnMain checkpoint of --boot
static volatile int32_t focus_mode;
static void ov_focus_mode(Cpu *c) {
    int64_t mode = (int32_t)arg_x(c, 0);
    if (mode < 0 || mode > 3) rt_fatal("nn::oe::SetFocusHandlingMode: unknown mode %lld", (long long)mode);
    plat_xchg32(&focus_mode, (int32_t)mode);
    if (rt_config()->boot) {
        rt_boot_event("checkpoint", c, "SetFocusHandlingMode");
    } else {
        char lr[96];
        rt_log("oe: focus handling mode %lld from %s", (long long)mode, caller(c, lr, sizeof lr));
    }
}

// FocusState GetCurrentFocusState(): 1 in focus, 2 out of focus (nn::oe::FocusState). The game sets focus handling
// mode 2: on a Switch the system then suspends the whole process while it is out of focus and sends Resume when it
// returns. Here only the game's main thread stops (it waits in PopNotificationMessage for the next message) while its
// loader threads, audio and clocks run on, and a load interrupted that way was seen to never finish (Linux, 1.4.3).
// So TOTK_ASSUME_FOCUS=1, the default, keeps it at 1, as MacNativeGames does; with 0 it follows the window through
// oe_set_focus. The caller of oe_set_focus also pushes OE_MSG_FOCUS_STATE_CHANGED.
//
// The setting is read on every focus change rather than once at start: a focus change is rare, the lookup is a short
// walk of the loaded ini entries, and the Game tab's row then takes effect the next time the window is left, without
// a restart.
static volatile int32_t focus_state = 1;
void oe_set_focus(int in_focus) {
    plat_xchg32(&focus_state, in_focus || atoi(cfg_value("TOTK_ASSUME_FOCUS")) ? 1 : 2);
}
static void ov_focus_state(Cpu *c) { ret_x(c, (uint64_t)focus_state); }

static volatile int32_t notify_resume, notify_operation, notify_performance;
static void ov_resume_enabled(Cpu *c) { plat_xchg32(&notify_resume, (int32_t)(arg_x(c, 0) & 0xff)); }
static void ov_operation_enabled(Cpu *c) { plat_xchg32(&notify_operation, (int32_t)(arg_x(c, 0) & 0xff)); }
static void ov_performance_enabled(Cpu *c) { plat_xchg32(&notify_performance, (int32_t)(arg_x(c, 0) & 0xff)); }

// ==== nn::oe, applet, am, prepo, nfp, err (applet_host.c)
static PlatMutex lock = PLAT_MUTEX_INIT;
static PlatCond message_cv = PLAT_COND_INIT;
static uint32_t messages[32];
static unsigned head, tail;
static float balance[2] = {1.0f, 1.0f};
static uint64_t start_ticks;
__attribute__((constructor)) static void started(void) { start_ticks = rt_ticks(); }

void oe_push_message(uint32_t message) {
    plat_mutex_lock(&lock);
    if (tail - head < 32) {
        messages[tail++ % 32] = message;
        plat_cond_broadcast(&message_cv);
    }
    plat_mutex_unlock(&lock);
}

// void GetExpectedVolumeBalance(float *left, float *right)
static void ov_get_balance(Cpu *c) {
    float *l = arg_p(c, 0), *r = arg_p(c, 1);
    plat_mutex_lock_shared(&lock);
    if (l) *l = balance[0];
    if (r) *r = balance[1];
    plat_mutex_unlock_shared(&lock);
}

// void SetExpectedVolumeBalance(float left, float right)
static void ov_set_balance(Cpu *c) {
    float l = arg_s(c, 0), r = arg_s(c, 1);
    if (!(l >= 0 && l <= 1 && r >= 0 && r <= 1))
        rt_fatal("nn::oe::SetExpectedVolumeBalance: balance %g/%g out of range", (double)l, (double)r);
    plat_mutex_lock(&lock);
    balance[0] = l;
    balance[1] = r;
    plat_mutex_unlock(&lock);
}

// TimeSpan GetProgramTotalActiveTime(): nanoseconds since the process started
static void ov_active_time(Cpu *c) {
    ret_x(c, rt_ticks_to_ns(rt_ticks() - start_ticks));
}

// void SetUserInactivityDetectionTimeExtended[Unsafe](bool): the host never puts the console to sleep
static void ov_inactivity_extended(Cpu *c) { (void)c; }

// void FinishStartupLogo(): no system logo is drawn on the host
static void ov_finish_logo(Cpu *c) { (void)c; rt_log("oe: the game finished its startup logo"); }

// bool TryPopLaunchParameter(size_t *size, void *buffer, size_t capacity): launched directly, no parameter
static void ov_launch_parameter(Cpu *c) {
    uint64_t *size = arg_p(c, 0);
    if (size) *size = 0;
    ret_x(c, 0);
}

// bool TryPopNotificationMessage(Message *out)
static void ov_try_pop(Cpu *c) {
    uint32_t *out = arg_p(c, 0);
    plat_mutex_lock(&lock);
    int ok = head != tail;
    if (ok) {
        uint32_t m = messages[head++ % 32];
        if (out) *out = m;
    }
    plat_mutex_unlock(&lock);
    ret_x(c, (uint64_t)ok);
}

// Message PopNotificationMessage(): blocks like a Horizon wait, so the thread gives its virtual core up meanwhile
static void ov_pop(Cpu *c) {
    int away = kern_core_away();
    plat_mutex_lock(&lock);
    while (head == tail) plat_cond_wait(&message_cv, &lock);
    uint32_t m = messages[head++ % 32];
    plat_mutex_unlock(&lock);
    kern_core_back(&away);
    ret_x(c, m);
}

// int applet::GetPreviousProgramIndex(): started directly, not from an ExecuteProgram chain
static void ov_previous_program(Cpu *c) { ret_x(c, (uint64_t)(int64_t)-1); }
// AppletResourceUserId applet:: / am::GetAppletResourceUserId(): one application, one stable non-zero id
static void ov_aruid(Cpu *c) { ret_x(c, 1); }

// nn::prepo: play reports stay local (no Nintendo servers)
static volatile int64_t reports;
static void ov_report_save(Cpu *c) {   // Result PlayReport::Save() and Save(const account::Uid &)
    int64_t n = plat_inc64(&reports);
    if (n % 100 == 1) rt_log("prepo: play report kept local (not sent), %lld so far", (long long)n);
    ret_x(c, 0);
}
static void ov_result_ok(Cpu *c) { ret_x(c, 0); }   // RequestImmediateTransmission, AddInternetConnectionStatus

// KAR_AMIIBO=1 (RELEASE_PLAN 3.10, stage "reader, no figure"): one NFC reader on the controller in use, which
// searches and never finds a figure. Off by default: without figure data a reader only keeps the game waiting.
static int nfp_reader(void) {
    static int on = -1;
    if (on < 0) on = getenv("KAR_AMIIBO") && *getenv("KAR_AMIIBO") == '1';
    return on;
}
#define NFP_HANDLE 0x4e46u                 // the one DeviceHandle (8 bytes; the value is ours)
static volatile int32_t nfp_dev_state;     // nn::nfp::DeviceState: 0 Init, 1 Search, 2 Active, 3 Deactive, 4 Mount
static uint64_t nfp_ev_activate, nfp_ev_deactivate;
// nn::nfp: no NFC reader
static volatile int32_t nfp_state;
static void ov_nfp_initialize(Cpu *c) { plat_xchg32(&nfp_state, 1); ret_x(c, 0); }
static void ov_nfp_finalize(Cpu *c) { plat_xchg32(&nfp_state, 0); ret_x(c, 0); }
static void ov_nfp_state(Cpu *c) { ret_x(c, (uint64_t)nfp_state); }
// Result ListDevices(DeviceHandle *out, int *count, int max)
static void ov_nfp_list(Cpu *c) {
    static int told;
    char lr[96];
    if (told++ < 10) rt_log("nfp: ListDevices from %s -> %s", caller(c, lr, sizeof lr), nfp_reader() ? "one reader" : "none");
    int32_t *count = arg_p(c, 1);
    if (nfp_reader()) {
        uint64_t *out = arg_p(c, 0);
        if (out && arg_x(c, 2) >= 1) out[0] = NFP_HANDLE;
        if (count) *count = 1;
        ret_x(c, 0);
        return;
    }
    if (count) *count = 0;
    ret_x(c, NFP_R_DEVICE_NOT_FOUND);
}
// Result AttachAvailabilityChangeEvent(os::SystemEventType *event)
static void ov_nfp_availability(Cpu *c) {
    uint64_t ev = arg_x(c, 0);
    if (!ev) rt_fatal("nn::nfp::AttachAvailabilityChangeEvent: null event");
    kern_bind_system_event(c, ev, 0);
    ret_x(c, 0);
}
static void ov_nfp_no_device(Cpu *c) {
    static int told;
    char lr[96];
    if (told++ < 40) rt_log("nfp: call from %s -> no device", caller(c, lr, sizeof lr));
    ret_x(c, NFP_R_DEVICE_NOT_FOUND);
}
// KAR_AMIIBO_FIGURE=<amiibo id, 16 hex digits>@<frame> (RELEASE_PLAN 3.10, virtual figure; needs KAR_AMIIBO=1):
// from that frame a figure lies on the reader. Its tag, model, common and register info are made up here (the game
// sees only these answers); its application area lives in amiibo_area.bin beside the exe (the player's data, never
// part of the repository). Calls the figure does not answer yet are logged by name.
static uint64_t fig_id, fig_frame;
static int fig_on = -1;
static uint8_t fig_area[4096];
static uint32_t fig_area_size, fig_area_id;
static int fig_area_have;
static int nfp_figure(void) {
    if (fig_on < 0) {
        const char *e = getenv("KAR_AMIIBO_FIGURE");
        unsigned long long id = 0, fr = 0;
        fig_on = nfp_reader() && e && sscanf(e, "%llx@%llu", &id, &fr) == 2;
        fig_id = id, fig_frame = fr;
        if (fig_on) {
            FILE *f = fopen("amiibo_area.bin", "rb");
            if (f) {
                uint32_t hdr[2];
                if (fread(hdr, 4, 2, f) == 2 && hdr[1] <= sizeof fig_area && fread(fig_area, 1, hdr[1], f) == hdr[1])
                    fig_area_id = hdr[0], fig_area_size = hdr[1], fig_area_have = 1;
                fclose(f);
            }
            rt_log("nfp: virtual figure %016llx from frame %llu (application area %s)", id, fr,
                   fig_area_have ? "kept" : "not created yet");
        }
    }
    return fig_on;
}
static void fig_tick(void) {   // the figure arrives: Search -> Active, the game's activate event fires
    if (!nfp_figure() || nfp_dev_state != 1) return;
    if (__atomic_load_n(&gfx_counters.frames, __ATOMIC_RELAXED) < fig_frame) return;
    plat_xchg32(&nfp_dev_state, 2);
    rt_log("nfp: virtual figure placed on the reader");
    if (nfp_ev_activate) kern_signal_system_event(nfp_ev_activate);
}
static void ov_nfp_device_state(Cpu *c) {   // GetDeviceState
    fig_tick();
    ret_x(c, nfp_reader() ? (uint64_t)nfp_dev_state : 0);
}
static void fig_log(Cpu *c, const char *what, uint64_t r) {
    static int told;
    char lr[96];
    if (told++ < 60) rt_log("nfp: %s from %s -> %#llx", what, caller(c, lr, sizeof lr), (unsigned long long)r);
}
#define FIG_OR_NONE(c) do { if (!nfp_figure() || nfp_dev_state < 2) { ov_nfp_no_device(c); return; } } while (0)
#define NFP_R_AREA_NOT_INIT ((128u << 9) | 115u)   // application area not created yet
// Result GetTagInfo(TagInfo *, const DeviceHandle &): TagInfo 0x58 bytes (uuid[10], length, ..., protocol, type)
static void ov_nfp_tag(Cpu *c) {
    FIG_OR_NONE(c);
    uint8_t *t = arg_p(c, 0);
    if (t) {
        memset(t, 0, 0x58);
        for (int i = 0; i < 7; i++) t[i] = (uint8_t)((0x04 + 0x11 * i) ^ (uint8_t)(fig_id >> (i * 8)));
        t[10] = 7;
        uint32_t proto = 1, type = 2;   // NFC-A, type 2 tag (NTAG215)
        memcpy(t + 0x20, &proto, 4), memcpy(t + 0x24, &type, 4);
    }
    fig_log(c, "GetTagInfo", 0);
    ret_x(c, 0);
}
static void ov_nfp_mount(Cpu *c) {
    FIG_OR_NONE(c);
    plat_xchg32(&nfp_dev_state, 4);
    fig_log(c, "Mount", 0);
    ret_x(c, 0);
}
static void ov_nfp_unmount(Cpu *c) {
    FIG_OR_NONE(c);
    plat_xchg32(&nfp_dev_state, 2);
    fig_log(c, "Unmount", 0);
    ret_x(c, 0);
}
// ModelInfo 0x40: character id (u16), variant, type, model number (u16), series, constant 2; from the amiibo id's bytes
static void ov_nfp_model(Cpu *c) {
    FIG_OR_NONE(c);
    uint8_t *m = arg_p(c, 0);
    if (m) {
        uint8_t b[8];
        for (int i = 0; i < 8; i++) b[i] = (uint8_t)(fig_id >> (56 - 8 * i));
        memset(m, 0, 0x40);
        uint16_t ch = (uint16_t)(b[0] << 8 | b[1]), model = (uint16_t)(b[4] << 8 | b[5]);
        memcpy(m, &ch, 2), m[2] = b[2], m[3] = b[3], memcpy(m + 4, &model, 2), m[6] = b[6], m[7] = b[7];
    }
    fig_log(c, "GetModelInfo", 0);
    ret_x(c, 0);
}
// CommonInfo 0x40: last write date (year u16, month, day), write counter, version, application area size
static void ov_nfp_common(Cpu *c) {
    FIG_OR_NONE(c);
    uint8_t *m = arg_p(c, 0);
    if (m) {
        memset(m, 0, 0x40);
        uint16_t y = 2026, n = 1, v = 0;
        uint32_t sz = 0xd8;
        memcpy(m, &y, 2), m[2] = 11, m[3] = 25, memcpy(m + 4, &n, 2), memcpy(m + 6, &v, 2), memcpy(m + 8, &sz, 4);
    }
    fig_log(c, "GetCommonInfo", 0);
    ret_x(c, 0);
}
// RegisterInfo 0x100: Mii (0x58, left empty), creation date, amiibo name (UTF-8), font region
static void ov_nfp_register(Cpu *c) {
    FIG_OR_NONE(c);
    uint8_t *m = arg_p(c, 0);
    if (m) {
        memset(m, 0, 0x100);
        uint16_t y = 2026;
        memcpy(m + 0x58, &y, 2), m[0x5a] = 11, m[0x5b] = 25;
        memcpy(m + 0x5c, "Kirby", 5);
    }
    fig_log(c, "GetRegisterInfo", 0);
    ret_x(c, 0);
}
static void fig_area_save(void) {
    FILE *f = fopen("amiibo_area.bin", "wb");
    if (!f) return;
    uint32_t hdr[2] = {fig_area_id, fig_area_size};
    fwrite(hdr, 4, 2, f), fwrite(fig_area, 1, fig_area_size, f);
    fclose(f);
}
// Result OpenApplicationArea(const DeviceHandle &, uint32_t access id)
static void ov_nfp_open_area(Cpu *c) {
    FIG_OR_NONE(c);
    uint32_t id = (uint32_t)arg_x(c, 1);
    static int64_t miss = -1;   // KAR_AMIIBO_OPEN=<result> (diagnostic): the answer for a figure without this game's area
    if (miss < 0) miss = getenv("KAR_AMIIBO_OPEN") ? strtoll(getenv("KAR_AMIIBO_OPEN"), NULL, 0) : NFP_R_AREA_NOT_INIT;
    uint64_t r = fig_area_have && fig_area_id == id ? 0 : (uint64_t)miss;
    fig_log(c, "OpenApplicationArea", r);
    ret_x(c, r);
}
// Result CreateApplicationArea(const DeviceHandle &, const ApplicationAreaCreateInfo &{u32 access id; void *data; u64 size})
static void ov_nfp_create_area(Cpu *c) {
    FIG_OR_NONE(c);
    const uint8_t *ci = arg_p(c, 1);
    uint32_t id = 0;
    uint64_t data = 0, size = 0;
    if (ci) memcpy(&id, ci, 4), memcpy(&data, ci + 8, 8), memcpy(&size, ci + 16, 8);
    if (size > sizeof fig_area) size = sizeof fig_area;
    memset(fig_area, 0, sizeof fig_area);
    if (data && size) memcpy(fig_area, (const void *)(uintptr_t)data, (size_t)size);
    fig_area_id = id, fig_area_size = (uint32_t)size, fig_area_have = 1;
    fig_area_save();
    rt_log("nfp: CreateApplicationArea id %#x, %llu bytes", id, (unsigned long long)size);
    ret_x(c, 0);
}
// Result GetApplicationArea(void *, size_t *out, const DeviceHandle &, size_t) (also the extended one)
static void ov_nfp_get_area(Cpu *c) {
    FIG_OR_NONE(c);
    uint8_t *dst = arg_p(c, 0);
    uint64_t *outn = arg_p(c, 1), room = arg_x(c, 3);
    uint64_t n = fig_area_size < room ? fig_area_size : room;
    if (dst && n) memcpy(dst, fig_area, (size_t)n);
    if (outn) *outn = n;
    fig_log(c, "GetApplicationArea", fig_area_have ? 0 : NFP_R_AREA_NOT_INIT);
    ret_x(c, fig_area_have ? 0 : NFP_R_AREA_NOT_INIT);
}
// Result SetApplicationArea(const DeviceHandle &, const void *, size_t) (also the extended one)
static void ov_nfp_set_area(Cpu *c) {
    FIG_OR_NONE(c);
    const uint8_t *src = arg_p(c, 1);
    uint64_t n = arg_x(c, 2);
    if (n > sizeof fig_area) n = sizeof fig_area;
    if (src) memcpy(fig_area, src, (size_t)n);
    if (n > fig_area_size) fig_area_size = (uint32_t)n;
    fig_log(c, "SetApplicationArea", 0);
    ret_x(c, 0);
}
static void ov_nfp_flush(Cpu *c) {
    FIG_OR_NONE(c);
    fig_area_save();
    fig_log(c, "Flush", 0);
    ret_x(c, 0);
}
static void ov_nfp_ext_info(Cpu *c) {   // GetExtendedApplicationAreaInfo: layout unknown, logged
    FIG_OR_NONE(c);
    fig_log(c, "GetExtendedApplicationAreaInfo (not answered)", NFP_R_AREA_NOT_INIT);
    ret_x(c, NFP_R_AREA_NOT_INIT);
}
// Result GetNpadId(uint32_t *out, const DeviceHandle &): the controller in use
static void ov_nfp_npad(Cpu *c) {
    if (!nfp_reader()) { ov_nfp_no_device(c); return; }
    uint32_t *out = arg_p(c, 0);
    if (out) *out = ov_handheld() ? 0x20u : 0u;
    ret_x(c, 0);
}
// Result Attach{Activate,Deactivate}Event(os::SystemEventType *, const DeviceHandle &)
static void ov_nfp_attach(Cpu *c, uint64_t *slot) {
    if (!nfp_reader()) { ov_nfp_no_device(c); return; }
    uint64_t ev = arg_x(c, 0);
    if (!ev) rt_fatal("nn::nfp: attach of a null event");
    kern_bind_system_event(c, ev, 0);
    *slot = ev;
    ret_x(c, 0);
}
static void ov_nfp_attach_activate(Cpu *c) { ov_nfp_attach(c, &nfp_ev_activate); }
static void ov_nfp_attach_deactivate(Cpu *c) { ov_nfp_attach(c, &nfp_ev_deactivate); }
static void ov_nfp_start_detection(Cpu *c) {
    if (!nfp_reader()) { ov_nfp_no_device(c); return; }
    rt_log("nfp: StartDetection (%s)", nfp_figure() ? "virtual figure" : "no figure on the virtual reader");
    plat_xchg32(&nfp_dev_state, 1);
    fig_tick();
    ret_x(c, 0);
}
static void ov_nfp_stop_detection(Cpu *c) {
    if (!nfp_reader()) { ov_nfp_no_device(c); return; }
    plat_xchg32(&nfp_dev_state, 0);
    ret_x(c, 0);
}

// nn::ldn (local wireless play, Kirby Air Riders' "Lokales Spiel"): the host has no local wireless, and the SDK's
// version opens ldn:u, which the host does not serve (it ended the game). Initialize succeeds by default, so the game
// stays in its own flow; opening an access point or a station, creating and connecting report the feature as off,
// and a scan finds no group. KAR_LDN_INIT=<result> makes Initialize fail with that result instead (to try other dialogs).
static volatile int32_t ldn_state;   // nn::ldn::State: 0 None, 1 Initialized
static void ov_ldn_initialize(Cpu *c) {
    static int64_t r = -2;
    if (r == -2) r = getenv("KAR_LDN_INIT") ? strtoll(getenv("KAR_LDN_INIT"), NULL, 0) : 0;
    rt_log("ldn: Initialize (no local wireless on the host), result %#llx", (unsigned long long)r);
    if (!r) plat_xchg32(&ldn_state, 1);
    ret_x(c, (uint64_t)r);
}
static void ov_ldn_finalize(Cpu *c) { plat_xchg32(&ldn_state, 0); ret_x(c, 0); }
static void ov_ldn_state(Cpu *c) { ret_x(c, (uint64_t)ldn_state); }
static void ov_ldn_disabled(Cpu *c) {
    static int told;
    if (!told++) rt_log("ldn: local wireless requested; reported as off");
    ret_x(c, LDN_R_DISABLED);
}
// Result Scan(NetworkInfo *out, int *count, int max, const ScanFilter &, int channel)
static void ov_ldn_scan(Cpu *c) {   // nobody nearby: a failing scan left the game's search spinner turning
    int32_t *count = arg_p(c, 1);
    if (count) *count = 0;
    ret_x(c, 0);
}
static void ov_ldn_bad_state(Cpu *c) { ret_x(c, LDN_R_BAD_STATE); }   // GetNetworkInfo: no network

// nn::friends: no friend service (the SDK's version opens friend:u, which the host does not serve; Kirby Air Riders'
// local play lobby reads the friend and blocked lists). Lists are empty, play history is accepted and dropped, the
// registration key is zeros, and profile fetches (online) fail at once.
#define FRIENDS_R_UNAVAILABLE 0x279u   // module 121, description 1
// Result GetFriendList(int *count, Friend *out, const Uid &, int offset, int max, const FriendFilter &)
static void ov_friends_list(Cpu *c) {
    int32_t *count = arg_p(c, 0);
    if (count) *count = 0;
    ret_x(c, 0);
}
// Result GetBlockedUserList(int *count, NetworkServiceAccountId *out, const Uid &, int offset, int max)
static void ov_friends_blocked(Cpu *c) { ov_friends_list(c); }
// Result GetPlayHistoryRegistrationKey(PlayHistoryRegistrationKey *out, const Uid &, bool local): 0x40 bytes
static void ov_friends_ph_key(Cpu *c) {
    uint8_t *out = arg_p(c, 0);
    if (out) memset(out, 0, 0x40);
    ret_x(c, 0);
}
static void ov_friends_unavailable(Cpu *c) { ret_x(c, FRIENDS_R_UNAVAILABLE); }   // GetProfileList (async, online)

// nn::album (capture album: screenshots, replay videos): the SDK's version opens caps services the host does not serve.
// Kirby Air Riders writes replay videos through the movie writer and loads album pictures. Nothing is stored on the
// host yet: saving, writing and loading fail with an album error the game can report, lists are empty.
#define ALBUM_R_UNAVAILABLE 0x4ceu   // module 206, description 2
static void ov_album_fail(Cpu *c) {
    static int told;
    char lr[96];
    if (told++ < 40) rt_log("album: call from %s fails (album not available on the host)", caller(c, lr, sizeof lr));
    ret_x(c, ALBUM_R_UNAVAILABLE);
}
static void album_note(Cpu *c, const char *what) {   // every album call, capped, with its caller
    static int told;
    char lr[96];
    if (told++ < 40) rt_log("album: %s from %s", what, caller(c, lr, sizeof lr));
}
// The movie writer initialises (the replay screen waited for it otherwise); only starting a recording fails.
static volatile int32_t album_mw;
static void ov_album_mw_init(Cpu *c) { album_note(c, "InitializeMovieWriter"); plat_xchg32(&album_mw, 1); ret_x(c, 0); }
static void ov_album_mw_fini(Cpu *c) { album_note(c, "FinalizeMovieWriter"); plat_xchg32(&album_mw, 0); ret_x(c, 0); }
static void ov_album_mw_ready(Cpu *c) { ret_x(c, (uint64_t)album_mw); }   // IsMovieWriterInitialized
static void ov_album_ok(Cpu *c) { album_note(c, "call"); ret_x(c, 0); }
static void ov_album_false(Cpu *c) { ret_x(c, 0); }                    // IsMovieWriterRunning
static void ov_album_work_size(Cpu *c) { ret_x(c, 0x100000); }         // GetMovieWriterRequiredWorkMemorySize
static void ov_album_work_align(Cpu *c) { ret_x(c, 0x1000); }          // ...Alignment
// Result GetExtraMovieFileList(int *count, AlbumFileEntry *out, int max)
static void ov_album_list(Cpu *c) {
    int32_t *count = arg_p(c, 0);
    if (count) *count = 0;
    ret_x(c, 0);
}

// nn::ngc::ProfanityFilter (the SDK's version opens ngc:u): no word list on the host, so nothing is masked.
// Result ProfanityFilter::MaskProfanityWordsInText(int *count, char *text, uint32_t regions): x0 is this
static void ov_ngc_mask(Cpu *c) {
    int32_t *count = arg_p(c, 1);
    if (count) *count = 0;
    ret_x(c, 0);
}
static void ov_void(Cpu *c) { (void)c; }
// int CountNumbers(const char *utf8): ASCII and full-width digits
static void ov_ngc_count_numbers(Cpu *c) {
    const uint8_t *t = arg_p(c, 0);
    int n = 0;
    for (; t && *t; t++) {
        if (*t >= '0' && *t <= '9') n++;
        else if (t[0] == 0xef && t[1] == 0xbc && t[2] >= 0x90 && t[2] <= 0x99) n++, t += 2;   // U+FF10..U+FF19
    }
    ret_x(c, (uint64_t)n);
}

// void err::ShowError(Result): the game's error dialog, logged
static void ov_show_error(Cpu *c) {
    uint32_t r = (uint32_t)arg_x(c, 0);
    char lr[96];
    rt_log("err: game error dialog %04u-%04u (result %#x) from %s", 2000 + (r & 0x1ff), (r >> 9) & 0x1fff, r,
           caller(c, lr, sizeof lr));
}

// ==== SDK-internal initialisation (services.c)
static void ov_diag_startup(Cpu *c) { (void)c; rt_log("diag: host diagnostics"); }
static void ov_aoc_initialize(Cpu *c) { (void)c; rt_log("aoc: %u add-on content(s)", aoc_count()); }
static void ov_aoc_count(Cpu *c) { ret_x(c, aoc_count()); }
// int ListAddOnContent(int *out, int offset, int count): the add-on content indices this machine has, paged. The
// argument layout and the count in the return value are the mangled signature's (EPiii); the buffer is checked to be
// mapped (the host can only probe readability) before a single entry lands in it, because a wrong layout here would corrupt guest memory silently.
static void ov_aoc_list(Cpu *c) {
    int32_t *out = arg_p(c, 0);
    int offset = (int32_t)arg_x(c, 1), count = (int32_t)arg_x(c, 2);
    if (offset < 0 || count < 0) rt_fatal("aoc: ListAddOnContent range %d+%d", offset, count);
    uint32_t ids[AOC_MAX];
    uint32_t n = aoc_list(ids, offset, count < AOC_MAX ? count : AOC_MAX);
    if (n && !(out && plat_mem_readable((uintptr_t)out, n * sizeof *out))) n = 0;   // nothing written, nothing reported
    for (uint32_t i = 0; i < n; i++) out[i] = (int32_t)ids[i];
    ret_x(c, n);
}
static void ov_err_context(Cpu *c) { (void)c; rt_log("err: error contexts stay local"); }
static void ov_pctl_initialize(Cpu *c) { (void)c; rt_log("pctl: no parental controls"); }
static void ov_abort_observer(Cpu *c) { (void)c; rt_log("diag: the host crash reporter observes aborts"); }

// ==== observers (services.c): log, then the guest definition
static void observe(Cpu *c, const char *name) {
    rt_log("ENTER %s", name);
    rt_original(c);
    rt_log("RETURN %s", name);
}
static void obs_os_initialize(Cpu *c) { observe(c, "nnosInitialize"); }
static void obs_sdk_initialize(Cpu *c) { observe(c, "nninitInitializeSdkModule"); }
static void obs_startup(Cpu *c) { observe(c, "nninitStartup"); }
static void obs_main(Cpu *c) { observe(c, "nnMain"); }

// Result os::AllocateAddressRegion(uintptr_t *out, size_t size)
static void obs_address_region(Cpu *c) {
    uint64_t *out = arg_p(c, 0), size = arg_x(c, 1);
    uint32_t r = (uint32_t)rt_original(c);
    if (rt_trace & RT_TRACE_HOSTCALL)   // 20,000 lines a session otherwise, each a write on a game thread
        rt_log("AllocateAddressRegion size %#llx result %#x address %#llx", (unsigned long long)size, r,
           (unsigned long long)(r || !out ? 0 : *out));
}

// Result os::AllocateMemoryPages(uintptr_t address, size_t size)
static void obs_memory_pages(Cpu *c) {
    uint64_t a = arg_x(c, 0), size = arg_x(c, 1);
    uint32_t r = (uint32_t)rt_original(c);
    if (rt_trace & RT_TRACE_HOSTCALL)
        rt_log("AllocateMemoryPages address %#llx size %#llx result %#x", (unsigned long long)a, (unsigned long long)size, r);
}

// ==== nn::account (account.c): one offline local user whose Uid survives restarts in <profile>/account.uid
typedef struct { uint64_t lo, hi; } Uid;
typedef struct { Uid uid; uint64_t token; } UserHandle;
static PlatMutex account_lock = PLAT_MUTEX_INIT;
static Uid local;
static uint64_t tokens[64], next_token = 1;

static void make_dirs(const char *dir) {
    plat_file_mkdir_p(dir);
    if (!plat_dir_exists(dir)) rt_fatal("account: cannot create %s", dir);
}

// Holding account_lock.
static void load_uid(void) {
    if (local.lo || local.hi) return;
    const char *dir = rt_config()->profile;
    char path[1100];
    make_dirs(dir);
    need(snprintf(path, sizeof path, "%s/account.uid", dir) < (int)sizeof path, "account: path too long");
    int64_t size = plat_file_size(path);
    if (size <= 0) {
        do need(plat_random(&local, sizeof local), "account: random uid");
        while (!local.lo && !local.hi);
        need(plat_file_write_atomic(path, &local, sizeof local), "account: persist the local account identity");
        rt_log("account: new local account in %s", path);
    } else {
        uint64_t got = 0;
        uint8_t *b = plat_file_read(path, &got);
        if (b && got == sizeof local) memcpy(&local, b, sizeof local);
        free(b);
        if (got != sizeof local || (!local.lo && !local.hi))
            rt_fatal("account: %s is not a local account identity (16 bytes)", path);
    }
}

// host.h: the save directory of fs_host.c is named after this Uid.
void account_uid(uint64_t out[2]) {
    plat_mutex_lock(&account_lock);
    load_uid();
    out[0] = local.lo;
    out[1] = local.hi;
    plat_mutex_unlock(&account_lock);
}

static int same_uid(const Uid *u) { return u && u->lo == local.lo && u->hi == local.hi; }

// Holding account_lock.
static int valid_handle(const UserHandle *h) {
    if (!h || !same_uid(&h->uid)) return 0;
    for (int i = 0; i < 64; i++)
        if (tokens[i] && tokens[i] == h->token) return 1;
    return 0;
}

// void Initialize()
static void ov_account_initialize(Cpu *c) {
    uint64_t uid[2];
    (void)c;
    account_uid(uid);
}

// bool TryOpenPreselectedUser(UserHandle *out)
static void ov_open_user(Cpu *c) {
    UserHandle *out = arg_p(c, 0);
    if (!out) rt_fatal("nn::account::TryOpenPreselectedUser: null handle");
    plat_mutex_lock(&account_lock);
    load_uid();
    int ok = 0;
    for (int i = 0; i < 64 && !ok; i++)
        if (!tokens[i]) {
            tokens[i] = next_token++;
            *out = (UserHandle){local, tokens[i]};
            ok = 1;
        }
    plat_mutex_unlock(&account_lock);
    ret_x(c, (uint64_t)ok);
}

// void CloseUser(const UserHandle &)
static void ov_close_user(Cpu *c) {
    const UserHandle *h = arg_p(c, 0);
    plat_mutex_lock(&account_lock);
    if (!valid_handle(h)) rt_fatal("nn::account::CloseUser: not an open user handle");
    for (int i = 0; i < 64; i++)
        if (tokens[i] == h->token) tokens[i] = 0;
    plat_mutex_unlock(&account_lock);
}

// Result GetUserId(Uid *out, const UserHandle &)
static void ov_user_id(Cpu *c) {
    Uid *out = arg_p(c, 0);
    plat_mutex_lock_shared(&account_lock);
    int ok = out && valid_handle(arg_p(c, 1));
    if (ok) *out = local;
    plat_mutex_unlock_shared(&account_lock);
    ret_x(c, ok ? 0 : ACCOUNT_R_INVALID);
}

static void ov_cached_account(Cpu *c) {
    plat_mutex_lock_shared(&account_lock);
    int ok = valid_handle(arg_p(c, 1));
    plat_mutex_unlock_shared(&account_lock);
    // The local user has no linked Nintendo Account; the SDK leaves both outputs untouched on failure.
    ret_x(c, ok ? ACCOUNT_R_REGISTRATION_REQUIRED : ACCOUNT_R_INVALID);
}

// Result GetLastOpenedUser(Uid *out): the local user, the only one the host ever opens (Bananza asks after
// TryOpenPreselectedUser)
static void ov_last_opened_user(Cpu *c) {
    Uid *out = arg_p(c, 0);
    if (!out) rt_fatal("nn::account::GetLastOpenedUser: null output");
    plat_mutex_lock_shared(&account_lock);
    *out = local;
    plat_mutex_unlock_shared(&account_lock);
    ret_x(c, 0);
}

// Result GetUserExistence(bool *out, const Uid &)
static void ov_user_existence(Cpu *c) {
    uint8_t *out = arg_p(c, 0);
    const Uid *u = arg_p(c, 1);
    if (!out || !u) { ret_x(c, ACCOUNT_R_INVALID); return; }
    plat_mutex_lock(&account_lock);
    load_uid();
    *out = (uint8_t)same_uid(u);
    plat_mutex_unlock(&account_lock);
    ret_x(c, 0);
}

// Result LoadProfileImage(size_t *out_size, void *buf, size_t buf_size, const Uid &): the user's 256x256 JPEG
// (profile_image.h). The SDK's version reads a profile service the host never opened (Kirby Air Riders' local play
// lobby loads it; reading address 0). A null buffer asks for the size only.
#include "profile_image.h"
// The offline user has no network service account (Nintendo Account link). IsNetworkServiceAccountAvailable says so;
// the calls that need one fail with "unavailable" instead of reading the profile service the host never opened.
#define ACCOUNT_R_NSA_UNAVAILABLE 0x67cu   // module 124, description 3
static void ov_nsa_available(Cpu *c) {
    uint8_t *out = arg_p(c, 0);
    if (out) *out = 0;
    ret_x(c, 0);
}
static void ov_nsa_unavailable(Cpu *c) { ret_x(c, ACCOUNT_R_NSA_UNAVAILABLE); }
static void ov_profile_image(Cpu *c) {
    uint64_t *out_size = arg_p(c, 0);
    uint8_t *buf = arg_p(c, 1);
    uint64_t cap = arg_x(c, 2), n = sizeof profile_image_jpg;
    if (out_size) *out_size = n;
    if (buf) memcpy(buf, profile_image_jpg, n < cap ? n : cap);
    ret_x(c, 0);
}
// Result GetNickname(Nickname *out, const Uid &): 33 bytes, NUL-terminated UTF-8
static void ov_nickname(Cpu *c) {
    char *out = arg_p(c, 0);
    plat_mutex_lock(&account_lock);
    load_uid();
    int ok = out && same_uid(arg_p(c, 1));
    plat_mutex_unlock(&account_lock);
    if (ok) {
        memset(out, 0, 33);
        memcpy(out, "Local", 5);
    }
    ret_x(c, ok ? 0 : ACCOUNT_R_INVALID);
}

// ==== nn::time (time_host.c): the host clock and time zone. User and network clocks follow the host wall clock; the
// steady clock counts seconds since Windows started, with one random source id per process. ClockSnapshot has the
// public 0xD0-byte layout, because game code reads its fields through inline accessors.
typedef struct { int64_t value; uint8_t source[16]; } SteadyClockTimePoint;
typedef struct { int64_t offset; SteadyClockTimePoint point; } SystemClockContext;
typedef struct { int16_t year; int8_t month, day, hour, minute, second, pad; } CalendarTime;
typedef struct { int32_t day_of_week, day_of_year; char name[8]; uint8_t dst, pad[3]; int32_t utc_offset; } CalendarInfo;
typedef struct {
    SystemClockContext user, network;
    int64_t user_time, network_time;
    CalendarTime user_calendar, network_calendar;
    CalendarInfo user_info, network_info;
    SteadyClockTimePoint steady;
    char location[0x24];
    uint8_t automatic_correction, type, pad[2];
} ClockSnapshot;
_Static_assert(sizeof(SteadyClockTimePoint) == 0x18 && sizeof(CalendarTime) == 8 && sizeof(CalendarInfo) == 0x18,
               "nn::time types");
_Static_assert(sizeof(ClockSnapshot) == 0xd0, "nn::time::ClockSnapshot");

static uint8_t source_id[16];
static volatile int32_t time_ready;
static PlatOnce source_once = PLAT_ONCE_INIT;

static void make_source(void *param) {
    (void)param;
    need(plat_random(source_id, sizeof source_id), "time: source id");
    plat_tz_west();   // reads the zone once, before the first localtime
    return;
}

static SteadyClockTimePoint steady_now(void) {
    plat_once(&source_once, make_source, NULL);
    SteadyClockTimePoint p = {(int64_t)(plat_now_ms() / 1000), {0}};
    memcpy(p.source, source_id, 16);
    return p;
}

static int64_t posix_now(void) { return (int64_t)time(NULL); }

// Days since 1970-01-01 of a proleptic Gregorian date, and back (H. Hinnant's civil calendar algorithms).
static int64_t days_from_civil(int64_t y, unsigned m, unsigned d) {
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

static void civil_from_days(int64_t z, int64_t *y, unsigned *m, unsigned *d) {
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = (int64_t)yoe + era * 400 + (*m <= 2);
}

static int64_t floor_div(int64_t a, int64_t b) { return a / b - (a % b != 0 && (a < 0) != (b < 0)); }

// UTC calendar fields of a POSIX time. 0 if the year does not fit CalendarTime.
static int utc_calendar(int64_t t, CalendarTime *c, CalendarInfo *info) {
    int64_t days = floor_div(t, 86400), sec = t - days * 86400, y;
    unsigned m, d;
    civil_from_days(days, &y, &m, &d);
    *c = (CalendarTime){(int16_t)y, (int8_t)m, (int8_t)d, (int8_t)(sec / 3600), (int8_t)(sec / 60 % 60),
                        (int8_t)(sec % 60), 0};
    if (info) {
        memset(info, 0, sizeof *info);
        info->day_of_week = (int32_t)(days + 4 - floor_div(days + 4, 7) * 7);   // 1970-01-01 was a Thursday
        info->day_of_year = (int32_t)(days - days_from_civil(y, 1, 1));
        memcpy(info->name, "UTC", 3);
    }
    return y >= -32768 && y <= 32767;
}

// Local calendar fields of a POSIX time in the Windows time zone. The zone name is "UTC" or the UTC offset ("+03",
// "-0330"), as tzdata names zones without an abbreviation; Windows has no abbreviations. 0 outside localtime's range.
static int local_calendar(int64_t t, CalendarTime *c, CalendarInfo *info) {
    plat_once(&source_once, make_source, NULL);
    struct tm tm;
    if (!plat_localtime(t, &tm)) return 0;
    int64_t as_utc = days_from_civil(tm.tm_year + 1900, (unsigned)tm.tm_mon + 1, (unsigned)tm.tm_mday) * 86400 +
                     tm.tm_hour * 3600 + tm.tm_min * 60 + tm.tm_sec;
    int32_t offset = (int32_t)(as_utc - t);
    *c = (CalendarTime){(int16_t)(tm.tm_year + 1900), (int8_t)(tm.tm_mon + 1), (int8_t)tm.tm_mday, (int8_t)tm.tm_hour,
                        (int8_t)tm.tm_min, (int8_t)tm.tm_sec, 0};
    if (info) {
        memset(info, 0, sizeof *info);
        info->day_of_week = tm.tm_wday;
        info->day_of_year = tm.tm_yday;
        int a = offset < 0 ? -offset : offset;
        if (!offset) memcpy(info->name, "UTC", 3);
        else if (a % 3600) snprintf(info->name, sizeof info->name, "%c%02d%02d", offset < 0 ? '-' : '+', a / 3600, a / 60 % 60);
        else snprintf(info->name, sizeof info->name, "%c%02d", offset < 0 ? '-' : '+', a / 3600);
        info->dst = tm.tm_isdst > 0;
        info->utc_offset = offset;
    }
    return 1;
}

// IANA name of the standard offset: Etc/GMT+5 is UTC-5 (POSIX sign); "UTC" for a zone off whole hours.
static void location_name(char out[0x24]) {
    long west = plat_tz_west();
    memset(out, 0, 0x24);
    if (!west || west % 3600) snprintf(out, 0x24, "UTC");
    else snprintf(out, 0x24, "Etc/GMT%+ld", west / 3600);
}

static void ov_time_initialize(Cpu *c) {
    plat_once(&source_once, make_source, NULL);
    plat_xchg32(&time_ready, 1);
    ret_x(c, 0);
}
static void ov_time_finalize(Cpu *c) { plat_xchg32(&time_ready, 0); ret_x(c, 0); }
static void ov_time_ready(Cpu *c) { ret_x(c, (uint64_t)time_ready); }

// Result StandardUserSystemClock / StandardNetworkSystemClock::GetCurrentTime(PosixTime *out)
static void ov_current_time(Cpu *c) {
    int64_t *out = arg_p(c, 0);
    if (!out) { ret_x(c, TIME_R_INVALID); return; }
    *out = posix_now();
    ret_x(c, 0);
}

// time_point StandardSteadyClock::now(): the int64 seconds in x0 only. The SDK caller (sdk+0x3d1d88) reads x0;
// returning the 0x18-byte struct through x8 would write through a stale pointer (time_host.c).
static void ov_steady_now(Cpu *c) { ret_x(c, (uint64_t)steady_now().value); }

// Result ToCalendarTime(CalendarTime *out, CalendarAdditionalInfo *info, const PosixTime &t): local time
static void ov_to_calendar(Cpu *c) {
    CalendarTime *out = arg_p(c, 0);
    CalendarInfo *info = arg_p(c, 1);
    const int64_t *t = arg_p(c, 2);
    if (!out || !t) { ret_x(c, TIME_R_INVALID); return; }
    CalendarTime ct;
    CalendarInfo ci;
    if (!local_calendar(*t, &ct, &ci)) { ret_x(c, TIME_R_INVALID); return; }
    *out = ct;
    if (info) *info = ci;
    ret_x(c, 0);
}

// CalendarTime ToCalendarTimeInUtc(const PosixTime &t): 8 bytes in x0
static void ov_to_calendar_utc(Cpu *c) {
    const int64_t *t = arg_p(c, 0);
    CalendarTime ct;
    utc_calendar(t ? *t : 0, &ct, NULL);
    uint64_t v;
    memcpy(&v, &ct, 8);
    ret_x(c, v);
}

// PosixTime ToPosixTimeFromUtc(const CalendarTime &c): months out of 1..12 carry into the year, like timegm
static void ov_to_posix_utc(Cpu *c) {
    const CalendarTime *ct = arg_p(c, 0);
    if (!ct) rt_fatal("nn::time::ToPosixTimeFromUtc: null calendar time");
    int64_t mon = ct->month - 1, y = ct->year + floor_div(mon, 12);
    mon -= floor_div(mon, 12) * 12;
    int64_t t = (days_from_civil(y, (unsigned)mon + 1, 1) + ct->day - 1) * 86400 + ct->hour * 3600 + ct->minute * 60 +
                ct->second;
    ret_x(c, (uint64_t)t);
}

// ClockSnapshot::ClockSnapshot()
static void ov_snapshot_init(Cpu *c) {
    ClockSnapshot *s = arg_p(c, 0);
    if (s) memset(s, 0, sizeof *s);
}

// static Result ClockSnapshot::CreateWithStandardSystemClock(ClockSnapshot *out)
static void ov_snapshot_create(Cpu *c) {
    ClockSnapshot *s = arg_p(c, 0);
    if (!s) { ret_x(c, TIME_R_INVALID); return; }
    SteadyClockTimePoint steady = steady_now();
    int64_t now = posix_now();
    ClockSnapshot n = {0};
    n.user = (SystemClockContext){now - steady.value, steady};
    n.network = n.user;
    n.user_time = n.network_time = now;
    if (!local_calendar(now, &n.user_calendar, &n.user_info)) rt_fatal("nn::time: the host clock is out of range");
    n.network_calendar = n.user_calendar;
    n.network_info = n.user_info;
    n.steady = steady;
    location_name(n.location);
    n.automatic_correction = 1;
    *s = n;
    ret_x(c, 0);
}

// Result CalculateSpanBetween(TimeSpan *out, const ClockSnapshot &a, const ClockSnapshot &b): nanoseconds
static void ov_span_between(Cpu *c) {
    int64_t *out = arg_p(c, 0);
    const ClockSnapshot *a = arg_p(c, 1), *b = arg_p(c, 2);
    if (!out || !a || !b) { ret_x(c, TIME_R_INVALID); return; }
    if (memcmp(a->steady.source, b->steady.source, 16)) { ret_x(c, TIME_R_SOURCE_MISMATCH); return; }
    *out = (b->steady.value - a->steady.value) * 1000000000ll;
    ret_x(c, 0);
}

// TimeSpan CalculateStandardUserSystemClockDifferenceByUser(const ClockSnapshot &a, const ClockSnapshot &b): the
// change of the user clock offset between the snapshots (manual adjustments) in nanoseconds
static void ov_user_difference(Cpu *c) {
    const ClockSnapshot *a = arg_p(c, 0), *b = arg_p(c, 1);
    if (!a || !b) rt_fatal("nn::time::CalculateStandardUserSystemClockDifferenceByUser: null snapshot");
    if (memcmp(a->user.point.source, b->user.point.source, 16)) { ret_x(c, 0); return; }
    ret_x(c, (uint64_t)((b->user.offset - a->user.offset) * 1000000000ll));
}

// ==== nn::pl shared fonts (shared_font.c). TotK asks for them only from its font loader, only with Simplified Chinese,
// Korean or Traditional Chinese text, and only for type 0; tools/extract_fonts.py writes
// them from the user's firmware. Each type is read on first use into guest-visible memory as the BFTTF file the pl
// shared memory holds; Address is 8 bytes past the file start (after the BFTTF header) and Size the decoded font size,
// as in MNG. The load state is always Loaded: the game spins until it is, so missing files stop with a named fatal at
// Address/Size instead of a hang. TOTK_SHARED_FONTS=<dir> overrides <romfs>/../../firmware/shared-fonts.
#define SHARED_FONT_TYPES 6
#define BFTTF_MAGIC 0x7f9a0218u
static const char *const font_files[SHARED_FONT_TYPES] = {
    "0-standard.bfttf", "1-chinese-simplified.bfttf", "2-chinese-simplified-extension.bfttf",
    "3-chinese-traditional.bfttf", "4-korean.bfttf", "5-nintendo-extension.bfttf"};
static struct { PlatMutex lock; const uint8_t *file[SHARED_FONT_TYPES]; uint64_t size[SHARED_FONT_TYPES]; } fonts;

const char *ov_shared_font_dir(char *buf, size_t n) {
    const char *e = cfg_get("TOTK_SHARED_FONTS");
    if (e && *e) snprintf(buf, n, "%s", e);
    else {
        char exe[PLAT_PATH_MAX], probe[PLAT_PATH_MAX + 40];   // shared-fonts next to totk.exe (tools/package_build.py), else the repo's
        int len = plat_exe_path(exe, sizeof exe);
        char *cut = len && len < sizeof exe ? plat_last_sep(exe) : NULL;
        if (cut) *cut = 0;
        snprintf(probe, sizeof probe, "%s/shared-fonts/0-standard.bfttf", exe);
        if (cut && plat_file_exists(probe)) snprintf(buf, n, "%s/shared-fonts", exe);
        else snprintf(buf, n, "%s/../../firmware/shared-fonts", rt_config()->romfs);
    }
    return buf;
}

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

// The decoded font size of a BFTTF image, 0 if it is not one: big-endian words XORed with key = word0 ^ BFTTF_MAGIC,
// word1 = font size, then an sfnt (TrueType or OpenType) font (MNG extract_shared_fonts.py bfttf_size).
uint64_t ov_bfttf_size(const uint8_t *p, uint64_t len) {
    if (len < 12) return 0;
    uint32_t key = be32(p) ^ BFTTF_MAGIC, size = be32(p + 4) ^ key, first = be32(p + 8) ^ key;
    return (uint64_t)size + 8 == len && (first == 0x00010000u || first == 0x4f54544fu) ? size : 0;
}

static const char *font_type_name(int64_t t) { return font_files[t] + 2; }

static int64_t font_type(Cpu *c, const char *fn) {
    int64_t t = (int32_t)arg_x(c, 0);
    if (t < 0 || t >= SHARED_FONT_TYPES) rt_fatal("nn::pl::%s: invalid shared font type %lld", fn, (long long)t);
    return t;
}
static void ov_font_state(Cpu *c) { font_type(c, "GetSharedFontLoadState"); ret_x(c, 1); }

// The font of type t, read and checked on first use; a named fatal when it is missing or damaged.
static const uint8_t *font_data(Cpu *c, const char *fn, int64_t t) {
    plat_mutex_lock(&fonts.lock);
    if (!fonts.file[t]) {
        char dir[PLAT_PATH_MAX], path[PLAT_PATH_MAX + 64], lr[96];
        snprintf(path, sizeof path, "%s/%s", ov_shared_font_dir(dir, sizeof dir), font_files[t]);
        FILE *f = fopen(path, "rb");
        if (!f)
            rt_fatal("nn::pl::%s(%lld) from %s: no shared font %s (needed for Chinese and Korean text); run "
                     "tools/extract_fonts.py --firmware <firmware NCA dir> or set TOTK_SHARED_FONTS", fn, (long long)t,
                     caller(c, lr, sizeof lr), path);
        plat_fseek64(f, 0, SEEK_END);
        int64_t len = plat_ftell64(f);
        plat_fseek64(f, 0, SEEK_SET);
        if (len < 12 || len > (64 << 20)) rt_fatal("nn::pl: shared font %s: size %lld", path, (long long)len);
        uint8_t *p = mem_kernel_alloc((uint64_t)len, 16);
        size_t got = fread(p, 1, (size_t)len, f);
        fclose(f);
        uint64_t size = got == (size_t)len ? ov_bfttf_size(p, (uint64_t)len) : 0;
        if (!size) rt_fatal("nn::pl: shared font %s is not a BFTTF font", path);
        fonts.size[t] = size;
        __atomic_store_n(&fonts.file[t], p, __ATOMIC_RELEASE);
        rt_log("pl: shared font %lld (%s): %llu bytes from %s", (long long)t, font_type_name(t),
               (unsigned long long)size, path);
    }
    const uint8_t *p = fonts.file[t];
    plat_mutex_unlock(&fonts.lock);
    return p;
}
static void ov_font_address(Cpu *c) {
    int64_t t = font_type(c, "GetSharedFontAddress");
    ret_x(c, (uint64_t)(uintptr_t)(font_data(c, "GetSharedFontAddress", t) + 8));
}
static void ov_font_size(Cpu *c) {
    int64_t t = font_type(c, "GetSharedFontSize");
    font_data(c, "GetSharedFontSize", t);
    ret_x(c, fonts.size[t]);
}

// ==== nn::pl built-in fonts, Switch 2 (Kirby Air Riders). bool GetBuiltInFontData(BuiltInFontDataOunce *out,
// BuiltInFontTypeOunce type, bool): the game asks for types 0-5 at boot and spins (sleeping ~5 ms) until each says
// ready. The SDK (sdk+0x521190) fills the 0x18-byte out as: +0 and +1 two flag bytes from the platform manager, +8 the
// font's address in pl shared memory, +0x10 its size. The fonts are console system data, not in the game's RomFS.
// KAR_BUILTIN_FONTS=<dir> (default "fonts") serves <dir>/<dump name>.ttf (the user's own, see builtin_font_path), then
// <dir>/<type>.ttf or .otf; otherwise a font already installed in
// Windows stands in (%WINDIR%/Fonts/segoeui.ttf, then arial.ttf; elsewhere Noto or DejaVu Sans), read in place and never copied or shipped. The stand-in
// has no CJK glyphs, and whether the game wants a plain sfnt (as here) or an obfuscated one is unverified.
#define BUILTIN_FONT_TYPES 6
static struct { PlatMutex lock; const uint8_t *data[BUILTIN_FONT_TYPES]; uint64_t size[BUILTIN_FONT_TYPES]; } builtin;

static int builtin_font_path(int64_t t, char *path, size_t n) {
    const char *dir = cfg_get("KAR_BUILTIN_FONTS");
    if (!dir || !*dir) dir = "fonts";   // next to kar.exe: 5.ttf, the button-symbol stand-in (tools/make_kar_buttonfont.py)
    if (dir && *dir) {
        // The user's own console fonts first, under the names console font dumpers write (the shared font types in
        // order), so a dumped FontNintendoExtended.ttf wins over the generated 5.ttf stand-in.
        static const char *const dumped[BUILTIN_FONT_TYPES] = {
            "FontStandard", "FontChineseSimplified", "FontExtendedChineseSimplified", "FontChineseTraditional",
            "FontKorean", "FontNintendoExtended"};
        snprintf(path, n, "%s/%s.ttf", dir, dumped[t]);
        if (plat_file_exists(path)) return 1;
        static const char *const ext[] = {"ttf", "otf"};
        for (int i = 0; i < 2; i++) {
            snprintf(path, n, "%s/%lld.%s", dir, (long long)t, ext[i]);
            if (plat_file_exists(path)) return 1;
        }
    }
    const char *win = getenv("WINDIR");
    if (win && *win) {
        static const char *const stand_in[] = {"segoeui.ttf", "arial.ttf"};
        for (int i = 0; i < 2; i++) {
            snprintf(path, n, "%s/Fonts/%s", win, stand_in[i]);
            if (plat_file_exists(path)) return 1;
        }
    }
#ifndef _WIN32
    {   // Linux and macOS: a sans font the system ships stands in the same way (SteamOS has Noto Sans and DejaVu Sans)
        static const char *const stand_in[] = {"/usr/share/fonts/noto/NotoSans-Regular.ttf",
                                               "/usr/share/fonts/TTF/DejaVuSans.ttf",
                                               "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                                               "/System/Library/Fonts/Supplemental/Arial.ttf"};
        for (int i = 0; i < 4; i++) {
            snprintf(path, n, "%s", stand_in[i]);
            if (plat_file_exists(path)) return 1;
        }
    }
#endif
    return 0;
}

// Button symbols per pad and keyboard (RELEASE_PLAN 17.11). The generated button font (tools/make_kar_buttonfont.py)
// draws every known button code as a composite glyph of one component and carries the other styles as plain glyphs;
// <font>.map beside it lists each code's Switch button and the file offset of its component's glyph index, and the id
// of every style glyph. TOTK_BUTTON_GLYPHS (auto, switch, xbox, playstation, keyboard; read once, when the game loads
// the font at boot) points each component at the symbol of the pad input or key that button is bound to (input_map,
// with the pad layout of TOTK_PAD_LAYOUT), so the game's text shows what to press. auto: the open gamepad's kind, the
// keyboard without one. A user's dumped console font has no map and keeps its own symbols.
static uint32_t sfnt_be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void sfnt_put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24), p[1] = (uint8_t)(v >> 16), p[2] = (uint8_t)(v >> 8), p[3] = (uint8_t)v; }
static uint32_t sfnt_sum(const uint8_t *p, uint32_t len) {   // the table checksum: big-endian words, zero-padded
    uint32_t sum = 0;
    for (uint32_t i = 0; i < len; i += 4) {
        uint8_t w[4] = {0, 0, 0, 0};
        memcpy(w, p + i, len - i < 4 ? len - i : 4);
        sum += sfnt_be32(w);
    }
    return sum;
}
// The glyf table's checksum and head's checkSumAdjustment after its bytes changed.
static void sfnt_resum(uint8_t *f, uint64_t len) {
    unsigned n = (unsigned)f[4] << 8 | f[5];
    uint8_t *head = NULL;
    for (unsigned i = 0; i < n && 12 + 16 * (i + 1) <= len; i++) {
        uint8_t *rec = f + 12 + 16 * i;
        uint32_t off = sfnt_be32(rec + 8), tlen = sfnt_be32(rec + 12);
        if ((uint64_t)off + tlen > len) return;
        if (!memcmp(rec, "head", 4)) head = f + off;
        if (!memcmp(rec, "glyf", 4)) sfnt_put32(rec + 4, sfnt_sum(f + off, tlen));
    }
    if (!head) return;
    sfnt_put32(head + 8, 0);
    sfnt_put32(head + 8, 0xB1B0AFBAu - sfnt_sum(f, (uint32_t)len));
}
static const char *glyph_style_name(int k) {
    return k == INPUT_GLYPHS_XBOX ? "xbox" : k == INPUT_GLYPHS_PLAYSTATION ? "playstation" : k == INPUT_GLYPHS_KEYBOARD ? "keyboard" : "switch";
}
// The style glyph for Switch button b in style k ("x_south", "k_e"), or NULL when nothing is bound to it.
static int glyph_for(int k, int b, char *name, size_t n) {
    if (k == INPUT_GLYPHS_KEYBOARD) {
        for (int i = 0; i < input_map.nkeys; i++)
            if (input_map.keys[i].action == b && input_key_name(input_map.keys[i].key))
                return snprintf(name, n, "k_%s", input_key_name(input_map.keys[i].key)), 1;
        return 0;
    }
    int layout = input_pad_layout_pick(cfg_value("TOTK_PAD_LAYOUT"), 0);   // an Xbox or PlayStation pad: east is not A
    for (int i = 0; i < input_map.npads[layout]; i++)
        if (input_map.pads[layout][i].action == b && input_pad_name(input_map.pads[layout][i].pad))
            return snprintf(name, n, "%s_%s", k == INPUT_GLYPHS_PLAYSTATION ? "p" : "x",
                            input_pad_name(input_map.pads[layout][i].pad)), 1;
    return 0;
}
static void button_glyphs(uint8_t *font, uint64_t len, const char *font_path) {
    const char *set = cfg_value("TOTK_BUTTON_GLYPHS");
    int k = !set || !*set || !strcmp(set, "auto") ? input_glyphs_auto()
            : !strcmp(set, "xbox")                ? INPUT_GLYPHS_XBOX
            : !strcmp(set, "playstation")         ? INPUT_GLYPHS_PLAYSTATION
            : !strcmp(set, "keyboard")            ? INPUT_GLYPHS_KEYBOARD
                                                  : INPUT_GLYPHS_SWITCH;
    if (k == INPUT_GLYPHS_SWITCH) return;
    char map[PLAT_PATH_MAX + 64];
    size_t pl = strlen(font_path);
    if (pl < 4 || pl + 1 > sizeof map || strcmp(font_path + pl - 4, ".ttf")) return;
    memcpy(map, font_path, pl - 4), memcpy(map + pl - 4, ".map", 5);
    FILE *f = fopen(map, "rb");
    if (!f) { rt_log("pl: button symbols %s: no %s (a console font keeps its own)", glyph_style_name(k), map); return; }
    static char line[256];
    static struct { char name[24]; unsigned gid; } gl[256];
    static struct { unsigned code; int button; uint64_t at; } sl[64];
    int ng = 0, ns = 0;
    while (fgets(line, sizeof line, f)) {
        unsigned a, gid;
        int b;
        unsigned long long at;
        char nm[24];
        if (sscanf(line, "slot %x %d %llu", &a, &b, &at) == 3 && ns < 64) sl[ns].code = a, sl[ns].button = b, sl[ns++].at = at;
        else if (sscanf(line, "glyph %23s %u", nm, &gid) == 2 && ng < 256) snprintf(gl[ng].name, sizeof gl[ng].name, "%s", nm), gl[ng++].gid = gid;
    }
    fclose(f);
    int done = 0;
    for (int i = 0; i < ns; i++) {
        char want[32];
        if (sl[i].at + 2 > len || !glyph_for(k, sl[i].button, want, sizeof want)) continue;
        for (int g = 0; g < ng; g++)
            if (!strcmp(gl[g].name, want)) {
                font[sl[i].at] = (uint8_t)(gl[g].gid >> 8), font[sl[i].at + 1] = (uint8_t)gl[g].gid;
                done++;
                break;
            }
    }
    if (done) sfnt_resum(font, len);
    rt_log("pl: button symbols %s: %d of %d codes follow the bindings", glyph_style_name(k), done, ns);
}

static void ov_builtin_font(Cpu *c) {
    uint8_t *out = arg_p(c, 0);
    int64_t t = (int32_t)arg_x(c, 1);
    char lr[96];
    if (!out) rt_fatal("nn::pl::GetBuiltInFontData: null output");
    if (t < 0 || t >= BUILTIN_FONT_TYPES)
        rt_fatal("nn::pl::GetBuiltInFontData: font type %lld from %s", (long long)t, caller(c, lr, sizeof lr));
    plat_mutex_lock(&builtin.lock);
    if (!builtin.data[t]) {
        char path[PLAT_PATH_MAX + 64];
        if (!builtin_font_path(t, path, sizeof path))
            rt_fatal("nn::pl::GetBuiltInFontData(%lld): no font; set KAR_BUILTIN_FONTS=<dir> with %lld.ttf",
                     (long long)t, (long long)t);
        FILE *f = fopen(path, "rb");
        if (!f) rt_fatal("nn::pl: built-in font %s cannot be opened", path);
        plat_fseek64(f, 0, SEEK_END);
        int64_t len = plat_ftell64(f);
        plat_fseek64(f, 0, SEEK_SET);
        if (len < 12 || len > (64 << 20)) rt_fatal("nn::pl: built-in font %s: size %lld", path, (long long)len);
        uint8_t *p = mem_kernel_alloc((uint64_t)len, 16);
        size_t got = fread(p, 1, (size_t)len, f);
        fclose(f);
        if (got != (size_t)len) rt_fatal("nn::pl: built-in font %s: short read", path);
        if (t == 5) button_glyphs(p, (uint64_t)len, path);
        builtin.size[t] = (uint64_t)len;
        __atomic_store_n(&builtin.data[t], p, __ATOMIC_RELEASE);
        rt_log("pl: built-in font %lld: %lld bytes from %s", (long long)t, (long long)len, path);
    }
    memset(out, 0, 0x18);
    uint64_t addr = (uint64_t)(uintptr_t)builtin.data[t], size = builtin.size[t];
    memcpy(out + 8, &addr, 8);
    memcpy(out + 0x10, &size, 8);
    plat_mutex_unlock(&builtin.lock);
    ret_x(c, 1);
}

// ==== registration
// ---- Switch 2 oe calls (Donkey Kong Bananza)
// int nn::oe::GetCurrentGraphicsScale(): an enum 0-2; main+0x4686d4 maps it through a float table {3, 12, 16} and
// ignores anything above 2. The host is a docked console with the most to give, so the highest value. Unverified
// against hardware: what the three levels mean is not known.
static void ov_graphics_scale(Cpu *c) { ret_x(c, 2); }
// void nn::oe::SetGraphicsScaleChangedNotificationEnabled(bool): the scale never changes on the host
static void ov_graphics_scale_notify(Cpu *c) { (void)c; }
// void nn::oe::SetAlbumImageOrientation(album::ImageOrientation): there is no capture album
static void ov_album_orientation(Cpu *c) { (void)c; }
// void nn::oe::{Enter,Leave}ExitRequestHandlingSection(): no exit request ever arrives from a host system applet
static void ov_exit_section(Cpu *c) { (void)c; }

HOST_OVERRIDE("_ZN2nn2oe23GetCurrentGraphicsScaleEv", ov_graphics_scale);
HOST_OVERRIDE("_ZN2nn2oe42SetGraphicsScaleChangedNotificationEnabledEb", ov_graphics_scale_notify);
HOST_OVERRIDE("_ZN2nn2oe24SetAlbumImageOrientationENS_5album16ImageOrientationE", ov_album_orientation);
HOST_OVERRIDE("_ZN2nn2oe31EnterExitRequestHandlingSectionEv", ov_exit_section);
HOST_OVERRIDE("_ZN2nn2oe31LeaveExitRequestHandlingSectionEv", ov_exit_section);

HOST_OVERRIDE("_ZN2nn2oe10InitializeEv", ov_oe_initialize);

// nn::crypto::GenerateCryptographicallyRandomBytes(void *buf, size_t n): the SDK asks the csrng service, which is not
// emulated. Kirby Air Riders reaches it at boot through std::random_device and getentropy. Guest addresses are host
// addresses, so the system's generator fills the game's buffer directly.
static void ov_crypto_random(Cpu *c) {
    if (c->x[1]) need(plat_random((void *)(uintptr_t)c->x[0], (size_t)c->x[1]), "crypto: random bytes");
}
HOST_OVERRIDE("_ZN2nn6crypto36GenerateCryptographicallyRandomBytesEPvm", ov_crypto_random);

// nn::oe::GetPseudoDeviceId(nn::util::Uuid *out): the SDK reads it over its applet session, which the host's
// nn::oe::Initialize never opens, so the lifted version dereferences a null session (Kirby Air Riders' nnMain calls
// it early). A per-application id that only has to stay the same between runs: one fixed, non-zero value.
static void ov_pseudo_device_id(Cpu *c) {
    static const uint8_t id[16] = {0x6b, 0x61, 0x72, 0x2d, 0x72, 0x65, 0x63, 0x6f,
                                   0x6d, 0x70, 0x2d, 0x70, 0x63, 0x00, 0x00, 0x01};
    memcpy((void *)(uintptr_t)c->x[0], id, sizeof id);
}
HOST_OVERRIDE("_ZN2nn2oe17GetPseudoDeviceIdEPNS_4util4UuidE", ov_pseudo_device_id);

// void nn::oe::GetDefaultDisplayResolutionChangeEvent(nn::os::SystemEvent *out): the SDK fetches it over the applet
// session, which the host never opens (Kirby Air Riders calls it at boot, right after GetCurrentGraphicsScale). A
// SystemEvent begins with its SystemEventType, so the host binds that to an event of its own. The host's output
// resolution does not change under the game, so the event stays clear.
static void ov_display_resolution_event(Cpu *c) {
    uint64_t ev = arg_x(c, 0);
    if (!ev) rt_fatal("nn::oe::GetDefaultDisplayResolutionChangeEvent: null event");
    kern_bind_system_event(c, ev, 0);
    // A display size from KAR_DISPLAY_RES or the ultrawide setting: report a change once, so the game asks for the size instead of keeping its docked default
    // (ultrawide, RELEASE_PLAN 17.3).
    if (kar_wide_size(NULL, NULL)) kern_signal_system_event(ev);
}
HOST_OVERRIDE("_ZN2nn2oe38GetDefaultDisplayResolutionChangeEventEPNS_2os11SystemEventE", ov_display_resolution_event);

// void nn::oe::GetDefaultDisplayResolution(int *width, int *height): read over the applet session in the SDK (Kirby
// Air Riders calls it at graphics setup). The game's window textures are 2560x1440 and its final composite covers
// the reported display resolution: 1920x1080 left the frame in the top-left three quarters of the swap image. So
// 2560x1440 by default; KAR_DISPLAY_RES=WxH overrides (the host scales the swap image to its window either way).
static void ov_display_resolution(Cpu *c) {
    int32_t *w = arg_p(c, 0), *h = arg_p(c, 1);
    int32_t dw = 2560, dh = 1440;
    int a, b;
    if (kar_wide_size(&a, &b)) dw = a, dh = b;   // KAR_DISPLAY_RES, or the ultrawide setting's output size (kar_wide.c)
    if (w) *w = dw;
    if (h) *h = dh;
    static int told;   // the game asks every frame: the first few calls show the size
    if (told++ < 4) rt_log("oe: GetDefaultDisplayResolution -> %dx%d (caller %#llx)", dw, dh, (unsigned long long)c->x[30]);
}
HOST_OVERRIDE("_ZN2nn2oe27GetDefaultDisplayResolutionEPiS1_", ov_display_resolution);

// The rest of Kirby Air Riders' nn::oe imports, which the SDK sends over the applet session or the gs service:
// - void SetGraphicsTargetFrameRateAuto(): the console picks the frame length (nn::gs); the host paces presents itself.
// - void EnableRecording(), DisableRecording(): video capture of gameplay; the host has none.
// - void SendServerMaintenanceOverlayNotification(PosixTime, PosixTime): a system overlay; nothing to show offline.
static void ov_oe_nothing(Cpu *c) { (void)c; }
// - void RestartProgram(const void *param, size_t size): the system relaunches the game; the host cannot, so it stops
//   with where the request came from.
static void ov_oe_restart(Cpu *c) {
    char lr[96];
    rt_fatal("nn::oe::RestartProgram from %s: the game asked to be restarted; start it again", caller(c, lr, sizeof lr));
}
HOST_OVERRIDE("_ZN2nn2oe30SetGraphicsTargetFrameRateAutoEv", ov_oe_nothing);
HOST_OVERRIDE("_ZN2nn2oe15EnableRecordingEv", ov_oe_nothing);
HOST_OVERRIDE("_ZN2nn2oe16DisableRecordingEv", ov_oe_nothing);
HOST_OVERRIDE("_ZN2nn2oe40SendServerMaintenanceOverlayNotificationENS_4time9PosixTimeES2_", ov_oe_nothing);
HOST_OVERRIDE("_ZN2nn2oe14RestartProgramEPKvm", ov_oe_restart);

// Switch 2 GameChat (nn::chat), which the SDK opens over IPC (Eglantine stubs its chat user client too). Kirby Air
// Riders calls void Initialize() at boot, ignoring the outcome, and bool IsChatting(): the host has no chat session.
static void ov_chat_initialize(Cpu *c) { (void)c; }
static void ov_chat_is_chatting(Cpu *c) { ret_x(c, 0); }
HOST_OVERRIDE("_ZN2nn4chat10InitializeEv", ov_chat_initialize);
HOST_OVERRIDE("_ZN2nn4chat10IsChattingEv", ov_chat_is_chatting);
HOST_OVERRIDE("_ZN2nn2oe17GetDisplayVersionEPNS0_14DisplayVersionE", ov_display_version);
HOST_OVERRIDE("_ZN2nn2oe18GetDesiredLanguageEv", ov_desired_language);
HOST_OVERRIDE("_ZN2nn2oe27SetPerformanceConfigurationENS0_15PerformanceModeEi", ov_performance_config);
HOST_OVERRIDE("_ZN2nn2oe15SetCpuBoostModeENS0_12CpuBoostModeE", ov_cpu_boost);
HOST_OVERRIDE("_ZN2nn2oe16GetOperationModeEv", ov_operation_mode);
HOST_OVERRIDE("_ZN2nn2oe18GetPerformanceModeEv", ov_performance_mode);
HOST_OVERRIDE("_ZN2nn2oe20SetFocusHandlingModeENS0_17FocusHandlingModeE", ov_focus_mode);
HOST_OVERRIDE("_ZN2nn2oe20GetCurrentFocusStateEv", ov_focus_state);
HOST_OVERRIDE("_ZN2nn2oe28SetResumeNotificationEnabledEb", ov_resume_enabled);
HOST_OVERRIDE("_ZN2nn2oe42SetOperationModeChangedNotificationEnabledEb", ov_operation_enabled);
HOST_OVERRIDE("_ZN2nn2oe44SetPerformanceModeChangedNotificationEnabledEb", ov_performance_enabled);

HOST_OVERRIDE("_ZN2nn6applet23GetPreviousProgramIndexEv", ov_previous_program);
HOST_OVERRIDE("_ZN2nn6applet23GetAppletResourceUserIdEv", ov_aruid);
HOST_OVERRIDE("_ZN2nn2am23GetAppletResourceUserIdEv", ov_aruid);
HOST_OVERRIDE("_ZN2nn2oe21TryPopLaunchParameterEPmPvm", ov_launch_parameter);
HOST_OVERRIDE("_ZN2nn2oe24GetExpectedVolumeBalanceEPfS1_", ov_get_balance);
HOST_OVERRIDE("_ZN2nn2oe24SetExpectedVolumeBalanceEff", ov_set_balance);
HOST_OVERRIDE("_ZN2nn2oe25GetProgramTotalActiveTimeEv", ov_active_time);
HOST_OVERRIDE("_ZN2nn2oe38SetUserInactivityDetectionTimeExtendedEb", ov_inactivity_extended);
HOST_OVERRIDE("_ZN2nn2oe44SetUserInactivityDetectionTimeExtendedUnsafeEb", ov_inactivity_extended);
HOST_OVERRIDE("_ZN2nn2oe17FinishStartupLogoEv", ov_finish_logo);
HOST_OVERRIDE("_ZN2nn2oe25TryPopNotificationMessageEPj", ov_try_pop);
HOST_OVERRIDE("_ZN2nn2oe22PopNotificationMessageEv", ov_pop);
HOST_OVERRIDE("_ZN2nn5prepo10PlayReport4SaveEv", ov_report_save);
HOST_OVERRIDE("_ZN2nn4nifm10InitializeEv", ov_nifm_initialize);
HOST_OVERRIDE("_ZN2nn4nifm27SubmitNetworkRequestAndWaitEv", ov_nifm_submit);
HOST_OVERRIDE("_ZN2nn4nifm18IsNetworkAvailableEv", ov_nifm_unavailable);
HOST_OVERRIDE("_ZN2nn4nifm31HandleNetworkRequestErrorResultEv", ov_nifm_unavailable);
HOST_OVERRIDE("_ZN2nn4nifm20SubmitNetworkRequestEv", ov_nifm_submit);
HOST_OVERRIDE("_ZN2nn4nifm22IsNetworkRequestOnHoldEv", ov_nifm_unavailable);
HOST_OVERRIDE("_ZN2nn4nifm20CancelNetworkRequestEv", ov_nifm_nothing);
HOST_OVERRIDE("_ZN2nn4nifm19SetLocalNetworkModeEb", ov_nifm_nothing);
HOST_OVERRIDE("_ZN2nn4nifm26GetCurrentPrimaryIpAddressEPNS_6socket6InAddrE", ov_nifm_no_connection);
HOST_OVERRIDE("_ZN2nn4nifm22GetCurrentProxySettingEPNS0_12ProxySettingE", ov_nifm_no_connection);
HOST_OVERRIDE("_ZN2nn4bcat10InitializeEv", ov_bcat_initialize);
HOST_OVERRIDE("_ZN2nn4bcat25MountDeliveryCacheStorageEv", ov_bcat_mount);
HOST_OVERRIDE("_ZN2nn10streamplay21GetRequiredMemorySizeENS0_14StreamPlayTypeENS0_13StreamingModeEi", ov_streamplay_memory);
HOST_OVERRIDE("_ZN2nn5prepo10PlayReport4SaveERKNS_7account3UidE", ov_report_save);
HOST_OVERRIDE("_ZN2nn5prepo28RequestImmediateTransmissionEv", ov_result_ok);
HOST_OVERRIDE("_ZN2nn5prepo27AddInternetConnectionStatusEPNS0_10PlayReportEPKcS4_S4_", ov_result_ok);
HOST_OVERRIDE("_ZN2nn3nfp10InitializeEv", ov_nfp_initialize);
HOST_OVERRIDE("_ZN2nn3nfp8FinalizeEv", ov_nfp_finalize);
HOST_OVERRIDE("_ZN2nn3nfp8GetStateEv", ov_nfp_state);
HOST_OVERRIDE("_ZN2nn3nfp11ListDevicesEPNS0_12DeviceHandleEPii", ov_nfp_list);
HOST_OVERRIDE("_ZN2nn3nfp29AttachAvailabilityChangeEventEPNS_2os15SystemEventTypeE", ov_nfp_availability);
HOST_OVERRIDE("_ZN2nn3nfp14GetDeviceStateERKNS0_12DeviceHandleE", ov_nfp_device_state);
HOST_OVERRIDE("_ZN2nn7friends13GetFriendListEPiPNS0_6FriendERKNS_7account3UidEiiRKNS0_12FriendFilterE", ov_friends_list);
HOST_OVERRIDE("_ZN2nn7friends18GetBlockedUserListEPiPNS_7account23NetworkServiceAccountIdERKNS2_3UidEii", ov_friends_blocked);
HOST_OVERRIDE("_ZN2nn7friends14AddPlayHistoryERKNS0_26PlayHistoryRegistrationKeyERKNS0_15InAppScreenNameES6_", ov_result_ok);
HOST_OVERRIDE("_ZN2nn7friends29GetPlayHistoryRegistrationKeyEPNS0_26PlayHistoryRegistrationKeyERKNS_7account3UidEb", ov_friends_ph_key);
HOST_OVERRIDE("_ZN2nn7friends14GetProfileListEPNS0_12AsyncContextEPNS0_7ProfileERKNS_7account3UidEPKNS5_23NetworkServiceAccountIdEi", ov_friends_unavailable);
HOST_OVERRIDE("_ZN2nn5album10InitializeEv", ov_album_ok);
HOST_OVERRIDE("_ZN2nn5album8FinalizeEv", ov_album_ok);
HOST_OVERRIDE("_ZN2nn5album14LoadAlbumImageEPiS1_PmPvmS3_mS3_mRKNS0_14AlbumFileEntryE", ov_album_fail);
HOST_OVERRIDE("_ZN2nn5album23LoadAlbumThumbnailImageEPiS1_PmPvmS3_mS3_mRKNS0_14AlbumFileEntryE", ov_album_fail);
HOST_OVERRIDE("_ZN2nn5album21SaveCurrentScreenshotENS0_17AlbumReportOptionE", ov_album_fail);
HOST_OVERRIDE("_ZN2nn5album21InitializeMovieWriterEPvm", ov_album_mw_init);
HOST_OVERRIDE("_ZN2nn5album19FinalizeMovieWriterEv", ov_album_mw_fini);
HOST_OVERRIDE("_ZN2nn5album16AbortMovieWriterEv", ov_album_ok);
HOST_OVERRIDE("_ZN2nn5album24IsMovieWriterInitializedEv", ov_album_mw_ready);
HOST_OVERRIDE("_ZN2nn5album20IsMovieWriterRunningEv", ov_album_false);
HOST_OVERRIDE("_ZN2nn5album21CheckMovieWriterErrorEv", ov_album_ok);
HOST_OVERRIDE("_ZN2nn5album26PrecheckToStartMovieWriterEm", ov_album_fail);
HOST_OVERRIDE("_ZN2nn5album16StartMovieWriterERKNS0_25MovieWriterMovieParameterE", ov_album_fail);
HOST_OVERRIDE("_ZN2nn5album25WriteMp4DataToMovieWriterEmPKvm", ov_album_fail);
HOST_OVERRIDE("_ZN2nn5album17FinishMovieWriterEPNS0_14AlbumFileEntryEPKvmS4_mNS0_9ImageSizeE", ov_album_fail);
HOST_OVERRIDE("_ZN2nn5album36GetMovieWriterRequiredWorkMemorySizeEv", ov_album_work_size);
HOST_OVERRIDE("_ZN2nn5album41GetMovieWriterRequiredWorkMemoryAlignmentEv", ov_album_work_align);
HOST_OVERRIDE("_ZN2nn5album21GetExtraMovieFileListEPiPNS0_14AlbumFileEntryEi", ov_album_list);
HOST_OVERRIDE("_ZN2nn5album20DeleteExtraMovieFileERKNS0_14AlbumFileEntryE", ov_album_fail);
HOST_OVERRIDE("_ZN2nn5album20OpenAlbumMovieStreamEPNS0_17MovieStreamHandleERKNS0_14AlbumFileEntryE", ov_album_fail);
HOST_OVERRIDE("_ZN2nn5album20ReadAlbumMovieStreamEPmPvmNS0_17MovieStreamHandleEl", ov_album_fail);
HOST_OVERRIDE("_ZN2nn5album23GetAlbumMovieStreamSizeEPmNS0_17MovieStreamHandleE", ov_album_fail);
HOST_OVERRIDE("_ZN2nn5album21CloseAlbumMovieStreamENS0_17MovieStreamHandleE", ov_album_ok);
HOST_OVERRIDE("_ZN2nn3ngc15ProfanityFilter10InitializeEPvm", ov_result_ok);
HOST_OVERRIDE("_ZN2nn3ngc15ProfanityFilter11SetMaskModeENS1_8MaskModeE", ov_result_ok);
HOST_OVERRIDE("_ZN2nn3ngc15ProfanityFilter15SkipAtSignCheckENS1_8SkipModeE", ov_result_ok);
HOST_OVERRIDE("_ZN2nn3ngc15ProfanityFilter24MaskProfanityWordsInTextEPiPcj", ov_ngc_mask);
HOST_OVERRIDE("_ZN2nn3ngc15ProfanityFilterD1Ev", ov_void);
HOST_OVERRIDE("_ZN2nn3ngc12CountNumbersEPKc", ov_ngc_count_numbers);
HOST_OVERRIDE("_ZN2nn3ldn10InitializeEv", ov_ldn_initialize);
HOST_OVERRIDE("_ZN2nn3ldn8FinalizeEv", ov_ldn_finalize);
HOST_OVERRIDE("_ZN2nn3ldn8GetStateEv", ov_ldn_state);
HOST_OVERRIDE("_ZN2nn3ldn15OpenAccessPointEv", ov_ldn_disabled);
HOST_OVERRIDE("_ZN2nn3ldn11OpenStationEv", ov_ldn_disabled);
HOST_OVERRIDE("_ZN2nn3ldn13CreateNetworkERKNS0_13NetworkConfigERKNS0_14SecurityConfigERKNS0_10UserConfigE", ov_ldn_disabled);
HOST_OVERRIDE("_ZN2nn3ldn7ConnectERKNS0_11NetworkInfoERKNS0_14SecurityConfigERKNS0_10UserConfigEiNS0_13ConnectOptionE", ov_ldn_disabled);
HOST_OVERRIDE("_ZN2nn3ldn4ScanEPNS0_11NetworkInfoEPiiRKNS0_10ScanFilterEi", ov_ldn_scan);
HOST_OVERRIDE("_ZN2nn3ldn14GetNetworkInfoEPNS0_11NetworkInfoE", ov_ldn_bad_state);
HOST_OVERRIDE("_ZN2nn3ldn14GetNetworkInfoEPNS0_11NetworkInfoEPNS0_16NodeLatestUpdateEi", ov_ldn_bad_state);
HOST_OVERRIDE("_ZN2nn3ldn10DisconnectEv", ov_result_ok);
HOST_OVERRIDE("_ZN2nn3ldn12CloseStationEv", ov_result_ok);
HOST_OVERRIDE("_ZN2nn3ldn14DestroyNetworkEv", ov_result_ok);
HOST_OVERRIDE("_ZN2nn3ldn16CloseAccessPointEv", ov_result_ok);
HOST_OVERRIDE("_ZN2nn3ldn11SetProtocolENS0_8ProtocolE", ov_result_ok);
HOST_OVERRIDE("_ZN2nn3ldn16SetAdvertiseDataEPKvm", ov_result_ok);
HOST_OVERRIDE("_ZN2nn3ldn22SetStationAcceptPolicyENS0_12AcceptPolicyE", ov_result_ok);
HOST_OVERRIDE("_ZN2nn3nfp5MountERKNS0_12DeviceHandleENS0_9ModelTypeENS0_11MountTargetE", ov_nfp_mount);
HOST_OVERRIDE("_ZN2nn3nfp9GetNpadIdEPjRKNS0_12DeviceHandleE", ov_nfp_npad);
HOST_OVERRIDE("_ZN2nn3nfp19AttachActivateEventEPNS_2os15SystemEventTypeERKNS0_12DeviceHandleE", ov_nfp_attach_activate);
HOST_OVERRIDE("_ZN2nn3nfp21AttachDeactivateEventEPNS_2os15SystemEventTypeERKNS0_12DeviceHandleE", ov_nfp_attach_deactivate);
// Kirby Air Riders' amiibo forms: the extended-area initialisation as Initialize; with no reader, every device
// operation and amiibo settings applet answers "device not found", as the others above.
HOST_OVERRIDE("_ZN2nn3nfp37InitializeWithExtendedApplicationAreaEv", ov_nfp_initialize);
HOST_OVERRIDE("_ZN2nn3nfp5MountERKNS0_12DeviceHandleENS0_9ModelTypeE", ov_nfp_mount);
HOST_OVERRIDE("_ZN2nn3nfp7UnmountERKNS0_12DeviceHandleE", ov_nfp_unmount);
HOST_OVERRIDE("_ZN2nn3nfp19OpenApplicationAreaERKNS0_12DeviceHandleEj", ov_nfp_open_area);
HOST_OVERRIDE("_ZN2nn3nfp18GetApplicationAreaEPvPmRKNS0_12DeviceHandleEm", ov_nfp_get_area);
HOST_OVERRIDE("_ZN2nn3nfp18SetApplicationAreaERKNS0_12DeviceHandleEPKvm", ov_nfp_set_area);
HOST_OVERRIDE("_ZN2nn3nfp30GetExtendedApplicationAreaInfoEPNS0_27ExtendedApplicationAreaInfoERKNS0_12DeviceHandleE",
              ov_nfp_ext_info);
HOST_OVERRIDE("_ZN2nn3nfp26GetExtendedApplicationAreaEPvPmRKNS0_12DeviceHandleEm", ov_nfp_get_area);
HOST_OVERRIDE("_ZN2nn3nfp26SetExtendedApplicationAreaERKNS0_12DeviceHandleEPKvm", ov_nfp_set_area);
HOST_OVERRIDE("_ZN2nn3nfp5FlushERKNS0_12DeviceHandleE", ov_nfp_flush);
HOST_OVERRIDE("_ZN2nn3nfp7RestoreERKNS0_12DeviceHandleE", ov_nfp_no_device);
HOST_OVERRIDE("_ZN2nn3nfp21CreateApplicationAreaERKNS0_12DeviceHandleERKNS0_25ApplicationAreaCreateInfoE",
              ov_nfp_create_area);
HOST_OVERRIDE("_ZN2nn3nfp15GetRegisterInfoEPNS0_12RegisterInfoERKNS0_12DeviceHandleE", ov_nfp_register);
HOST_OVERRIDE("_ZN2nn3nfp13GetCommonInfoEPNS0_10CommonInfoERKNS0_12DeviceHandleE", ov_nfp_common);
HOST_OVERRIDE("_ZN2nn3nfp29StartNicknameAndOwnerSettingsEPNS0_12DeviceHandleEPbPNS0_12RegisterInfoERKNS0_"
              "24AmiiboSettingsStartParamERKNS0_7TagInfoE", ov_nfp_no_device);
HOST_OVERRIDE("_ZN2nn3nfp29StartNicknameAndOwnerSettingsEPNS0_12DeviceHandleEPbPNS0_12RegisterInfoERKNS0_"
              "24AmiiboSettingsStartParamERKNS0_7TagInfoERKS4_", ov_nfp_no_device);
HOST_OVERRIDE("_ZN2nn3nfp13StartRestorerEPNS0_12DeviceHandleERKNS0_24AmiiboSettingsStartParamERKNS0_7TagInfoE",
              ov_nfp_no_device);
HOST_OVERRIDE("_ZN2nn3nfp19StartGameDataEraserEPNS0_12DeviceHandleERKNS0_24AmiiboSettingsStartParamERKNS0_7TagInfoE",
              ov_nfp_no_device);
HOST_OVERRIDE("_ZN2nn3nfp14StartDetectionERKNS0_12DeviceHandleE", ov_nfp_start_detection);
HOST_OVERRIDE("_ZN2nn3nfp13StopDetectionERKNS0_12DeviceHandleE", ov_nfp_stop_detection);
HOST_OVERRIDE("_ZN2nn3nfp10GetTagInfoEPNS0_7TagInfoERKNS0_12DeviceHandleE", ov_nfp_tag);
HOST_OVERRIDE("_ZN2nn3nfp12GetModelInfoEPNS0_9ModelInfoERKNS0_12DeviceHandleE", ov_nfp_model);
HOST_OVERRIDE("_ZN2nn3err9ShowErrorENS_6ResultE", ov_show_error);

HOST_OVERRIDE("nndiagStartup", ov_diag_startup);
HOST_OVERRIDE("_ZN2nn3aoc10InitializeEv", ov_aoc_initialize);
HOST_OVERRIDE("_ZN2nn3aoc17CountAddOnContentEv", ov_aoc_count);
HOST_OVERRIDE("_ZN2nn3aoc16ListAddOnContentEPiii", ov_aoc_list);
HOST_OVERRIDE("_ZN2nn3err26InitializeContextWriterApiEv", ov_err_context);
HOST_OVERRIDE("_ZN2nn4pctl10InitializeEv", ov_pctl_initialize);
// Kirby Air Riders asks these after A on the title screen. No parental controls: free communication is always allowed
// (both return bool, sdk+0x5187a0 and +0x518710: true when allowed); End has nothing to end.
static void ov_pctl_true(Cpu *c) { ret_x(c, 1); }
static void ov_pctl_none(Cpu *c) { (void)c; }
HOST_OVERRIDE("_ZN2nn4pctl28IsFreeCommunicationAvailableEv", ov_pctl_true);
HOST_OVERRIDE("_ZN2nn4pctl25TryBeginFreeCommunicationEb", ov_pctl_true);
HOST_OVERRIDE("_ZN2nn4pctl20EndFreeCommunicationEv", ov_pctl_none);
HOST_OVERRIDE("_ZN2nn4diag34InitializeApplicationAbortObserverEv", ov_abort_observer);

HOST_OBSERVER("_ZN2nn2os21AllocateAddressRegionEPmm", obs_address_region);
HOST_OBSERVER("_ZN2nn2os19AllocateMemoryPagesEmm", obs_memory_pages);
HOST_OBSERVER("nnosInitialize", obs_os_initialize);
HOST_OBSERVER("nninitInitializeSdkModule", obs_sdk_initialize);
HOST_OBSERVER("nninitStartup", obs_startup);
HOST_OBSERVER("nnMain", obs_main);

HOST_OVERRIDE("_ZN2nn7account10InitializeEv", ov_account_initialize);
HOST_OVERRIDE("_ZN2nn7account22TryOpenPreselectedUserEPNS0_10UserHandleE", ov_open_user);
HOST_OVERRIDE("_ZN2nn7account9CloseUserERKNS0_10UserHandleE", ov_close_user);
HOST_OVERRIDE("_ZN2nn7account9GetUserIdEPNS0_3UidERKNS0_10UserHandleE", ov_user_id);
HOST_OVERRIDE("_ZN2nn7account29LoadCachedNintendoAccountInfoEPNS0_25CachedNintendoAccountInfoERKNS0_10UserHandleEPvm", ov_cached_account);
HOST_OVERRIDE("_ZN2nn7account17GetLastOpenedUserEPNS0_3UidE", ov_last_opened_user);
HOST_OVERRIDE("_ZN2nn7account16GetUserExistenceEPbRKNS0_3UidE", ov_user_existence);
HOST_OVERRIDE("_ZN2nn7account11GetNicknameEPNS0_8NicknameERKNS0_3UidE", ov_nickname);
HOST_OVERRIDE("_ZN2nn7account16LoadProfileImageEPmPvmRKNS0_3UidE", ov_profile_image);
HOST_OVERRIDE("_ZN2nn7account32IsNetworkServiceAccountAvailableEPbRKNS0_10UserHandleE", ov_nsa_available);
HOST_OVERRIDE("_ZN2nn7account26GetNetworkServiceAccountIdEPNS0_23NetworkServiceAccountIdERKNS0_10UserHandleE", ov_nsa_unavailable);
HOST_OVERRIDE("_ZN2nn7account36EnsureNetworkServiceAccountAvailableERKNS0_10UserHandleE", ov_nsa_unavailable);
HOST_OVERRIDE("_ZN2nn7account37LoadNetworkServiceAccountIdTokenCacheEPmPcmRKNS0_10UserHandleE", ov_nsa_unavailable);
HOST_OVERRIDE("_ZN2nn7account44EnsureNetworkServiceAccountIdTokenCacheAsyncEPNS0_12AsyncContextERKNS0_10UserHandleE", ov_nsa_unavailable);

HOST_OVERRIDE("_ZN2nn4time10InitializeEv", ov_time_initialize);
HOST_OVERRIDE("_ZN2nn4time8FinalizeEv", ov_time_finalize);
HOST_OVERRIDE("_ZN2nn4time13IsInitializedEv", ov_time_ready);
HOST_OVERRIDE("_ZN2nn4time23StandardUserSystemClock14GetCurrentTimeEPNS0_9PosixTimeE", ov_current_time);
HOST_OVERRIDE("_ZN2nn4time26StandardNetworkSystemClock14GetCurrentTimeEPNS0_9PosixTimeE", ov_current_time);
HOST_OVERRIDE("_ZN2nn4time19StandardSteadyClock3nowEv", ov_steady_now);
HOST_OVERRIDE("_ZN2nn4time14ToCalendarTimeEPNS0_12CalendarTimeEPNS0_22CalendarAdditionalInfoERKNS0_9PosixTimeE",
              ov_to_calendar);
HOST_OVERRIDE("_ZN2nn4time19ToCalendarTimeInUtcERKNS0_9PosixTimeE", ov_to_calendar_utc);
HOST_OVERRIDE("_ZN2nn4time18ToPosixTimeFromUtcERKNS0_12CalendarTimeE", ov_to_posix_utc);
HOST_OVERRIDE("_ZN2nn4time13ClockSnapshotC1Ev", ov_snapshot_init);
HOST_OVERRIDE("_ZN2nn4time13ClockSnapshot29CreateWithStandardSystemClockEPS1_", ov_snapshot_create);
HOST_OVERRIDE("_ZN2nn4time20CalculateSpanBetweenEPNS_8TimeSpanERKNS0_13ClockSnapshotES5_", ov_span_between);
HOST_OVERRIDE("_ZN2nn4time48CalculateStandardUserSystemClockDifferenceByUserERKNS0_13ClockSnapshotES3_",
              ov_user_difference);

HOST_OVERRIDE("_ZN2nn2pl22GetSharedFontLoadStateENS0_14SharedFontTypeE", ov_font_state);
HOST_OVERRIDE("_ZN2nn2pl20GetSharedFontAddressENS0_14SharedFontTypeE", ov_font_address);
HOST_OVERRIDE("_ZN2nn2pl17GetSharedFontSizeENS0_14SharedFontTypeE", ov_font_size);
HOST_OVERRIDE("_ZN2nn2pl18GetBuiltInFontDataEPNS0_20BuiltInFontDataOunceENS0_20BuiltInFontTypeOunceEb",
              ov_builtin_font);

// clock_gettime(CLOCK_REALTIME) in Kirby Air Riders' SDK (musl, sdk+0x704550) calls a realtime-clock provider through a
// pointer nn::time registers (sdk+0x92860 -> [sdk+0xe00018]); here that provider fails, std::chrono::system_clock::now
// throws system_error (after pressing A on the title screen) and the unwinder then faults. A failed realtime read is
// answered with the host's UTC time; every other clock and every successful read is left to the SDK.
static void obs_clock_gettime(Cpu *c) {
    uint64_t clk = c->x[0], ts = c->x[1];
    uint64_t r = rt_original(c);
    if ((uint32_t)clk == 0 && (int32_t)r != 0 && ts) {
        uint64_t ns = plat_unix_time_ns();
        int64_t v[2] = {(int64_t)(ns / 1000000000u), (int64_t)(ns % 1000000000u)};
        memcpy((void *)(uintptr_t)ts, v, sizeof v);
        c->x[0] = 0;
        static int told;
        if (!told++) rt_log("time: clock_gettime(CLOCK_REALTIME) failed in the SDK; answered with the host's UTC time");
    }
}
HOST_OBSERVER("clock_gettime", obs_clock_gettime);
