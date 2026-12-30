// Minimal headless PS5 virtual analog controller built on libchiaki (chiaki-ng v1.10.1).
// Reads credentials from stdin JSON/hex or CLI hex args? NO — reads binary creds from a temp fd/stdin
// so rp_key / rp_regist_key NEVER appear on the command line or in logs!
//
// Usage: gt7_vpad --host <ip> --mode <loop|test|once> [--race-sec <N>] [--steer <float>]
//                 [--gas <0..255>] [--start-race] [--no-av] [--verbose]
// Stdin (exact 32 bytes OR hex lines):
//   Line 1: 32 hex chars (16 bytes) for rp_regist_key
//   Line 2: 32 hex chars (16 bytes) for rp_key (morning)
//   Line 3 (optional): 16 hex chars (8 bytes) for psn_account_id

#include <chiaki/session.h>
#include <chiaki/controller.h>
#include <chiaki/discovery.h>
#include <chiaki/log.h>

#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop = 0;
static volatile sig_atomic_t g_connected = 0;
static volatile sig_atomic_t g_quit = 0;

static void on_sig(int sig) {
    (void)sig;
    g_stop = 1;
}

static void on_event(ChiakiEvent *ev, void *user) {
    (void)user;
    if (ev->type == CHIAKI_EVENT_CONNECTED) {
        g_connected = 1;
        fprintf(stdout, "[vpad] CHIAKI_EVENT_CONNECTED\n");
        fflush(stdout);
    } else if (ev->type == CHIAKI_EVENT_QUIT) {
        g_quit = 1;
        if (ev->quit.reason == CHIAKI_QUIT_REASON_STOPPED) {
            g_stop = 1;
        }
        fprintf(stdout, "[vpad] CHIAKI_EVENT_QUIT reason=%s (%s)\n",
                chiaki_quit_reason_string(ev->quit.reason),
                ev->quit.reason_str ? ev->quit.reason_str : "");
        fflush(stdout);
    }
}

static bool on_video_noop(uint8_t *buf, size_t buf_size, int32_t frames_lost, bool frame_recovered, void *user) {
    (void)buf; (void)buf_size; (void)frames_lost; (void)frame_recovered; (void)user;
    return true;
}

static int hex_to_bytes(const char *hex, uint8_t *out, size_t expected_len) {
    size_t len = strlen(hex);
    while (len > 0 && (hex[len - 1] == '\n' || hex[len - 1] == '\r' || hex[len - 1] == ' '))
        len--;
    if (len != expected_len * 2)
        return -1;
    for (size_t i = 0; i < expected_len; i++) {
        unsigned int val = 0;
        if (sscanf(hex + i * 2, "%2x", &val) != 1)
            return -1;
        out[i] = (uint8_t)val;
    }
    return 0;
}

static void sleep_ms(int ms) {
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static void send_state(ChiakiSession *s, ChiakiControllerState *st) {
    chiaki_session_set_controller_state(s, st);
}

static void tap_button(ChiakiSession *s, uint32_t btn, int hold_ms, int after_ms) {
    if (g_stop || g_quit) return;
    ChiakiControllerState st;
    chiaki_controller_state_set_idle(&st);
    st.buttons = btn;
    send_state(s, &st);
    sleep_ms(hold_ms);
    chiaki_controller_state_set_idle(&st);
    send_state(s, &st);
    if (after_ms > 0 && !g_stop && !g_quit)
        sleep_ms(after_ms);
}

static void drive_phase(ChiakiSession *s, double duration_sec, uint8_t gas, int16_t left_x) {
    ChiakiControllerState st;
    chiaki_controller_state_set_idle(&st);
    st.r2_state = gas;
    st.left_x = left_x;
    st.left_y = 0;

    fprintf(stdout, "[vpad] DRIVE start duration=%.1fs r2=%u left_x=%d (%.1f%%)\n",
            duration_sec, (unsigned)gas, (int)left_x, (double)left_x / 32767.0 * 100.0);
    fflush(stdout);

    double end_t = now_sec() + duration_sec;
    int ticks = 0;
    while (!g_stop && !g_quit && now_sec() < end_t) {
        send_state(s, &st);
        sleep_ms(16); // ~60Hz re-assert
        ticks++;
        if (ticks % 600 == 0) { // every ~10s
            double rem = end_t - now_sec();
            if (rem < 0) rem = 0;
            fprintf(stdout, "[vpad] DRIVE alive r2=%u left_x=%d remaining=%.0fs\n",
                    (unsigned)gas, (int)left_x, rem);
            fflush(stdout);
        }
    }

    chiaki_controller_state_set_idle(&st);
    send_state(s, &st);
}

static int current_local_yday(void) {
    time_t now = time(NULL);
    struct tm lt;
    localtime_r(&now, &lt);
    return lt.tm_year * 1000 + lt.tm_yday;
}

static void post_race_retry(ChiakiSession *s, int *last_ticket_day) {
    int today = current_local_yday();
    bool expect_daily_ticket = (*last_ticket_day != today);
    if (expect_daily_ticket) {
        fprintf(stdout, "[vpad] POST-RACE new calendar day detected -> extra CROSS for Daily Marathon Roulette Ticket\n");
        *last_ticket_day = today;
    } else {
        fprintf(stdout, "[vpad] POST-RACE standard sequence (4 CROSS -> CIRCLE -> Exit Replay -> Retry)\n");
    }
    fflush(stdout);
    // 1. Finish -> Standings -> Prize/CRB -> 獎勵 -> Auto-Replay (4 CROSS; +1 CROSS on first finish after midnight)
    tap_button(s, CHIAKI_CONTROLLER_BUTTON_CROSS, 220, 5000);
    tap_button(s, CHIAKI_CONTROLLER_BUTTON_CROSS, 220, 6500);
    tap_button(s, CHIAKI_CONTROLLER_BUTTON_CROSS, 220, 6500);
    if (expect_daily_ticket) {
        tap_button(s, CHIAKI_CONTROLLER_BUTTON_CROSS, 220, 5500);
    }
    tap_button(s, CHIAKI_CONTROLLER_BUTTON_CROSS, 220, 5000);
    // 2. In Auto-Replay: CIRCLE highlights 離開, CROSS exits Replay -> wait 7.5s for [重播, 重試, 離開]
    tap_button(s, CHIAKI_CONTROLLER_BUTTON_MOON, 220, 1500);
    tap_button(s, CHIAKI_CONTROLLER_BUTTON_CROSS, 240, 7500);
    // 3. On [重播, 重試, 離開] (default cursor = 重播): RIGHT x1 -> 重試, CROSS -> starts next race!
    tap_button(s, CHIAKI_CONTROLLER_BUTTON_DPAD_RIGHT, 240, 1000);
    tap_button(s, CHIAKI_CONTROLLER_BUTTON_CROSS, 240, 6000);
    // 4. Safety fallback: if somehow on Pre-race (cursor = 開始), wake/click 開始 (harmless during rolling start)
    tap_button(s, CHIAKI_CONTROLLER_BUTTON_CROSS, 220, 1500);
}

int main(int argc, char **argv) {
    const char *host = NULL;
    const char *mode = "loop";
    double race_sec = 1200.0;
    double steer = 0.18;
    int gas_int = 255;
    bool start_race = false;
    bool need_daily_ticket = false;
    bool no_av = false;
    bool verbose = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--host") == 0 && i + 1 < argc) host = argv[++i];
        else if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) mode = argv[++i];
        else if (strcmp(argv[i], "--race-sec") == 0 && i + 1 < argc) race_sec = atof(argv[++i]);
        else if (strcmp(argv[i], "--steer") == 0 && i + 1 < argc) steer = atof(argv[++i]);
        else if (strcmp(argv[i], "--gas") == 0 && i + 1 < argc) gas_int = atoi(argv[++i]);
        else if (strcmp(argv[i], "--start-race") == 0) start_race = true;
        else if (strcmp(argv[i], "--need-daily-ticket") == 0) need_daily_ticket = true;
        else if (strcmp(argv[i], "--no-av") == 0) no_av = true;
        else if (strcmp(argv[i], "--verbose") == 0) verbose = true;
        else {
            fprintf(stderr, "Unknown arg: %s\n", argv[i]);
            return 2;
        }
    }
    if (!host) {
        fprintf(stderr, "Missing --host\n");
        return 2;
    }
    if (steer < -1.0) steer = -1.0;
    if (steer > 1.0) steer = 1.0;
    if (gas_int < 0) gas_int = 0;
    if (gas_int > 255) gas_int = 255;

    char line1[128] = {0}, line2[128] = {0}, line3[128] = {0};
    if (!fgets(line1, sizeof(line1), stdin) || !fgets(line2, sizeof(line2), stdin)) {
        fprintf(stderr, "Expected regist_key hex and rp_key hex on stdin\n");
        return 2;
    }
    uint8_t regist_key[0x10] = {0};
    uint8_t morning[0x10] = {0};
    uint8_t psn_id[8] = {0};
    if (hex_to_bytes(line1, regist_key, 0x10) != 0 || hex_to_bytes(line2, morning, 0x10) != 0) {
        fprintf(stderr, "Invalid hex credential format on stdin\n");
        return 2;
    }
    if (fgets(line3, sizeof(line3), stdin)) {
        hex_to_bytes(line3, psn_id, 8);
    }

    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);

    ChiakiErrorCode err = chiaki_lib_init();
    if (err != CHIAKI_ERR_SUCCESS) {
        fprintf(stderr, "chiaki_lib_init failed: %s\n", chiaki_error_string(err));
        return 1;
    }

    ChiakiLog log;
    uint32_t mask = verbose
        ? (CHIAKI_LOG_ERROR | CHIAKI_LOG_WARNING | CHIAKI_LOG_INFO)
        : (CHIAKI_LOG_ERROR | CHIAKI_LOG_WARNING);
    chiaki_log_init(&log, mask, chiaki_log_cb_print, NULL);

    if (strcmp(mode, "wakeup") == 0) {
        char reg_str[0x11];
        memcpy(reg_str, regist_key, 0x10);
        reg_str[0x10] = '\0';
        uint64_t credential = (uint64_t)strtoull(reg_str, NULL, 16);
        memset(reg_str, 0, sizeof(reg_str));
        memset(regist_key, 0, sizeof(regist_key));
        memset(morning, 0, sizeof(morning));
        fprintf(stdout, "[vpad] Sending PS5 wakeup packet to %s...\n", host);
        fflush(stdout);
        ChiakiErrorCode werr = chiaki_discovery_wakeup(&log, NULL, host, credential, true);
        if (werr != CHIAKI_ERR_SUCCESS) {
            fprintf(stderr, "[vpad] Wakeup failed: %s\n", chiaki_error_string(werr));
            return 1;
        }
        fprintf(stdout, "[vpad] Wakeup packet sent OK\n");
        return 0;
    }

    ChiakiConnectInfo info;
    memset(&info, 0, sizeof(info));
    info.ps5 = true;
    info.host = host;
    memcpy(info.regist_key, regist_key, 0x10);
    memcpy(info.morning, morning, 0x10);
    memcpy(info.psn_account_id, psn_id, sizeof(psn_id));
    chiaki_connect_video_profile_preset(&info.video_profile,
                                        CHIAKI_VIDEO_RESOLUTION_PRESET_360p,
                                        CHIAKI_VIDEO_FPS_PRESET_30);
    info.video_profile_auto_downgrade = true;
    info.audio_video_disabled = no_av ? CHIAKI_AUDIO_VIDEO_DISABLED : CHIAKI_AUDIO_DISABLED;
    info.enable_keyboard = false;
    info.enable_dualsense = false;

    ChiakiSession session;
    err = chiaki_session_init(&session, &info, &log);
    if (err != CHIAKI_ERR_SUCCESS) {
        fprintf(stderr, "chiaki_session_init failed: %s\n", chiaki_error_string(err));
        return 1;
    }
    chiaki_session_set_event_cb(&session, on_event, NULL);
    chiaki_session_set_video_sample_cb(&session, on_video_noop, NULL);

    // Wipe sensitive local copies
    memset(regist_key, 0, sizeof(regist_key));
    memset(morning, 0, sizeof(morning));
    memset(line1, 0, sizeof(line1));
    memset(line2, 0, sizeof(line2));

    fprintf(stdout, "[vpad] Connecting to PS5 %s (no_av=%d)...\n", host, (int)no_av);
    fflush(stdout);

    err = chiaki_session_start(&session);
    if (err != CHIAKI_ERR_SUCCESS) {
        fprintf(stderr, "chiaki_session_start failed: %s\n", chiaki_error_string(err));
        chiaki_session_fini(&session);
        return 1;
    }

    double deadline = now_sec() + 20.0;
    while (!g_connected && !g_quit && !g_stop && now_sec() < deadline) {
        sleep_ms(100);
    }
    if (!g_connected) {
        fprintf(stderr, "[vpad] Timed out or quit before connected\n");
        chiaki_session_stop(&session);
        chiaki_session_join(&session);
        chiaki_session_fini(&session);
        return 1;
    }

    int16_t left_x = (int16_t)(steer * 32767.0);
    uint8_t gas = (uint8_t)gas_int;

    if (strcmp(mode, "test") == 0) {
        if (start_race) {
            sleep_ms(1200);
            tap_button(&session, CHIAKI_CONTROLLER_BUTTON_CROSS, 220, 1200);
            tap_button(&session, CHIAKI_CONTROLLER_BUTTON_CROSS, 220, 500);
        }
        drive_phase(&session, race_sec, gas, left_x);
    } else if (strcmp(mode, "once") == 0) {
        fprintf(stdout, "[vpad] Connected OK (once mode)\n");
        fflush(stdout);
    } else {
        int cycle = 1;
        if (start_race) {
            fprintf(stdout, "[vpad] Waiting 1.2s then pressing CROSS x2 to wake UI & start Race #1...\n");
            fflush(stdout);
            sleep_ms(1200);
            tap_button(&session, CHIAKI_CONTROLLER_BUTTON_CROSS, 220, 1200);
            tap_button(&session, CHIAKI_CONTROLLER_BUTTON_CROSS, 220, 500);
        }
        int last_ticket_day = need_daily_ticket ? -1 : current_local_yday();
        while (!g_stop && !g_quit) {
            fprintf(stdout, "[vpad] === Cycle #%d ===\n", cycle);
            fflush(stdout);
            drive_phase(&session, race_sec, gas, left_x);
            if (g_stop || g_quit) break;
            post_race_retry(&session, &last_ticket_day);
            cycle++;
        }
    }

    ChiakiControllerState idle;
    chiaki_controller_state_set_idle(&idle);
    send_state(&session, &idle);
    chiaki_session_stop(&session);
    chiaki_session_join(&session);
    chiaki_session_fini(&session);
    fprintf(stdout, "[vpad] Clean exit\n");
    return (g_quit && !g_stop) ? 1 : 0;
}
