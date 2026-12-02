#include "keymap.h"

#include <stdio.h>
#include <string.h>

// ---- 変換表（CLAUDE.md の「US→JIS変換表」） ----

typedef enum {
    SHIFT_KEEP = 0,  // ユーザーのShiftのまま（変換しないキー）
    SHIFT_ON,        // PCへはShiftありで送る
    SHIFT_OFF,       // PCへはShiftなしで送る（ユーザーがShiftを押していても外す）
} shift_req_t;

typedef struct {
    uint8_t     us_key;
    bool        us_shift;
    uint8_t     jis_key;
    shift_req_t jis_shift;
} conv_t;

static const conv_t conv_table[] = {
    {0x35, false, 0x2F, SHIFT_ON},   // `  → Shift+@
    {0x35, true,  0x2E, SHIFT_ON},   // ~  → Shift+^
    {0x1F, true,  0x2F, SHIFT_OFF},  // @  → @
    {0x23, true,  0x2E, SHIFT_OFF},  // ^  → ^
    {0x24, true,  0x23, SHIFT_ON},   // &  → Shift+6
    {0x25, true,  0x34, SHIFT_ON},   // *  → Shift+:
    {0x26, true,  0x25, SHIFT_ON},   // (  → Shift+8
    {0x27, true,  0x26, SHIFT_ON},   // )  → Shift+9
    {0x2D, true,  0x87, SHIFT_ON},   // _  → Shift+ろ
    {0x2E, false, 0x2D, SHIFT_ON},   // =  → Shift+-
    {0x2E, true,  0x33, SHIFT_ON},   // +  → Shift+;
    {0x2F, false, 0x30, SHIFT_OFF},  // [  → [
    {0x2F, true,  0x30, SHIFT_ON},   // {  → Shift+[
    {0x30, false, 0x31, SHIFT_OFF},  // ]  → ]
    {0x30, true,  0x31, SHIFT_ON},   // }  → Shift+]
    {0x31, false, 0x87, SHIFT_OFF},  // \  → ろ
    {0x31, true,  0x89, SHIFT_ON},   // |  → Shift+¥
    {0x33, true,  0x34, SHIFT_OFF},  // :  → :
    {0x34, false, 0x24, SHIFT_ON},   // '  → Shift+7
    {0x34, true,  0x1F, SHIFT_ON},   // "  → Shift+2
};

static const conv_t *find_conv(uint8_t key, bool shift) {
    for (size_t i = 0; i < sizeof(conv_table) / sizeof(conv_table[0]); i++) {
        if (conv_table[i].us_key == key && conv_table[i].us_shift == shift) return &conv_table[i];
    }
    return NULL;
}

// ---- 文字の表（ログ用） ----

// 0x04〜0x38 のキーがUS配列で出す文字（Shiftなし / あり）
static const char *const us_plain[] = {
    "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m", "n", "o", "p", "q", "r", "s", "t",
    "u", "v", "w", "x", "y", "z", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0",
    NULL, NULL, NULL, NULL, " ",  // Enter, Esc, BS, Tab, Space
    "-", "=", "[", "]", "\\", NULL, ";", "'", "`", ",", ".", "/",
};
static const char *const us_shifted[] = {
    "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P", "Q", "R", "S", "T",
    "U", "V", "W", "X", "Y", "Z", "!", "@", "#", "$", "%", "^", "&", "*", "(", ")",
    NULL, NULL, NULL, NULL, " ",
    "_", "+", "{", "}", "|", NULL, ":", "\"", "~", "<", ">", "?",
};

// 0x04〜0x38 のキーがJIS配列（Windowsの日本語106/109キー）で出す文字
static const char *const jis_plain[] = {
    "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m", "n", "o", "p", "q", "r", "s", "t",
    "u", "v", "w", "x", "y", "z", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0",
    NULL, NULL, NULL, NULL, " ",
    "-", "^", "@", "[", "]", "]", ";", ":", NULL /* 半角/全角 */, ",", ".", "/",
};
static const char *const jis_shifted[] = {
    "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P", "Q", "R", "S", "T",
    "U", "V", "W", "X", "Y", "Z", "!", "\"", "#", "$", "%", "&", "'", "(", ")", NULL /* Shift+0 は何も出ない */,
    NULL, NULL, NULL, NULL, " ",
    "=", "~", "`", "{", "}", "}", "+", "*", NULL, "<", ">", "?",
};

const char *keymap_us_char(uint8_t key, bool shift) {
    if (key < 0x04 || key > 0x38) return NULL;
    return (shift ? us_shifted : us_plain)[key - 0x04];
}

const char *keymap_jis_char(uint8_t key, bool shift) {
    if (key == 0x87) return shift ? "_" : "\\";      // ろ
    if (key == 0x89) return shift ? "|" : "\\(yen)";  // ¥（日本語フォントでは ¥ と表示される）
    if (key < 0x04 || key > 0x38) return NULL;
    return (shift ? jis_shifted : jis_plain)[key - 0x04];
}

// ---- 状態 ----

// 押されているキー（押した順）。変換の結果は押した瞬間に決めて、離すまで保持する
typedef struct {
    uint8_t     in_key;
    uint8_t     out_key;
    shift_req_t shift;
} pressed_t;

static pressed_t pressed[6];
static int n_pressed = 0;
static hid_kbd_report_t last_out;
static bool enabled = true;
#if WANT_HCI_DUMP
static bool log_enabled = true;   // 調査用のビルド
#else
static bool log_enabled = false;  // 通常版（入力した記号がシリアルに出ないように）
#endif

void keymap_reset(void) {
    n_pressed = 0;
    memset(&last_out, 0, sizeof(last_out));
}

void keymap_set_enabled(bool e) {
    enabled = e;
}

bool keymap_enabled(void) {
    return enabled;
}

void keymap_set_log(bool e) {
    log_enabled = e;
}

bool keymap_log_enabled(void) {
    return log_enabled;
}

static bool report_has_key(const hid_kbd_report_t *r, uint8_t key) {
    for (int i = 0; i < 6; i++) {
        if (r->keys[i] == key) return true;
    }
    return false;
}

// ログで送るキーの番号に添える、JIS配列のキーの名前（英数字と同じ位置のキーは番号だけで足りるので付けない）。
// シリアルにはASCII文字だけを出す。ただし「ろ」はASCIIで表しようがないので、例外として使う
static const char *jis_key_label(uint8_t key) {
    if (key == 0x87) return "(ろ)";
    if (key == 0x89) return "(yen)";
    return "";
}

static void log_new_key(const pressed_t *p, uint8_t user_mods, uint8_t out_mods, bool passthrough_combo) {
    if (!log_enabled) return;
    bool us_shift = (user_mods & HID_MOD_SHIFT) != 0;
    bool pc_shift = (out_mods & HID_MOD_SHIFT) != 0;
    const char *us = keymap_us_char(p->in_key, us_shift);
    if (!us) return;  // 文字を出さないキー（Enterなど）はログに出さない

    // 英字と、Shiftなしの数字は変換と関係ないので出さない
    bool is_letter = p->in_key >= 0x04 && p->in_key <= 0x1D;
    bool is_digit = p->in_key >= 0x1E && p->in_key <= 0x27;
    if (is_letter || (is_digit && !us_shift)) return;

    if (passthrough_combo) {
        printf("[keymap] US: %s'%s' -> not converted (with Ctrl/Alt/Win)\n", us_shift ? "Shift+" : "", us);
        return;
    }
    const char *jis = keymap_jis_char(p->out_key, pc_shift);
    bool ok = jis && strcmp(us, jis) == 0;
    // ¥キーは日本語フォントでは ¥ と表示されるが、文字としては \ と同じ
    if (!ok && jis && strcmp(us, "\\") == 0 && strcmp(jis, "\\(yen)") == 0) ok = true;
    printf("[keymap] US: %s'%s' -> send: 0x%02X%s %s -> JIS PC: '%s' %s\n", us_shift ? "Shift+" : "", us,
           p->out_key, jis_key_label(p->out_key), pc_shift ? "with Shift" : "no Shift", jis ? jis : "(none)",
           ok ? "OK" : "*** MISMATCH");
}

int keymap_process(const hid_kbd_report_t *in, hid_kbd_report_t out[KEYMAP_MAX_OUT]) {
    const uint8_t combo_mods = (uint8_t)~HID_MOD_SHIFT;  // Ctrl・Alt・GUI
    bool user_shift = (in->modifiers & HID_MOD_SHIFT) != 0;
    bool combo = (in->modifiers & combo_mods) != 0;

    // 1. 離されたキーを取り除く
    int n = 0;
    for (int i = 0; i < n_pressed; i++) {
        if (report_has_key(in, pressed[i].in_key)) pressed[n++] = pressed[i];
    }
    n_pressed = n;
    int n_kept = n_pressed;  // 前から押されていたキーの数

    // 2. 新しく押されたキーを、押した順に加える（変換はこの瞬間に決める）
    for (int i = 0; i < 6; i++) {
        uint8_t k = in->keys[i];
        if (k == 0) continue;
        bool known = false;
        for (int j = 0; j < n_pressed; j++) {
            if (pressed[j].in_key == k) known = true;
        }
        if (known || n_pressed >= 6) continue;

        pressed_t p = {.in_key = k, .out_key = k, .shift = SHIFT_KEEP};
        if (enabled && !combo) {
            const conv_t *c = find_conv(k, user_shift);
            if (c) {
                p.out_key = c->jis_key;
                p.shift = c->jis_shift;
            }
        }
        pressed[n_pressed++] = p;
    }

    // 3. PCへ送る修飾キー：最後に押したキーのShiftの要否に合わせる（食い違ったら後に押したキーを優先）
    uint8_t mods = in->modifiers;
    if (n_pressed > 0) {
        shift_req_t req = pressed[n_pressed - 1].shift;
        if (req == SHIFT_ON && !(mods & HID_MOD_SHIFT)) mods |= HID_MOD_LSHIFT;
        if (req == SHIFT_OFF) mods &= (uint8_t)~HID_MOD_SHIFT;
    }

    // 4. PCへ送るキー（同じキーが重なったら1つにする）
    hid_kbd_report_t full = {.modifiers = mods};
    int nk = 0;
    for (int i = 0; i < n_pressed; i++) {
        if (!report_has_key(&full, pressed[i].out_key)) full.keys[nk++] = pressed[i].out_key;
    }

    for (int i = n_kept; i < n_pressed; i++) {
        log_new_key(&pressed[i], in->modifiers, mods, enabled && combo);
    }

    // 5. 新しいキーと同時にShiftが変わるときは、先にShiftだけを切り替えたレポートを送る
    //    （同じレポートで送ると、PCがキーを先に処理して、違う文字になることがある）
    int count = 0;
    bool shift_changed = (mods & HID_MOD_SHIFT) != (last_out.modifiers & HID_MOD_SHIFT);
    if (shift_changed && n_pressed > n_kept) {
        hid_kbd_report_t pre = {.modifiers = mods};
        int np = 0;
        for (int i = 0; i < n_kept; i++) {
            if (!report_has_key(&pre, pressed[i].out_key)) pre.keys[np++] = pressed[i].out_key;
        }
        out[count++] = pre;
    }
    out[count++] = full;
    last_out = full;
    return count;
}
