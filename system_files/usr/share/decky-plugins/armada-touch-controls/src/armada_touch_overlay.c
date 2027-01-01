/*
 * armada-touch-overlay.c
 *
 * Zero-dependency (dlopen libX11 + libcairo) low-latency multi-touch on-screen
 * gamepad overlay for Gamescope / Armada OS tablets (Xiaomi Pad 5 & generic).
 *
 * Architecture:
 *  - Creates a 32-bit ARGB transparent X11 window on Gamescope's DISPLAY (:0)
 *    sized (root_width - 2) x root_height with STEAM_OVERLAY=1 and NO
 *    STEAM_INPUT_FOCUS. In Gamescope's steamcompmgr, any STEAM_OVERLAY=1 window
 *    narrower than root_width without inputFocusMode is composited on the
 *    dedicated notificationWindow plane — 100% independent of BOTH:
 *      * GAMESCOPE_EXTERNAL_OVERLAY (reserved exclusively for MangoHud /
 *        Steam Performance Overlay — works simultaneously at all times!)
 *      * overlayWindow (reserved exclusively for Steam Menu / QAM — never
 *        steals focus or blocks QAM!)
 *  - Monitors Gamescope root properties (GAMESCOPE_FOCUSED_APP, STEAM_INPUT_FOCUS,
 *    STEAM_GAMES_RUNNING, GAMESCOPE_CURSOR_VISIBLE_FEEDBACK) for:
 *      * Instant auto-hide whenever Steam Menu / QAM (AppID 769) opens.
 *      * Universal automatic Menu (Full Gamepad) <-> Gameplay (FlatOut/Racing/
 *        Shooter) switching when a game shows/hides the mouse cursor, paired
 *        with a 1-tap top-bar toggle pill for controller-only menu games.
 *  - Monitors /sys/class/input/event* for physical Bluetooth / USB gamepads
 *    (strictly ignoring virtual/uinput/Steam 28de/InputPlumber devices).
 *  - Hardware evdev multi-touch at full native 240 Hz -> uinput Xbox 360 pad
 *    with zero-drop persistent holds, continuous proportional slide-steering
 *    (FlatOut Android port layout), ribbed metal gas/brake pedals, floating
 *    analog sticks, 8-way D-Pad, and dirty-rect 30 Hz Cairo rendering (<0.2%
 *    CPU on LITTLE cores, 0 FPS impact on games running on Big+Prime cores).
 */

#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* =========================================================================
 * Minimal X11 + Cairo ABI declarations (LP64 aarch64/x86_64 safe, dlopen'd)
 * ========================================================================= */
typedef unsigned long XID;
typedef XID Window;
typedef XID Drawable;
typedef XID Pixmap;
typedef XID Colormap;
typedef XID Cursor;
typedef unsigned long Atom;
typedef unsigned long VisualID;
typedef int Bool;
typedef int Status;
typedef struct _XDisplay Display;
typedef struct _Visual Visual;

typedef struct {
    Visual *visual;
    VisualID visualid;
    int screen;
    int depth;
    int c_class;
    unsigned long red_mask;
    unsigned long green_mask;
    unsigned long blue_mask;
    int colormap_size;
    int bits_per_rgb;
} XVisualInfo;

typedef struct {
    Pixmap background_pixmap;
    unsigned long background_pixel;
    Pixmap border_pixmap;
    unsigned long border_pixel;
    int bit_gravity;
    int win_gravity;
    int backing_store;
    unsigned long backing_planes;
    unsigned long backing_pixel;
    Bool save_under;
    long event_mask;
    long do_not_propagate_mask;
    Bool override_redirect;
    Colormap colormap;
    Cursor cursor;
} XSetWindowAttributes;

typedef struct {
    int type;
    unsigned long serial;
    Bool send_event;
    Display *display;
    Window window;
    Atom atom;
    unsigned long time;
    int state;
    char pad[160];
} XEventAny;

#define X_TrueColor       4
#define X_InputOutput     1
#define X_AllocNone       0
#define X_PropModeReplace 0
#define X_XA_CARDINAL     6UL
#define X_CWBackPixel     (1UL << 1)
#define X_CWBorderPixel   (1UL << 3)
#define X_CWOverrideRedir (1UL << 9)
#define X_CWColormap      (1UL << 13)
#define X_PropertyChangeM (1L << 22)
#define X_PropertyNotify  28

typedef struct _cairo cairo_t;
typedef struct _cairo_surface cairo_surface_t;
typedef struct {
    double x_bearing, y_bearing;
    double width, height;
    double x_advance, y_advance;
} cairo_text_extents_t;

#define CAIRO_FORMAT_ARGB32    0
#define CAIRO_OPERATOR_CLEAR   0
#define CAIRO_OPERATOR_SOURCE  1
#define CAIRO_OPERATOR_OVER    2
#define CAIRO_FONT_SLANT_NORMAL 0
#define CAIRO_FONT_WEIGHT_NORMAL 0
#define CAIRO_FONT_WEIGHT_BOLD   1
#define CAIRO_LINE_CAP_ROUND   1
#define CAIRO_LINE_JOIN_ROUND  1

static struct {
    void *x11_so;
    void *cairo_so;
    Display *(*XOpenDisplay)(const char *);
    int (*XCloseDisplay)(Display *);
    int (*XDefaultScreen)(Display *);
    Window (*XRootWindow)(Display *, int);
    int (*XDisplayWidth)(Display *, int);
    int (*XDisplayHeight)(Display *, int);
    int (*XConnectionNumber)(Display *);
    Status (*XMatchVisualInfo)(Display *, int, int, int, XVisualInfo *);
    Colormap (*XCreateColormap)(Display *, Window, Visual *, int);
    Window (*XCreateWindow)(Display *, Window, int, int, unsigned int, unsigned int,
                            unsigned int, int, unsigned int, Visual *,
                            unsigned long, XSetWindowAttributes *);
    int (*XDestroyWindow)(Display *, Window);
    int (*XFreeColormap)(Display *, Colormap);
    int (*XMapRaised)(Display *, Window);
    int (*XUnmapWindow)(Display *, Window);
    int (*XFlush)(Display *);
    int (*XSync)(Display *, Bool);
    int (*XPending)(Display *);
    int (*XNextEvent)(Display *, void *);
    int (*XSelectInput)(Display *, Window, long);
    Atom (*XInternAtom)(Display *, const char *, Bool);
    int (*XChangeProperty)(Display *, Window, Atom, Atom, int, int,
                           const unsigned char *, int);
    int (*XGetWindowProperty)(Display *, Window, Atom, long, long, Bool, Atom,
                              Atom *, int *, unsigned long *, unsigned long *,
                              unsigned char **);
    int (*XFree)(void *);
    int (*XStoreName)(Display *, Window, const char *);
    int (*(*XSetIOErrorHandler)(int (*)(Display *)))(Display *);
    int (*(*XSetErrorHandler)(int (*)(Display *, void *)))(Display *, void *);

    cairo_surface_t *(*cairo_image_surface_create)(int, int, int);
    cairo_surface_t *(*cairo_xlib_surface_create)(Display *, Drawable, Visual *, int, int);
    void (*cairo_surface_destroy)(cairo_surface_t *);
    void (*cairo_surface_flush)(cairo_surface_t *);
    cairo_t *(*cairo_create)(cairo_surface_t *);
    void (*cairo_destroy)(cairo_t *);
    void (*cairo_set_operator)(cairo_t *, int);
    void (*cairo_set_source_rgba)(cairo_t *, double, double, double, double);
    void (*cairo_set_source_surface)(cairo_t *, cairo_surface_t *, double, double);
    void (*cairo_paint)(cairo_t *);
    void (*cairo_rectangle)(cairo_t *, double, double, double, double);
    void (*cairo_clip)(cairo_t *);
    void (*cairo_set_line_width)(cairo_t *, double);
    void (*cairo_set_line_cap)(cairo_t *, int);
    void (*cairo_set_line_join)(cairo_t *, int);
    void (*cairo_new_path)(cairo_t *);
    void (*cairo_new_sub_path)(cairo_t *);
    void (*cairo_close_path)(cairo_t *);
    void (*cairo_move_to)(cairo_t *, double, double);
    void (*cairo_line_to)(cairo_t *, double, double);
    void (*cairo_arc)(cairo_t *, double, double, double, double, double);
    void (*cairo_fill)(cairo_t *);
    void (*cairo_fill_preserve)(cairo_t *);
    void (*cairo_stroke)(cairo_t *);
    void (*cairo_stroke_preserve)(cairo_t *);
    void (*cairo_save)(cairo_t *);
    void (*cairo_restore)(cairo_t *);
    void (*cairo_select_font_face)(cairo_t *, const char *, int, int);
    void (*cairo_set_font_size)(cairo_t *, double);
    void (*cairo_text_extents)(cairo_t *, const char *, cairo_text_extents_t *);
    void (*cairo_show_text)(cairo_t *, const char *);
} G;

static bool load_graphics_libs(void) {
    G.x11_so = dlopen("libX11.so.6", RTLD_LAZY | RTLD_LOCAL);
    G.cairo_so = dlopen("libcairo.so.2", RTLD_LAZY | RTLD_LOCAL);
    if (!G.x11_so || !G.cairo_so) {
        fprintf(stderr, "armada-touch-overlay: dlopen failed: x11=%p cairo=%p (%s)\n",
                G.x11_so, G.cairo_so, dlerror());
        return false;
    }
#define LOAD_SYM(lib, name) do { \
    G.name = dlsym(lib, #name); \
    if (!G.name) { fprintf(stderr, "missing symbol %s\n", #name); return false; } \
} while (0)
    LOAD_SYM(G.x11_so, XOpenDisplay);
    LOAD_SYM(G.x11_so, XCloseDisplay);
    LOAD_SYM(G.x11_so, XDefaultScreen);
    LOAD_SYM(G.x11_so, XRootWindow);
    LOAD_SYM(G.x11_so, XDisplayWidth);
    LOAD_SYM(G.x11_so, XDisplayHeight);
    LOAD_SYM(G.x11_so, XConnectionNumber);
    LOAD_SYM(G.x11_so, XMatchVisualInfo);
    LOAD_SYM(G.x11_so, XCreateColormap);
    LOAD_SYM(G.x11_so, XCreateWindow);
    LOAD_SYM(G.x11_so, XDestroyWindow);
    LOAD_SYM(G.x11_so, XFreeColormap);
    LOAD_SYM(G.x11_so, XMapRaised);
    LOAD_SYM(G.x11_so, XUnmapWindow);
    LOAD_SYM(G.x11_so, XFlush);
    LOAD_SYM(G.x11_so, XSync);
    LOAD_SYM(G.x11_so, XPending);
    LOAD_SYM(G.x11_so, XNextEvent);
    LOAD_SYM(G.x11_so, XSelectInput);
    LOAD_SYM(G.x11_so, XInternAtom);
    LOAD_SYM(G.x11_so, XChangeProperty);
    LOAD_SYM(G.x11_so, XGetWindowProperty);
    LOAD_SYM(G.x11_so, XFree);
    LOAD_SYM(G.x11_so, XStoreName);
    LOAD_SYM(G.x11_so, XSetIOErrorHandler);
    LOAD_SYM(G.x11_so, XSetErrorHandler);

    LOAD_SYM(G.cairo_so, cairo_image_surface_create);
    LOAD_SYM(G.cairo_so, cairo_xlib_surface_create);
    LOAD_SYM(G.cairo_so, cairo_surface_destroy);
    LOAD_SYM(G.cairo_so, cairo_surface_flush);
    LOAD_SYM(G.cairo_so, cairo_create);
    LOAD_SYM(G.cairo_so, cairo_destroy);
    LOAD_SYM(G.cairo_so, cairo_set_operator);
    LOAD_SYM(G.cairo_so, cairo_set_source_rgba);
    LOAD_SYM(G.cairo_so, cairo_set_source_surface);
    LOAD_SYM(G.cairo_so, cairo_paint);
    LOAD_SYM(G.cairo_so, cairo_rectangle);
    LOAD_SYM(G.cairo_so, cairo_clip);
    LOAD_SYM(G.cairo_so, cairo_set_line_width);
    LOAD_SYM(G.cairo_so, cairo_set_line_cap);
    LOAD_SYM(G.cairo_so, cairo_set_line_join);
    LOAD_SYM(G.cairo_so, cairo_new_path);
    LOAD_SYM(G.cairo_so, cairo_new_sub_path);
    LOAD_SYM(G.cairo_so, cairo_close_path);
    LOAD_SYM(G.cairo_so, cairo_move_to);
    LOAD_SYM(G.cairo_so, cairo_line_to);
    LOAD_SYM(G.cairo_so, cairo_arc);
    LOAD_SYM(G.cairo_so, cairo_fill);
    LOAD_SYM(G.cairo_so, cairo_fill_preserve);
    LOAD_SYM(G.cairo_so, cairo_stroke);
    LOAD_SYM(G.cairo_so, cairo_stroke_preserve);
    LOAD_SYM(G.cairo_so, cairo_save);
    LOAD_SYM(G.cairo_so, cairo_restore);
    LOAD_SYM(G.cairo_so, cairo_select_font_face);
    LOAD_SYM(G.cairo_so, cairo_set_font_size);
    LOAD_SYM(G.cairo_so, cairo_text_extents);
    LOAD_SYM(G.cairo_so, cairo_show_text);
#undef LOAD_SYM
    return true;
}

/* =========================================================================
 * Controls, Layout & Physics
 * ========================================================================= */
#define MAX_SLOTS 10
#define MAX_CONTROLS 48

#define OWNER_UNDECIDED   (-2)
#define OWNER_PASSTHROUGH (-1)
#define OWNER_STEER_BAR   (-3)
#define OWNER_LATCH_RT    (-4) /* Preserves gas/fire seamlessly across Menu -> Gameplay auto-switch */
#define OWNER_LATCH_LT    (-5) /* Preserves brake/aim seamlessly across Menu -> Gameplay auto-switch */
#define OWNER_EDITOR_BAR  (-6) /* Editor HUD toolbar button press */
#define OWNER_SWALLOW     (-7) /* Protective deadzone around sticks / quick-hide tap (no click leak) */

typedef enum {
    CTRL_BUTTON = 0,
    CTRL_PILL,
    CTRL_KEY_RECT,
    CTRL_STICK_L,
    CTRL_STICK_R,
    CTRL_DPAD,
    CTRL_TRIGGER_L,
    CTRL_TRIGGER_R,
    CTRL_PEDAL_GAS,
    CTRL_PEDAL_BRAKE,
    CTRL_STEER_L,
    CTRL_STEER_R,
    CTRL_STEAM_GUIDE,
    CTRL_STEAM_QAM,
    CTRL_MODE_TOGGLE,    /* Instant 1-tap Menu (Full Gamepad) <-> Gameplay preset pill */
    CTRL_TRACKPAD_L,     /* Steam Deck square left capacitive touchpad */
    CTRL_TRACKPAD_R,     /* Steam Deck square right capacitive touchpad */
    CTRL_AIM_ZONE,       /* Mobile-shooter full right-half touch-look region */
    CTRL_MOUSE_BTN,      /* Direct mouse button (BTN_LEFT / BTN_RIGHT / BTN_MIDDLE) */
    CTRL_QUICK_HIDE,     /* Instant 1-tap toggle to collapse/restore the on-screen gamepad */
    CTRL_KBD_KEY,        /* PC keyboard key (KEY_W..KEY_SPACE..KEY_F12) via virtual keyboard */
    CTRL_WASD_PAD        /* 4-way tactile WASD keyboard movement pad */
} ControlKind;

typedef enum {
    AIM_STICK = 0,
    AIM_MOUSE = 1
} AimMode;

typedef enum {
    TP_DPAD = 0,
    TP_SCROLL = 1,
    TP_MOUSE = 2,
    TP_STICK_L = 3,
    TP_STICK_R = 4
} TrackpadMode;

typedef struct {
    ControlKind kind;
    char label[24];
    int keycode;
    double cx, cy;
    double rx, ry;
    double accent_r, accent_g, accent_b;
    bool has_accent;
    double btn_alpha;          /* 0.0 = inherit global opacity; 0.20..1.00 = per-button opacity */
    int custom_shape;          /* 0 = default for kind, 1 = circle, 2 = rounded rect/pill */
    bool toggle_mode;          /* true = 1-tap toggle latch, false = momentary hold */
    bool latched;              /* runtime latch state when toggle_mode is active */
    /* Runtime visual + input state */
    bool pressed;
    int dpad_x, dpad_y;
    double stick_x, stick_y;
    double vis_x, vis_y;
    double vis_vx, vis_vy;
    double orig_x, orig_y;
    bool active_origin;
    double touch_nx, touch_ny; /* Normalized -1..1 finger reticle for Trackpad/Aim */
    /* Dirty tracking for zero-overhead partial Cairo blits */
    bool dirty;
} Control;

typedef struct {
    bool active;
    int tracking_id;
    int raw_x, raw_y;
    double sx, sy;
    double down_sx, down_sy;
    double prev_sx, prev_sy;
    double down_ts, prev_ts;
    double move_dist;
    double scroll_acc;
    int owner_ctrl;
    bool pass_down;
} TouchSlot;

typedef enum {
    LAYOUT_FULL = 0,
    LAYOUT_FLATOUT,
    LAYOUT_RACING,
    LAYOUT_COMPACT,
    LAYOUT_SHOOTER,
    LAYOUT_STEAMDECK,
    LAYOUT_HYBRID_FPS,
    LAYOUT_KBD_FPS,
    LAYOUT_KBD_RPG,
    LAYOUT_CUSTOM
} LayoutPreset;

typedef struct {
    bool enabled;
    bool auto_hide_gamepad;
    bool floating_stick;
    bool auto_menu_layout;
    bool preview_mode;
    bool edit_mode;
    bool game_hidden;
    bool steam_menu_open;
    bool decky_has_game;
    bool lang_ru;
    char active_appid[64];
    LayoutPreset gameplay_layout;  /* Assigned preset for gameplay (e.g. flatout, steamdeck, hybrid_fps, custom) */
    LayoutPreset active_layout;    /* Currently displayed layout (full in menu, or gameplay_layout) */
    double opacity;                /* 0.20 .. 0.92 */
    double scale;                  /* 0.75 .. 1.30 */
    AimMode aim_mode;              /* AIM_STICK or AIM_MOUSE for CTRL_AIM_ZONE */
    double aim_sensitivity;        /* 0.25 .. 3.00 */
    TrackpadMode trackpad_l_mode;
    TrackpadMode trackpad_r_mode;
} Config;

static volatile sig_atomic_t g_quit = 0;
static volatile sig_atomic_t g_x11_lost = 0;

static int x11_error_handler(Display *d, void *e) { (void)d; (void)e; return 0; }
static int x11_io_error_handler(Display *d) { (void)d; g_x11_lost = 1; exit(0); }
static void on_signal(int s) { (void)s; g_quit = 1; }

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static Config g_cfg = {
    .enabled = true,
    .auto_hide_gamepad = true,
    .floating_stick = true,
    .auto_menu_layout = true,
    .preview_mode = false,
    .edit_mode = false,
    .game_hidden = false,
    .steam_menu_open = false,
    .decky_has_game = false,
    .lang_ru = false,
    .active_appid = "",
    .gameplay_layout = LAYOUT_FULL,
    .active_layout = LAYOUT_FULL,
    .opacity = 0.62,
    .scale = 1.0,
    .aim_mode = AIM_STICK,
    .aim_sensitivity = 1.0,
    .trackpad_l_mode = TP_DPAD,
    .trackpad_r_mode = TP_MOUSE,
};

/* Menu <-> Gameplay state machine */
static bool g_in_menu_mode = false;
static bool g_manual_mode_override = false;
static bool g_custom_needs_menu = false;
static bool g_custom_is_racing = false;
static uint32_t g_x11_cursor_visible = 0;
static uint32_t g_pending_cursor_vis = 0;
static double g_cursor_change_ts = 0.0;
static bool g_cursor_change_pending = false;

static Control g_ctrls[MAX_CONTROLS];
static int g_nctrls = 0;
static int g_steer_l_idx = -1;
static int g_steer_r_idx = -1;
static double g_steer_bar_l = 0, g_steer_bar_t = 0, g_steer_bar_r = 0, g_steer_bar_b = 0;
static double g_steer_axis = 0.0;

static TouchSlot g_slots[MAX_SLOTS];
static int g_cur_slot = 0;
static uint64_t g_pad_emit_count = 0;
static uint64_t g_touch_hit_count = 0;

static uint32_t g_last_btn_mask = 0;
static int32_t g_last_lx = 0, g_last_ly = 0, g_last_rx = 0, g_last_ry = 0;
static int32_t g_last_lt = 0, g_last_rt = 0, g_last_hat_x = 0, g_last_hat_y = 0;
static bool g_pad_state_inited = false;

/* Runtime X11 + Gamescope state */
static Display *g_dpy = NULL;
static int g_screen = 0;
static Window g_root = 0;
static Window g_win = 0;
static Colormap g_cmap = 0;
static int g_scr_w = 2560, g_scr_h = 1600;
static int g_win_w = 2558; /* root_width - 2 (even): routes cleanly to Gamescope notificationWindow plane */
static cairo_surface_t *g_img_surf = NULL;
static cairo_surface_t *g_xlib_surf = NULL;
static cairo_surface_t *g_edit_bg_surf = NULL;
static Atom g_atom_steam_overlay = 0;
static Atom g_atom_ext_overlay = 0;
static Atom g_atom_no_focus = 0;
static Atom g_atom_opacity = 0;
static Atom g_atom_focused_app = 0;
static Atom g_atom_input_focus = 0;
static Atom g_atom_games_running = 0;
static Atom g_atom_cursor_visible = 0;
static Atom g_atom_focusable_windows = 0;
static Atom g_atom_blur_mode = 0;

static bool g_mapped = false;
static bool g_mapped_as_preview = false;
static bool g_dirty = true;
static bool g_full_redraw = true;
static uint32_t g_x11_focused_app = 0;
static uint32_t g_x11_input_focus = 0;
static bool g_x11_has_running_game = false;
static Window g_steam_win = 0;
static uint32_t g_steam_win_input_focus = 0;
static uint32_t g_steam_win_overlay = 0;
static uint32_t g_x11_blur_mode = 0;

static int g_ts_fd = -1;
static char g_ts_path[128] = "";
static bool g_ts_grabbed = false;
static int g_ts_min_x = 0, g_ts_max_x = 1599;
static int g_ts_min_y = 0, g_ts_max_y = 2559;
static double g_mat[6] = {0, 1, 0, -1, 0, 1};
static bool g_mat_loaded = false;

static int g_uinput_pad = -1;
static int g_uinput_ts = -1;
static int g_uinput_mouse = -1;

/* Virtual trackpad / touch-aim / virtual keyboard state */
static double g_mouse_acc_x = 0.0, g_mouse_acc_y = 0.0;
static double g_aim_rx = 0.0, g_aim_ry = 0.0;
static double g_aim_last_ts = 0.0;
static bool g_mouse_btn_l = false, g_mouse_btn_r = false, g_mouse_btn_m = false;
static bool g_kbd_state[256];
static double g_tap_click_until = 0.0;
static int g_tap_click_btn = 0; /* BTN_LEFT, BTN_THUMBL, BTN_THUMBR */

/* Full-screen Steam Link-style interactive visual touch editor state */
typedef enum {
    EDIT_SUB_CANVAS = 0,
    EDIT_SUB_TRAY = 1,
    EDIT_SUB_INSPECTOR = 2,
    EDIT_SUB_MENU = 3,
    EDIT_SUB_RENAME = 4
} EditorSubmode;

static EditorSubmode g_edit_sub = EDIT_SUB_CANVAS;
static int g_edit_tray_tab = 0; /* 0=Gamepad, 1=Keyboard, 2=Templates */
static int g_edit_sel = -1;
static int g_edit_drag_slot = -1;
static int g_edit_resize_corner = -1; /* 0=NW 1=NE 2=SW 3=SE, -1=move */
static double g_edit_drag_ox = 0.0, g_edit_drag_oy = 0.0;
static double g_edit_prev_x = 0.0, g_edit_prev_y = 0.0, g_edit_prev_w = 0.0, g_edit_prev_h = 0.0;
static bool g_edit_has_prev_rect = false;
static bool g_edit_trash_hover = false;
static bool g_edit_pinch_active = false;
static double g_edit_pinch_d0 = 0.0, g_edit_pinch_rx0 = 0.0, g_edit_pinch_ry0 = 0.0;
static int g_edit_tray_slot = -1;
static int g_edit_tray_item = -1;
static int g_edit_insp_slider = -1; /* 0=R 1=G 2=B 3=A 4=SIZE */
static int g_edit_insp_slot = -1;
static char g_edit_rename_buf[24] = "";
static bool g_edit_rename_ru = false;
static Control g_edit_clipboard[MAX_CONTROLS];
static int g_edit_clip_count = 0;
static uint32_t g_edit_saved_seq = 0;
static int g_edit_btn_pressed = -1;
static bool g_mapped_as_edit = false;
static const char *g_custom_layout_path = "/run/armada-touch-custom-layout.txt";
static const char *g_edited_layout_path = "/run/armada-touch-edited-layout.txt";
static const char *g_current_layout_path = "/run/armada-touch-current-layout.txt";

static int g_phys_gamepad_count = 0;
static char g_phys_gamepad_name[128] = "";

static int g_sock_fd = -1;
static const char *g_sock_path = "/run/armada-touch-controls.sock";
static ino_t g_sock_ino = 0;

static double g_chord_until = 0.0;
static int g_chord_mode = 0;
static bool g_pending_mode_toggle = false;
static bool g_quick_hidden = false;
static bool g_pending_quick_hide_toggle = false;

/* Universal Menu <-> Gameplay behavioral auto-switch state */
static double g_rt_hold_start = 0.0;
static double g_lt_hold_start = 0.0;
static double g_pause_to_menu_at = 0.0;
static bool g_ff_nonzero[16];
static uint64_t g_ff_rumble_count = 0;

/* =========================================================================
 * Physical Gamepad Detection (ignores BUS_VIRTUAL, Steam 28de, our pad)
 * ========================================================================= */
static bool read_file_str(const char *path, char *buf, size_t sz) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;
    ssize_t n = read(fd, buf, sz - 1);
    close(fd);
    if (n <= 0) return false;
    buf[n] = '\0';
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' '))
        buf[--n] = '\0';
    return true;
}

static bool hex_bit_set(const char *hex_str, int bit) {
    unsigned long words[32];
    int nwords = 0;
    const char *p = hex_str;
    while (*p && nwords < 32) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        char *end = NULL;
        words[nwords++] = strtoul(p, &end, 16);
        if (end == p) break;
        p = end;
    }
    int bits_per_word = (int)(sizeof(unsigned long) * 8);
    int w_idx = bit / bits_per_word;
    int b_idx = bit % bits_per_word;
    if (w_idx >= nwords) return false;
    int rev = nwords - 1 - w_idx;
    return (words[rev] & (1UL << b_idx)) != 0;
}

static void scan_physical_gamepads(void) {
    DIR *dir = opendir("/sys/class/input");
    if (!dir) return;
    int count = 0;
    char first_name[128] = "";

    struct dirent *de;
    while ((de = readdir(dir)) != NULL) {
        if (strncmp(de->d_name, "event", 5) != 0) continue;
        char path[256], real_dev[PATH_MAX], bus_s[32], vid_s[32], name[128], keycap[512];

        snprintf(path, sizeof(path), "/sys/class/input/%s/device", de->d_name);
        if (realpath(path, real_dev) && strncmp(real_dev, "/sys/devices/virtual/", 21) == 0)
            continue;

        snprintf(path, sizeof(path), "/sys/class/input/%s/device/id/bustype", de->d_name);
        if (!read_file_str(path, bus_s, sizeof(bus_s))) continue;
        unsigned long bus = strtoul(bus_s, NULL, 16);
        if (bus != BUS_BLUETOOTH && bus != BUS_USB) continue;

        snprintf(path, sizeof(path), "/sys/class/input/%s/device/id/vendor", de->d_name);
        unsigned long vid = 0;
        if (read_file_str(path, vid_s, sizeof(vid_s)))
            vid = strtoul(vid_s, NULL, 16);

        snprintf(path, sizeof(path), "/sys/class/input/%s/device/name", de->d_name);
        if (!read_file_str(path, name, sizeof(name)))
            snprintf(name, sizeof(name), "Gamepad");

        if (strstr(name, "Armada Touch") || strstr(name, "Steam Virtual") ||
            strstr(name, "InputPlumber"))
            continue;
        if (vid == 0x28de && strstr(name, "Virtual")) continue;

        snprintf(path, sizeof(path), "/sys/class/input/%s/device/capabilities/key", de->d_name);
        if (!read_file_str(path, keycap, sizeof(keycap))) continue;

        if (hex_bit_set(keycap, BTN_SOUTH) &&
            (hex_bit_set(keycap, BTN_EAST) || hex_bit_set(keycap, BTN_START) ||
             hex_bit_set(keycap, BTN_TL))) {
            count++;
            if (first_name[0] == '\0')
                snprintf(first_name, sizeof(first_name), "%s", name);
        }
    }
    closedir(dir);

    g_phys_gamepad_count = count;
    snprintf(g_phys_gamepad_name, sizeof(g_phys_gamepad_name), "%s", first_name);
}

/* =========================================================================
 * Touchscreen Discovery & Calibration Matrix
 * ========================================================================= */
static void load_touch_matrix(void) {
    g_mat_loaded = false;
    FILE *f = fopen("/run/udev/rules.d/99-nabu-gamescope-touch.rules", "r");
    if (f) {
        char line[512];
        while (fgets(line, sizeof(line), f)) {
            char *p = strstr(line, "LIBINPUT_CALIBRATION_MATRIX}=\"");
            if (p) {
                p += strlen("LIBINPUT_CALIBRATION_MATRIX}=\"");
                double m[6];
                if (sscanf(p, "%lf %lf %lf %lf %lf %lf",
                           &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) == 6) {
                    memcpy(g_mat, m, sizeof(g_mat));
                    g_mat_loaded = true;
                    break;
                }
            }
        }
        fclose(f);
    }
    if (!g_mat_loaded) {
        int span_x = g_ts_max_x - g_ts_min_x;
        int span_y = g_ts_max_y - g_ts_min_y;
        if (span_x > 0 && span_y > 0 && span_x < span_y && g_scr_w > g_scr_h) {
            double def[6] = {0, 1, 0, -1, 0, 1};
            memcpy(g_mat, def, sizeof(g_mat));
        } else {
            double id[6] = {1, 0, 0, 0, 1, 0};
            memcpy(g_mat, id, sizeof(g_mat));
        }
    }
}

static void sync_kernel_mt_slots(void) {
    if (g_ts_fd < 0) return;
    struct input_absinfo aslot;
    if (ioctl(g_ts_fd, EVIOCGABS(ABS_MT_SLOT), &aslot) == 0 &&
        aslot.value >= 0 && aslot.value < MAX_SLOTS) {
        g_cur_slot = aslot.value;
    }
    struct {
        uint32_t code;
        int32_t values[MAX_SLOTS];
    } req;
    req.code = ABS_MT_POSITION_X;
    if (ioctl(g_ts_fd, EVIOCGMTSLOTS(sizeof(req)), &req) == 0) {
        for (int i = 0; i < MAX_SLOTS; i++) g_slots[i].raw_x = req.values[i];
    }
    req.code = ABS_MT_POSITION_Y;
    if (ioctl(g_ts_fd, EVIOCGMTSLOTS(sizeof(req)), &req) == 0) {
        for (int i = 0; i < MAX_SLOTS; i++) g_slots[i].raw_y = req.values[i];
    }
}

static bool open_touchscreen(void) {
    if (g_ts_fd >= 0) return true;
    DIR *dir = opendir("/sys/class/input");
    if (!dir) return false;

    char best_dev[128] = "";
    int best_score = -1;
    struct dirent *de;
    while ((de = readdir(dir)) != NULL) {
        if (strncmp(de->d_name, "event", 5) != 0) continue;
        char path[256], name[128], abscap[256], bus_s[32];
        snprintf(path, sizeof(path), "/sys/class/input/%s/device/name", de->d_name);
        if (!read_file_str(path, name, sizeof(name))) continue;
        if (strstr(name, "ArmadaTouchPassthrough") || strstr(name, "Pen") ||
            strstr(name, "Stylus"))
            continue;
        snprintf(path, sizeof(path), "/sys/class/input/%s/device/id/bustype", de->d_name);
        if (read_file_str(path, bus_s, sizeof(bus_s))) {
            if (strtoul(bus_s, NULL, 16) == BUS_VIRTUAL) continue;
        }
        snprintf(path, sizeof(path), "/sys/class/input/%s/device/capabilities/abs", de->d_name);
        if (!read_file_str(path, abscap, sizeof(abscap))) continue;
        if (!hex_bit_set(abscap, ABS_MT_POSITION_X) || !hex_bit_set(abscap, ABS_MT_POSITION_Y))
            continue;

        int score = 1;
        if (strstr(name, "Touch") || strstr(name, "NVTCapacitiveTouchScreen")) score += 10;
        if (score > best_score) {
            best_score = score;
            snprintf(best_dev, sizeof(best_dev), "/dev/input/%s", de->d_name);
        }
    }
    closedir(dir);

    if (best_dev[0] == '\0') return false;
    int fd = open(best_dev, O_RDONLY | O_NONBLOCK);
    if (fd < 0) return false;

    struct input_absinfo ax, ay;
    if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &ax) == 0 &&
        ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &ay) == 0) {
        g_ts_min_x = ax.minimum;
        g_ts_max_x = ax.maximum > ax.minimum ? ax.maximum : 1599;
        g_ts_min_y = ay.minimum;
        g_ts_max_y = ay.maximum > ay.minimum ? ay.maximum : 2559;
    }
    g_ts_fd = fd;
    snprintf(g_ts_path, sizeof(g_ts_path), "%s", best_dev);
    sync_kernel_mt_slots();
    load_touch_matrix();
    fprintf(stderr, "armada-touch-overlay: opened touchscreen %s (%d..%d x %d..%d) mat=[%.0f %.0f %.0f %.0f %.0f %.0f]\n",
            g_ts_path, g_ts_min_x, g_ts_max_x, g_ts_min_y, g_ts_max_y,
            g_mat[0], g_mat[1], g_mat[2], g_mat[3], g_mat[4], g_mat[5]);
    return true;
}

static void close_touchscreen(void) {
    if (g_ts_fd >= 0) {
        if (g_ts_grabbed) {
            ioctl(g_ts_fd, EVIOCGRAB, 0);
            g_ts_grabbed = false;
        }
        close(g_ts_fd);
        g_ts_fd = -1;
    }
}

/* =========================================================================
 * uinput Virtual Xbox 360 Gamepad + Virtual Touch Passthrough
 * ========================================================================= */
static const int kPadButtons[] = {
    BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_WEST,
    BTN_TL, BTN_TR, BTN_SELECT, BTN_START, BTN_MODE,
    BTN_THUMBL, BTN_THUMBR
};
#define NUM_PAD_BUTTONS ((int)(sizeof(kPadButtons) / sizeof(kPadButtons[0])))

static int pad_btn_bit(int keycode) {
    for (int i = 0; i < NUM_PAD_BUTTONS; i++) {
        if (kPadButtons[i] == keycode) return i;
    }
    return -1;
}

static void emit_ev(int fd, uint16_t type, uint16_t code, int32_t val) {
    if (fd < 0) return;
    struct input_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.code = code;
    ev.value = val;
    ssize_t r = write(fd, &ev, sizeof(ev));
    (void)r;
}

static void setup_abs(int fd, uint16_t code, int32_t mn, int32_t mx) {
    ioctl(fd, UI_SET_ABSBIT, code);
    struct uinput_abs_setup abs_s;
    memset(&abs_s, 0, sizeof(abs_s));
    abs_s.code = code;
    abs_s.absinfo.minimum = mn;
    abs_s.absinfo.maximum = mx;
    ioctl(fd, UI_ABS_SETUP, &abs_s);
}

static void create_virtual_gamepad(void) {
    if (g_uinput_pad >= 0) return;
    int fd = open("/dev/uinput", O_RDWR | O_NONBLOCK);
    if (fd < 0) fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) return;

    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_EVBIT, EV_ABS);
    ioctl(fd, UI_SET_EVBIT, EV_SYN);
    ioctl(fd, UI_SET_EVBIT, EV_FF);
    ioctl(fd, UI_SET_FFBIT, FF_RUMBLE);

    for (int i = 0; i < NUM_PAD_BUTTONS; i++)
        ioctl(fd, UI_SET_KEYBIT, kPadButtons[i]);

    setup_abs(fd, ABS_X, -32768, 32767);
    setup_abs(fd, ABS_Y, -32768, 32767);
    setup_abs(fd, ABS_RX, -32768, 32767);
    setup_abs(fd, ABS_RY, -32768, 32767);
    setup_abs(fd, ABS_Z, 0, 255);
    setup_abs(fd, ABS_RZ, 0, 255);
    setup_abs(fd, ABS_HAT0X, -1, 1);
    setup_abs(fd, ABS_HAT0Y, -1, 1);

    struct uinput_setup us;
    memset(&us, 0, sizeof(us));
    us.id.bustype = BUS_VIRTUAL;
    us.id.vendor = 0x045e;
    us.id.product = 0x028e;
    us.id.version = 0x0110;
    us.ff_effects_max = 16;
    snprintf(us.name, UINPUT_MAX_NAME_SIZE, "Armada Touch Controller");
    ioctl(fd, UI_SET_PHYS, "armada-touch-virtual");
    if (ioctl(fd, UI_DEV_SETUP, &us) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
        close(fd);
        return;
    }
    memset(g_ff_nonzero, 0, sizeof(g_ff_nonzero));
    g_uinput_pad = fd;
    g_last_btn_mask = 0;
    g_last_lx = g_last_ly = g_last_rx = g_last_ry = 0;
    g_last_lt = g_last_rt = g_last_hat_x = g_last_hat_y = 0;
    g_pad_state_inited = true;
    fprintf(stderr, "armada-touch-overlay: created virtual uinput gamepad (with FF_RUMBLE)\n");
}

static void reset_virtual_gamepad_state(void) {
    if (g_uinput_pad < 0) return;
    for (int i = 0; i < NUM_PAD_BUTTONS; i++)
        emit_ev(g_uinput_pad, EV_KEY, (uint16_t)kPadButtons[i], 0);
    emit_ev(g_uinput_pad, EV_ABS, ABS_X, 0);
    emit_ev(g_uinput_pad, EV_ABS, ABS_Y, 0);
    emit_ev(g_uinput_pad, EV_ABS, ABS_RX, 0);
    emit_ev(g_uinput_pad, EV_ABS, ABS_RY, 0);
    emit_ev(g_uinput_pad, EV_ABS, ABS_Z, 0);
    emit_ev(g_uinput_pad, EV_ABS, ABS_RZ, 0);
    emit_ev(g_uinput_pad, EV_ABS, ABS_HAT0X, 0);
    emit_ev(g_uinput_pad, EV_ABS, ABS_HAT0Y, 0);
    emit_ev(g_uinput_pad, EV_SYN, SYN_REPORT, 0);
    g_last_btn_mask = 0;
    g_last_lx = g_last_ly = g_last_rx = g_last_ry = 0;
    g_last_lt = g_last_rt = g_last_hat_x = g_last_hat_y = 0;
    g_pad_state_inited = true;
}

static void destroy_virtual_gamepad(void) {
    if (g_uinput_pad >= 0) {
        reset_virtual_gamepad_state();
        ioctl(g_uinput_pad, UI_DEV_DESTROY);
        close(g_uinput_pad);
        g_uinput_pad = -1;
        g_pad_state_inited = false;
        fprintf(stderr, "armada-touch-overlay: destroyed virtual uinput gamepad\n");
    }
}

static void create_passthrough_ts(void) {
    if (g_uinput_ts >= 0) return;
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) return;

    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_EVBIT, EV_ABS);
    ioctl(fd, UI_SET_EVBIT, EV_SYN);
    ioctl(fd, UI_SET_KEYBIT, BTN_TOUCH);
    ioctl(fd, UI_SET_PROPBIT, INPUT_PROP_DIRECT);

    setup_abs(fd, ABS_MT_SLOT, 0, MAX_SLOTS - 1);
    setup_abs(fd, ABS_MT_TRACKING_ID, 0, 65535);
    setup_abs(fd, ABS_MT_POSITION_X, 0, g_scr_w - 1);
    setup_abs(fd, ABS_MT_POSITION_Y, 0, g_scr_h - 1);
    setup_abs(fd, ABS_X, 0, g_scr_w - 1);
    setup_abs(fd, ABS_Y, 0, g_scr_h - 1);

    struct uinput_setup us;
    memset(&us, 0, sizeof(us));
    us.id.bustype = BUS_VIRTUAL;
    us.id.vendor = 0x1d6b;
    us.id.product = 0xa701;
    us.id.version = 1;
    snprintf(us.name, UINPUT_MAX_NAME_SIZE, "ArmadaTouchPassthrough");
    if (ioctl(fd, UI_DEV_SETUP, &us) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
        close(fd);
        return;
    }
    g_uinput_ts = fd;
}

static void destroy_passthrough_ts(void) {
    if (g_uinput_ts >= 0) {
        ioctl(g_uinput_ts, UI_DEV_DESTROY);
        close(g_uinput_ts);
        g_uinput_ts = -1;
    }
}

static const int kVirtKbdKeys[] = {
    KEY_ESC, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9, KEY_0,
    KEY_BACKSPACE, KEY_TAB, KEY_Q, KEY_W, KEY_E, KEY_R, KEY_T, KEY_Y, KEY_U, KEY_I, KEY_O, KEY_P,
    KEY_ENTER, KEY_LEFTCTRL, KEY_A, KEY_S, KEY_D, KEY_F, KEY_G, KEY_H, KEY_J, KEY_K, KEY_L,
    KEY_LEFTSHIFT, KEY_Z, KEY_X, KEY_C, KEY_V, KEY_B, KEY_N, KEY_M,
    KEY_LEFTALT, KEY_SPACE,
    KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7, KEY_F8, KEY_F9, KEY_F10, KEY_F11, KEY_F12,
    KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT
};
#define NUM_VIRT_KBD_KEYS ((int)(sizeof(kVirtKbdKeys) / sizeof(kVirtKbdKeys[0])))

static void create_virtual_mouse(void) {
    if (g_uinput_mouse >= 0) return;
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) return;

    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_EVBIT, EV_REL);
    ioctl(fd, UI_SET_EVBIT, EV_SYN);
    ioctl(fd, UI_SET_KEYBIT, BTN_LEFT);
    ioctl(fd, UI_SET_KEYBIT, BTN_RIGHT);
    ioctl(fd, UI_SET_KEYBIT, BTN_MIDDLE);
    for (int i = 0; i < NUM_VIRT_KBD_KEYS; i++)
        ioctl(fd, UI_SET_KEYBIT, kVirtKbdKeys[i]);
    ioctl(fd, UI_SET_RELBIT, REL_X);
    ioctl(fd, UI_SET_RELBIT, REL_Y);
    ioctl(fd, UI_SET_RELBIT, REL_WHEEL);

    struct uinput_setup us;
    memset(&us, 0, sizeof(us));
    us.id.bustype = BUS_VIRTUAL;
    us.id.vendor = 0x1d6b;
    us.id.product = 0xa702;
    us.id.version = 2;
    snprintf(us.name, UINPUT_MAX_NAME_SIZE, "Armada Touch Keyboard & Mouse");
    if (ioctl(fd, UI_DEV_SETUP, &us) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
        close(fd);
        return;
    }
    g_uinput_mouse = fd;
    g_mouse_acc_x = g_mouse_acc_y = 0.0;
    g_mouse_btn_l = g_mouse_btn_r = g_mouse_btn_m = false;
    memset(g_kbd_state, 0, sizeof(g_kbd_state));
    fprintf(stderr, "armada-touch-overlay: created virtual keyboard/mouse uinput device\n");
}

static void sync_kbd_keys(const bool next_kbd[256]) {
    if (g_uinput_mouse < 0) return;
    bool any = false;
    for (int i = 0; i < NUM_VIRT_KBD_KEYS; i++) {
        int kc = kVirtKbdKeys[i];
        if (kc > 0 && kc < 256 && next_kbd[kc] != g_kbd_state[kc]) {
            emit_ev(g_uinput_mouse, EV_KEY, (uint16_t)kc, next_kbd[kc] ? 1 : 0);
            g_kbd_state[kc] = next_kbd[kc];
            any = true;
        }
    }
    if (any) emit_ev(g_uinput_mouse, EV_SYN, SYN_REPORT, 0);
}

static void release_all_kbd_keys(void) {
    bool zeros[256];
    memset(zeros, 0, sizeof(zeros));
    sync_kbd_keys(zeros);
}

static void destroy_virtual_mouse(void) {
    if (g_uinput_mouse >= 0) {
        release_all_kbd_keys();
        emit_ev(g_uinput_mouse, EV_KEY, BTN_LEFT, 0);
        emit_ev(g_uinput_mouse, EV_KEY, BTN_RIGHT, 0);
        emit_ev(g_uinput_mouse, EV_KEY, BTN_MIDDLE, 0);
        emit_ev(g_uinput_mouse, EV_SYN, SYN_REPORT, 0);
        ioctl(g_uinput_mouse, UI_DEV_DESTROY);
        close(g_uinput_mouse);
        g_uinput_mouse = -1;
        g_mouse_btn_l = g_mouse_btn_r = g_mouse_btn_m = false;
        memset(g_kbd_state, 0, sizeof(g_kbd_state));
    }
}

static void emit_mouse_rel(double dx, double dy, int wheel) {
    if (g_uinput_mouse < 0) return;
    g_mouse_acc_x += dx;
    g_mouse_acc_y += dy;
    int ix = (int)trunc(g_mouse_acc_x);
    int iy = (int)trunc(g_mouse_acc_y);
    g_mouse_acc_x -= (double)ix;
    g_mouse_acc_y -= (double)iy;
    if (ix == 0 && iy == 0 && wheel == 0) return;
    if (ix != 0) emit_ev(g_uinput_mouse, EV_REL, REL_X, ix);
    if (iy != 0) emit_ev(g_uinput_mouse, EV_REL, REL_Y, iy);
    if (wheel != 0) emit_ev(g_uinput_mouse, EV_REL, REL_WHEEL, wheel);
    emit_ev(g_uinput_mouse, EV_SYN, SYN_REPORT, 0);
}

static void sync_mouse_buttons(bool bl, bool br, bool bm) {
    if (g_uinput_mouse < 0) return;
    if (bl == g_mouse_btn_l && br == g_mouse_btn_r && bm == g_mouse_btn_m) return;
    if (bl != g_mouse_btn_l) emit_ev(g_uinput_mouse, EV_KEY, BTN_LEFT, bl ? 1 : 0);
    if (br != g_mouse_btn_r) emit_ev(g_uinput_mouse, EV_KEY, BTN_RIGHT, br ? 1 : 0);
    if (bm != g_mouse_btn_m) emit_ev(g_uinput_mouse, EV_KEY, BTN_MIDDLE, bm ? 1 : 0);
    emit_ev(g_uinput_mouse, EV_SYN, SYN_REPORT, 0);
    g_mouse_btn_l = bl;
    g_mouse_btn_r = br;
    g_mouse_btn_m = bm;
}

/* =========================================================================
 * Layout Builder (responsive to screen size + scale + 5 presets + Menu pill)
 * ========================================================================= */
static int add_ctrl_px(ControlKind kind, const char *label, int keycode,
                       double cx, double cy, double rx, double ry,
                       bool accent, double r, double g, double b) {
    if (g_nctrls >= MAX_CONTROLS) return -1;
    int idx = g_nctrls++;
    Control *c = &g_ctrls[idx];
    memset(c, 0, sizeof(*c));
    c->kind = kind;
    snprintf(c->label, sizeof(c->label), "%s", label);
    c->keycode = keycode;
    c->cx = cx;
    c->cy = cy;
    c->orig_x = cx;
    c->orig_y = cy;
    c->rx = rx;
    c->ry = ry;
    c->has_accent = accent;
    c->accent_r = r;
    c->accent_g = g;
    c->accent_b = b;
    c->dirty = true;
    return idx;
}

static int add_ctrl(ControlKind kind, const char *label, int keycode,
                    double nx, double ny, double nr_x, double nr_y,
                    bool accent, double r, double g, double b) {
    double unit = (double)g_scr_h * g_cfg.scale;
    return add_ctrl_px(kind, label, keycode,
                       nx * g_scr_w, ny * g_scr_h,
                       nr_x * unit, nr_y * unit,
                       accent, r, g, b);
}

static int add_rect_px(ControlKind kind, const char *label, int keycode,
                       double left, double top, double w, double h,
                       bool accent, double r, double g, double b) {
    return add_ctrl_px(kind, label, keycode,
                       left + w * 0.5, top + h * 0.5,
                       w * 0.5, h * 0.5,
                       accent, r, g, b);
}

static const char *gameplay_pill_label(void) {
    if (g_in_menu_mode) {
        if (g_cfg.gameplay_layout == LAYOUT_FLATOUT || g_cfg.gameplay_layout == LAYOUT_RACING ||
            (g_cfg.gameplay_layout == LAYOUT_CUSTOM && g_custom_is_racing))
            return g_cfg.lang_ru ? "\xD0\x93\xD0\x9E\xD0\x9D\xD0\x9A\xD0\x90" : "RACE";
        if (g_cfg.gameplay_layout == LAYOUT_SHOOTER || g_cfg.gameplay_layout == LAYOUT_HYBRID_FPS)
            return g_cfg.lang_ru ? "\xD0\xA8\xD0\xA3\xD0\xA2\xD0\x95\xD0\xA0" : "FPS";
        if (g_cfg.gameplay_layout == LAYOUT_STEAMDECK)
            return "DECK";
        return g_cfg.lang_ru ? "\xD0\x98\xD0\x93\xD0\xA0\xD0\x90" : "GAME";
    }
    return g_cfg.lang_ru ? "\xD0\x9C\xD0\x95\xD0\x9D\xD0\xAE" : "MENU";
}

static bool layout_supports_menu_switch(void) {
    switch (g_cfg.gameplay_layout) {
        case LAYOUT_FLATOUT:
        case LAYOUT_RACING:
        case LAYOUT_COMPACT:
        case LAYOUT_SHOOTER:
        case LAYOUT_HYBRID_FPS:
            return true;
        case LAYOUT_CUSTOM:
            return g_custom_needs_menu;
        default:
            return false;
    }
}

static const char *kind_to_str(ControlKind k) {
    switch (k) {
        case CTRL_BUTTON:      return "button";
        case CTRL_PILL:        return "pill";
        case CTRL_KEY_RECT:    return "key_rect";
        case CTRL_STICK_L:     return "stick_l";
        case CTRL_STICK_R:     return "stick_r";
        case CTRL_DPAD:        return "dpad";
        case CTRL_TRIGGER_L:   return "trigger_l";
        case CTRL_TRIGGER_R:   return "trigger_r";
        case CTRL_PEDAL_GAS:   return "pedal_gas";
        case CTRL_PEDAL_BRAKE: return "pedal_brake";
        case CTRL_STEER_L:     return "steer_l";
        case CTRL_STEER_R:     return "steer_r";
        case CTRL_STEAM_GUIDE: return "steam_guide";
        case CTRL_STEAM_QAM:   return "steam_qam";
        case CTRL_MODE_TOGGLE: return "mode_toggle";
        case CTRL_TRACKPAD_L:  return "trackpad_l";
        case CTRL_TRACKPAD_R:  return "trackpad_r";
        case CTRL_AIM_ZONE:    return "aim_zone";
        case CTRL_MOUSE_BTN:   return "mouse_btn";
        case CTRL_QUICK_HIDE:  return "quick_hide";
        case CTRL_KBD_KEY:     return "kbd_key";
        case CTRL_WASD_PAD:    return "wasd_pad";
        default:               return "button";
    }
}

static ControlKind str_to_kind(const char *s) {
    if (strcmp(s, "pill") == 0)        return CTRL_PILL;
    if (strcmp(s, "key_rect") == 0)    return CTRL_KEY_RECT;
    if (strcmp(s, "stick_l") == 0)     return CTRL_STICK_L;
    if (strcmp(s, "stick_r") == 0)     return CTRL_STICK_R;
    if (strcmp(s, "dpad") == 0)        return CTRL_DPAD;
    if (strcmp(s, "trigger_l") == 0)   return CTRL_TRIGGER_L;
    if (strcmp(s, "trigger_r") == 0)   return CTRL_TRIGGER_R;
    if (strcmp(s, "pedal_gas") == 0)   return CTRL_PEDAL_GAS;
    if (strcmp(s, "pedal_brake") == 0) return CTRL_PEDAL_BRAKE;
    if (strcmp(s, "steer_l") == 0)     return CTRL_STEER_L;
    if (strcmp(s, "steer_r") == 0)     return CTRL_STEER_R;
    if (strcmp(s, "steam_guide") == 0) return CTRL_STEAM_GUIDE;
    if (strcmp(s, "steam_qam") == 0)   return CTRL_STEAM_QAM;
    if (strcmp(s, "mode_toggle") == 0) return CTRL_MODE_TOGGLE;
    if (strcmp(s, "trackpad_l") == 0)  return CTRL_TRACKPAD_L;
    if (strcmp(s, "trackpad_r") == 0)  return CTRL_TRACKPAD_R;
    if (strcmp(s, "aim_zone") == 0)    return CTRL_AIM_ZONE;
    if (strcmp(s, "mouse_btn") == 0)   return CTRL_MOUSE_BTN;
    if (strcmp(s, "quick_hide") == 0)  return CTRL_QUICK_HIDE;
    if (strcmp(s, "kbd_key") == 0)     return CTRL_KBD_KEY;
    if (strcmp(s, "wasd_pad") == 0)    return CTRL_WASD_PAD;
    return CTRL_BUTTON;
}

typedef struct { int kc; const char *name; } KeyBindMap;
static const KeyBindMap kBindTable[] = {
    { BTN_SOUTH, "A" }, { BTN_EAST, "B" }, { BTN_WEST, "X" }, { BTN_NORTH, "Y" },
    { BTN_TL, "LB" }, { BTN_TR, "RB" }, { BTN_SELECT, "VIEW" }, { BTN_START, "MENU" },
    { BTN_MODE, "MODE" }, { BTN_THUMBL, "L3" }, { BTN_THUMBR, "R3" },
    { BTN_LEFT, "MOUSE_L" }, { BTN_RIGHT, "MOUSE_R" }, { BTN_MIDDLE, "MOUSE_M" },
    { KEY_W, "K_W" }, { KEY_A, "K_A" }, { KEY_S, "K_S" }, { KEY_D, "K_D" },
    { KEY_Q, "K_Q" }, { KEY_E, "K_E" }, { KEY_R, "K_R" }, { KEY_F, "K_F" },
    { KEY_G, "K_G" }, { KEY_C, "K_C" }, { KEY_V, "K_V" }, { KEY_X, "K_X" },
    { KEY_Z, "K_Z" }, { KEY_I, "K_I" }, { KEY_M, "K_M" }, { KEY_B, "K_B" }, { KEY_T, "K_T" },
    { KEY_SPACE, "K_SPACE" }, { KEY_LEFTSHIFT, "K_SHIFT" }, { KEY_LEFTCTRL, "K_CTRL" },
    { KEY_LEFTALT, "K_ALT" }, { KEY_TAB, "K_TAB" }, { KEY_ESC, "K_ESC" },
    { KEY_ENTER, "K_ENTER" }, { KEY_BACKSPACE, "K_BS" },
    { KEY_1, "K_1" }, { KEY_2, "K_2" }, { KEY_3, "K_3" }, { KEY_4, "K_4" }, { KEY_5, "K_5" },
    { KEY_6, "K_6" }, { KEY_7, "K_7" }, { KEY_8, "K_8" }, { KEY_9, "K_9" }, { KEY_0, "K_0" },
    { KEY_F1, "K_F1" }, { KEY_F2, "K_F2" }, { KEY_F3, "K_F3" }, { KEY_F4, "K_F4" },
    { KEY_F5, "K_F5" }, { KEY_F6, "K_F6" }, { KEY_F7, "K_F7" }, { KEY_F8, "K_F8" },
    { KEY_F9, "K_F9" }, { KEY_F10, "K_F10" }, { KEY_F11, "K_F11" }, { KEY_F12, "K_F12" },
    { KEY_UP, "K_UP" }, { KEY_DOWN, "K_DOWN" }, { KEY_LEFT, "K_LEFT" }, { KEY_RIGHT, "K_RIGHT" }
};
#define NUM_BIND_TABLE ((int)(sizeof(kBindTable) / sizeof(kBindTable[0])))

static const char *keycode_to_bind(int kc) {
    for (int i = 0; i < NUM_BIND_TABLE; i++) {
        if (kBindTable[i].kc == kc) return kBindTable[i].name;
    }
    return "NONE";
}

static int bind_to_keycode(const char *b) {
    for (int i = 0; i < NUM_BIND_TABLE; i++) {
        if (strcmp(kBindTable[i].name, b) == 0) return kBindTable[i].kc;
    }
    return 0;
}

static bool is_circular_kind(ControlKind k) {
    return (k == CTRL_BUTTON || k == CTRL_STICK_L || k == CTRL_STICK_R || k == CTRL_DPAD || k == CTRL_WASD_PAD);
}

static bool export_layout_file(const char *path) {
    char tmp[320];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return false;
    double W = (double)(g_scr_w > 0 ? g_scr_w : 2560);
    double H = (double)(g_scr_h > 0 ? g_scr_h : 1600);
    for (int i = 0; i < g_nctrls; i++) {
        const Control *c = &g_ctrls[i];
        char safe_lbl[24];
        snprintf(safe_lbl, sizeof(safe_lbl), "%s", c->label);
        for (char *p = safe_lbl; *p; p++) {
            if (*p == '|' || *p == '\n' || *p == '\r') *p = ' ';
        }
        double nx = c->cx / W;
        double ny = c->cy / H;
        double nrx = is_circular_kind(c->kind) ? (c->rx / H) : (c->rx / W);
        double nry = c->ry / H;
        fprintf(f, "%s|%s|%s|%.4f|%.4f|%.4f|%.4f|%d|%.3f|%.3f|%.3f|%.2f|%d|%d\n",
                kind_to_str(c->kind), safe_lbl, keycode_to_bind(c->keycode),
                nx, ny, nrx, nry, c->has_accent ? 1 : 0,
                c->accent_r, c->accent_g, c->accent_b,
                c->btn_alpha, c->custom_shape, c->toggle_mode ? 1 : 0);
    }
    fclose(f);
    chmod(tmp, 0666);
    rename(tmp, path);
    return true;
}

static void inspect_custom_layout_flags(const char *path) {
    g_custom_needs_menu = false;
    g_custom_is_racing = false;
    FILE *f = fopen(path, "r");
    if (!f) return;
    bool has_dpad = false, has_stick_l = false, has_racing = false, has_aim = false, has_kbd = false;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
        char *bar = strchr(line, '|');
        if (!bar) continue;
        size_t kl = (size_t)(bar - line);
        char kbuf[32];
        if (kl >= sizeof(kbuf)) kl = sizeof(kbuf) - 1;
        memcpy(kbuf, line, kl);
        kbuf[kl] = '\0';
        ControlKind k = str_to_kind(kbuf);
        if (k == CTRL_DPAD) has_dpad = true;
        else if (k == CTRL_STICK_L) has_stick_l = true;
        else if (k == CTRL_PEDAL_GAS || k == CTRL_PEDAL_BRAKE ||
                 k == CTRL_STEER_L || k == CTRL_STEER_R) has_racing = true;
        else if (k == CTRL_AIM_ZONE) has_aim = true;
        else if (k == CTRL_KBD_KEY || k == CTRL_WASD_PAD) has_kbd = true;
    }
    fclose(f);
    g_custom_is_racing = has_racing;
    if (has_racing || has_aim) g_custom_needs_menu = true;
    else if (has_kbd) g_custom_needs_menu = false;
    else if (!has_dpad || !has_stick_l) g_custom_needs_menu = true;
}

static bool load_custom_layout_file(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return false;
    double W = (double)(g_scr_w > 0 ? g_scr_w : 2560);
    double H = (double)(g_scr_h > 0 ? g_scr_h : 1600);
    int loaded = 0;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
        char *toks[15];
        int nt = 0;
        char *p = line;
        while (nt < 14) {
            toks[nt++] = p;
            char *bar = strchr(p, '|');
            if (!bar) break;
            *bar = '\0';
            p = bar + 1;
        }
        if (nt < 11) continue;
        ControlKind k = str_to_kind(toks[0]);
        const char *lbl = toks[1];
        int kc = bind_to_keycode(toks[2]);
        double nx = atof(toks[3]);
        double ny = atof(toks[4]);
        double nrx = atof(toks[5]);
        double nry = atof(toks[6]);
        bool acc = (atoi(toks[7]) != 0);
        double ar = atof(toks[8]), ag = atof(toks[9]), ab = atof(toks[10]);
        double ba = (nt >= 12) ? atof(toks[11]) : 0.0;
        int sh = (nt >= 13) ? atoi(toks[12]) : 0;
        bool tgl = (nt >= 14) ? (atoi(toks[13]) != 0) : false;
        if (nx < 0.01) nx = 0.01;
        if (nx > 0.99) nx = 0.99;
        if (ny < 0.01) ny = 0.01;
        if (ny > 0.99) ny = 0.99;
        if (nrx < 0.012) nrx = 0.012;
        if (nry < 0.012) nry = 0.012;
        double rx = is_circular_kind(k) ? (nrx * H) : (nrx * W);
        double ry = is_circular_kind(k) ? rx : (nry * H);
        int idx = add_ctrl_px(k, lbl, kc, nx * W, ny * H, rx, ry, acc, ar, ag, ab);
        if (idx >= 0) {
            if (ba >= 0.20 && ba <= 1.0) g_ctrls[idx].btn_alpha = ba;
            if (sh >= 0 && sh <= 5) g_ctrls[idx].custom_shape = sh;
            g_ctrls[idx].toggle_mode = tgl;
            if (k == CTRL_STEER_L) g_steer_l_idx = idx;
            else if (k == CTRL_STEER_R) g_steer_r_idx = idx;
            loaded++;
        }
    }
    fclose(f);
    if (g_steer_l_idx >= 0 && g_steer_r_idx >= 0) {
        Control *cl = &g_ctrls[g_steer_l_idx];
        Control *cr = &g_ctrls[g_steer_r_idx];
        g_steer_bar_l = (cl->cx - cl->rx) < (cr->cx - cr->rx) ? (cl->cx - cl->rx) : (cr->cx - cr->rx);
        g_steer_bar_r = (cl->cx + cl->rx) > (cr->cx + cr->rx) ? (cl->cx + cl->rx) : (cr->cx + cr->rx);
        g_steer_bar_t = (cl->cy - cl->ry) < (cr->cy - cr->ry) ? (cl->cy - cl->ry) : (cr->cy - cr->ry);
        g_steer_bar_b = (cl->cy + cl->ry) > (cr->cy + cr->ry) ? (cl->cy + cl->ry) : (cr->cy + cr->ry);
    }
    return loaded > 0;
}

static void add_top_bar(bool include_back_start) {
    double W = (double)g_scr_w;
    double H = (double)g_scr_h;
    double U = (W < H ? W : H) / 10.0;
    double pill_y = 0.14 * U;
    double pill_h = 0.39 * U;
    double pill_gap = 0.11 * U;
    bool show_mode_btn = (g_cfg.auto_menu_layout && layout_supports_menu_switch() &&
                          !g_cfg.preview_mode && !g_cfg.edit_mode);

    double w_back = include_back_start ? 1.08 * U : 0.0;
    double w_mode = show_mode_btn ? (g_in_menu_mode ? 1.48 * U : 1.24 * U) : 0.0;
    double w_steam = 1.14 * U;
    double w_qam = 0.88 * U;
    double w_hide = 0.72 * U;
    double w_start = include_back_start ? 1.14 * U : 0.0;

    int count = 3 + (include_back_start ? 2 : 0) + (show_mode_btn ? 1 : 0);
    double total_w = w_back + w_mode + w_steam + w_qam + w_hide + w_start + (count - 1) * pill_gap;
    double px = (W - total_w) * 0.5;

    if (include_back_start) {
        add_rect_px(CTRL_PILL, "BACK", BTN_SELECT, px, pill_y, w_back, pill_h, false, 0, 0, 0);
        px += w_back + pill_gap;
    }
    if (show_mode_btn) {
        /* Subtle cyan accent when ready to jump into Race/Game, muted slate when in gameplay */
        bool accent_mode = g_in_menu_mode;
        add_rect_px(CTRL_MODE_TOGGLE, gameplay_pill_label(), 0, px, pill_y, w_mode, pill_h,
                    accent_mode, 0.24, 0.72, 0.92);
        px += w_mode + pill_gap;
    }
    add_rect_px(CTRL_STEAM_GUIDE, "STEAM", BTN_MODE, px, pill_y, w_steam, pill_h, false, 0, 0, 0);
    px += w_steam + pill_gap;
    add_rect_px(CTRL_STEAM_QAM, "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2", 0, px, pill_y, w_qam, pill_h, false, 0, 0, 0);
    px += w_qam + pill_gap;
    add_rect_px(CTRL_QUICK_HIDE, "HIDE", 0, px, pill_y, w_hide, pill_h, false, 0, 0, 0);
    px += w_hide + pill_gap;
    if (include_back_start) {
        add_rect_px(CTRL_PILL, "START", BTN_START, px, pill_y, w_start, pill_h, false, 0, 0, 0);
    }
}

static void rebuild_layout(void) {
    g_nctrls = 0;
    g_steer_l_idx = -1;
    g_steer_r_idx = -1;
    g_steer_bar_l = g_steer_bar_t = g_steer_bar_r = g_steer_bar_b = 0;
    g_steer_axis = 0.0;

    LayoutPreset cur = (g_in_menu_mode && !g_cfg.preview_mode && !g_cfg.edit_mode) ? LAYOUT_FULL : g_cfg.gameplay_layout;
    g_cfg.active_layout = cur;

    double sc = g_cfg.scale;
    if (sc < 0.75) sc = 0.75;
    if (sc > 1.30) sc = 1.30;

    double W = (double)g_scr_w;
    double H = (double)g_scr_h;

    if (cur == LAYOUT_CUSTOM) {
        inspect_custom_layout_flags(g_custom_layout_path);
        if (load_custom_layout_file(g_custom_layout_path)) {
            bool has_qh = false, has_mt = false;
            for (int i = 0; i < g_nctrls; i++) {
                if (g_ctrls[i].kind == CTRL_QUICK_HIDE) has_qh = true;
                if (g_ctrls[i].kind == CTRL_MODE_TOGGLE) has_mt = true;
            }
            double U = (W < H ? W : H) / 10.0;
            double pill_y = 0.14 * U;
            double pill_h = 0.39 * U;
            if (!has_qh) {
                double w_hide = 0.72 * U;
                add_rect_px(CTRL_QUICK_HIDE, "HIDE", 0, W * 0.5 + 1.28 * U, pill_y, w_hide, pill_h, false, 0, 0, 0);
            }
            if (!has_mt && g_cfg.auto_menu_layout && g_custom_needs_menu &&
                !g_cfg.preview_mode && !g_cfg.edit_mode) {
                double w_mode = 1.24 * U;
                add_rect_px(CTRL_MODE_TOGGLE, gameplay_pill_label(), 0,
                            W * 0.245, pill_y, w_mode, pill_h,
                            false, 0.24, 0.72, 0.92);
            }
            export_layout_file(g_current_layout_path);
            g_dirty = true;
            g_full_redraw = true;
            return;
        }
        /* Fallback to full gamepad if custom file missing */
        cur = LAYOUT_FULL;
        g_cfg.active_layout = cur;
    }

    if (cur == LAYOUT_FLATOUT) {
        /*
         * Exact FlatOut Ultimate Carnage Android port layout (TouchPadView MODE_RACE_BUTTONS):
         *  - Bottom-Left: wide continuous slide-steer paddles (◀ / ▶) -> analog Left Stick X
         *  - Mid-Left: CAM (Y / BTN_NORTH, sky-blue) + RESET (X / BTN_WEST, amber-gold)
         *  - Bottom-Right: tall vertical ribbed metal GAS pedal (RT, emerald) + BRAKE pedal (LT, coral)
         *  - Above Pedals: large circular NITRO (A / BTN_SOUTH, orange) + DRIFT (B / BTN_EAST, red)
         *  - Mid-Right: compact LB / RB keys
         *  - Top-Center: compact pill bar (BACK | МЕНЮ | STEAM | ••• | START)
         */
        double U = (W < H ? W : H) / 10.0;
        double btnU = U * sc;

        double margin_x = 0.48 * U;
        double steer_w = 2.55 * btnU;
        double steer_h = 2.45 * btnU;
        double steer_gap = 0.28 * btnU;
        double bottom_y = H - 0.45 * U;
        double steer_top = bottom_y - steer_h;

        g_steer_l_idx = add_rect_px(CTRL_STEER_L, "\xE2\x97\x80", 0,
                                    margin_x, steer_top, steer_w, steer_h,
                                    true, 0.48, 0.78, 0.90);
        g_steer_r_idx = add_rect_px(CTRL_STEER_R, "\xE2\x96\xB6", 0,
                                    margin_x + steer_w + steer_gap, steer_top, steer_w, steer_h,
                                    true, 0.48, 0.78, 0.90);
        g_steer_bar_l = margin_x;
        g_steer_bar_t = steer_top;
        g_steer_bar_r = margin_x + steer_w * 2.0 + steer_gap;
        g_steer_bar_b = bottom_y;

        /* Mid-Left CAM (Y / BTN_NORTH) + RESET (X / BTN_WEST) — exact FlatOut UC PC Xbox bindings */
        double key_w = 1.48 * btnU;
        double key_h = 0.68 * btnU;
        double key_y = 2.15 * U;
        double key_gap = 0.22 * U;
        add_rect_px(CTRL_KEY_RECT, "CAM", BTN_NORTH,
                    margin_x, key_y, key_w, key_h,
                    true, 0.24, 0.55, 0.88);
        add_rect_px(CTRL_KEY_RECT, "RESET", BTN_WEST,
                    margin_x + key_w + key_gap, key_y, key_w, key_h,
                    true, 0.96, 0.76, 0.23);

        /* Bottom-Right GAS (RT) & BRAKE (LT) ribbed metal pedals */
        double gas_w = 1.85 * btnU;
        double gas_h = 3.15 * btnU;
        double brk_w = 1.75 * btnU;
        double brk_h = 2.25 * btnU;
        double right_edge = W - margin_x;
        double gas_x = right_edge - gas_w;
        double gas_y = bottom_y - gas_h;
        double brk_x = gas_x - 0.34 * btnU - brk_w;
        double brk_y = bottom_y - brk_h;

        add_rect_px(CTRL_PEDAL_GAS, g_cfg.lang_ru ? "\xD0\x93\xD0\x90\xD0\x97" : "GAS", 0,
                    gas_x, gas_y, gas_w, gas_h,
                    true, 0.36, 0.78, 0.50);
        add_rect_px(CTRL_PEDAL_BRAKE, g_cfg.lang_ru ? "\xD0\xA2\xD0\x9E\xD0\xA0\xD0\x9C\xD0\x9E\xD0\x97" : "BRAKE", 0,
                    brk_x, brk_y, brk_w, brk_h,
                    true, 0.91, 0.27, 0.36);

        /* Above Pedals: NITRO (A) & DRIFT / HANDBRAKE (B) */
        double nitro_r = 0.86 * btnU;
        double drift_r = 0.68 * btnU;
        double upper_floor = key_y + key_h + 0.20 * U;
        double nitro_cy = gas_y - 0.32 * btnU - nitro_r;
        if (nitro_cy < upper_floor + nitro_r) nitro_cy = upper_floor + nitro_r;
        double drift_cy = brk_y - 0.36 * btnU - drift_r;
        if (drift_cy < upper_floor + drift_r) drift_cy = upper_floor + drift_r;

        add_ctrl_px(CTRL_BUTTON, "NITRO", BTN_SOUTH,
                    gas_x + gas_w * 0.45, nitro_cy, nitro_r, nitro_r,
                    true, 1.00, 0.55, 0.10);
        add_ctrl_px(CTRL_BUTTON, g_cfg.lang_ru ? "\xD0\x94\xD0\xA0\xD0\x98\xD0\xA4\xD0\xA2" : "DRIFT", BTN_EAST,
                    brk_x + brk_w * 0.42, drift_cy, drift_r, drift_r,
                    true, 0.91, 0.27, 0.36);

        double sh_w = 1.15 * btnU;
        add_rect_px(CTRL_KEY_RECT, "RB", BTN_TR, right_edge - sh_w, key_y, sh_w, key_h, false, 0, 0, 0);
        add_rect_px(CTRL_KEY_RECT, "LB", BTN_TL, right_edge - sh_w * 2.0 - key_gap, key_y, sh_w, key_h, false, 0, 0, 0);

        add_top_bar(true);
        export_layout_file(g_current_layout_path);
        g_dirty = true;
        g_full_redraw = true;
        return;
    }

    if (cur == LAYOUT_STEAMDECK) {
        /* Authentic Steam Deck layout with dual capacitive square touchpads + L4/L5/R4/R5 grip paddles */
        double asp = H / W;
        /* Left wing: LT/LB, D-Pad, Left Stick, Square Left Touchpad, L4/L5 paddles */
        add_ctrl(CTRL_TRIGGER_L, "LT", 0, 0.085, 0.19, 0.068, 0.036, false, 0, 0, 0);
        add_ctrl(CTRL_PILL, "LB", BTN_TL, 0.085, 0.29, 0.064, 0.030, false, 0, 0, 0);
        add_ctrl(CTRL_DPAD, "DPAD", 0, 0.065, 0.46, 0.062, 0.062, false, 0, 0, 0);
        add_ctrl(CTRL_STICK_L, "L", 0, 0.165, 0.49, 0.082, 0.082, false, 0, 0, 0);
        add_ctrl(CTRL_TRACKPAD_L, "PAD L", 0, 0.172, 0.75, 0.084, 0.084, true, 0.36, 0.72, 0.96);
        add_ctrl(CTRL_KEY_RECT, "L4", BTN_SOUTH, 0.044, 0.70, 0.040, 0.030, true, 0.20, 0.83, 0.60);
        add_ctrl(CTRL_KEY_RECT, "L5", BTN_THUMBL, 0.044, 0.81, 0.040, 0.030, false, 0, 0, 0);
        add_ctrl(CTRL_PILL, "VIEW", BTN_SELECT, 0.370, 0.92, 0.050, 0.026, false, 0, 0, 0);

        /* Right wing: RT/RB, ABXY diamond, Right Stick, Square Right Touchpad, R4/R5 paddles */
        add_ctrl(CTRL_TRIGGER_R, "RT", 0, 0.915, 0.19, 0.068, 0.036, false, 0, 0, 0);
        add_ctrl(CTRL_PILL, "RB", BTN_TR, 0.915, 0.29, 0.064, 0.030, false, 0, 0, 0);
        double bx = 0.922, by = 0.46, spread = 0.054 * sc;
        add_ctrl(CTRL_BUTTON, "A", BTN_SOUTH, bx, by + spread, 0.034, 0.034, true, 0.20, 0.83, 0.60);
        add_ctrl(CTRL_BUTTON, "B", BTN_EAST,  bx + spread * asp * 1.05, by, 0.034, 0.034, true, 0.97, 0.44, 0.44);
        add_ctrl(CTRL_BUTTON, "X", BTN_WEST,  bx - spread * asp * 1.05, by, 0.034, 0.034, true, 0.38, 0.65, 0.98);
        add_ctrl(CTRL_BUTTON, "Y", BTN_NORTH, bx, by - spread, 0.034, 0.034, true, 0.98, 0.75, 0.14);
        add_ctrl(CTRL_STICK_R, "R", 0, 0.810, 0.49, 0.076, 0.076, false, 0, 0, 0);
        add_ctrl(CTRL_TRACKPAD_R, "PAD R", 0, 0.828, 0.75, 0.088, 0.088, true, 0.36, 0.72, 0.96);
        add_ctrl(CTRL_KEY_RECT, "R4", BTN_EAST, 0.956, 0.70, 0.040, 0.030, true, 0.97, 0.44, 0.44);
        add_ctrl(CTRL_KEY_RECT, "R5", BTN_THUMBR, 0.956, 0.81, 0.040, 0.030, false, 0, 0, 0);
        add_ctrl(CTRL_PILL, "MENU", BTN_START, 0.630, 0.92, 0.050, 0.026, false, 0, 0, 0);

        add_top_bar(false);
        export_layout_file(g_current_layout_path);
        g_dirty = true;
        g_full_redraw = true;
        return;
    }

    if (cur == LAYOUT_HYBRID_FPS) {
        /* Mobile Shooter Hybrid: Floating Left Stick + Full Right-Half Touch-Look Aim Zone + Claw/Thumb Arc */
        add_rect_px(CTRL_AIM_ZONE, g_cfg.lang_ru ? "\xD0\x9E\xD0\x91\xD0\x97\xD0\x9E\xD0\xA0" : "AIM", 0,
                    W * 0.47, H * 0.10, W * 0.52, H * 0.88,
                    true, 0.24, 0.76, 0.98);

        /* Left half: Floating Left Stick + 3-finger claw Fire/ADS + Sprint/LB + compact D-Pad */
        add_ctrl(CTRL_STICK_L, "L", 0, 0.145, 0.73, 0.118, 0.118, false, 0, 0, 0);
        add_ctrl(CTRL_TRIGGER_R, g_cfg.lang_ru ? "\xD0\x9E\xD0\x93\xD0\x9E\xD0\x9D\xD0\xAC" : "FIRE", 0,
                 0.095, 0.23, 0.072, 0.048, true, 0.97, 0.36, 0.36);
        add_ctrl(CTRL_TRIGGER_L, "ADS", 0, 0.095, 0.35, 0.068, 0.040, true, 0.36, 0.72, 0.98);
        add_ctrl(CTRL_PILL, "LB", BTN_TL, 0.095, 0.46, 0.060, 0.030, false, 0, 0, 0);
        add_ctrl(CTRL_BUTTON, "L3", BTN_THUMBL, 0.046, 0.56, 0.034, 0.034, false, 0, 0, 0);
        add_ctrl(CTRL_DPAD, "DPAD", 0, 0.285, 0.82, 0.064, 0.064, false, 0, 0, 0);
        add_ctrl(CTRL_PILL, "VIEW", BTN_SELECT, 0.385, 0.92, 0.048, 0.026, false, 0, 0, 0);

        /* Right half: ergonomic mobile FPS action arc drawn OVER the full touch-aim zone */
        add_ctrl(CTRL_TRIGGER_R, g_cfg.lang_ru ? "\xD0\x9E\xD0\x93\xD0\x9E\xD0\x9D\xD0\xAC" : "FIRE", 0,
                 0.880, 0.67, 0.074, 0.056, true, 0.97, 0.36, 0.36);
        add_ctrl(CTRL_TRIGGER_L, "ADS", 0, 0.915, 0.46, 0.066, 0.044, true, 0.36, 0.72, 0.98);
        add_ctrl(CTRL_PILL, "RB", BTN_TR, 0.915, 0.32, 0.060, 0.030, false, 0, 0, 0);
        add_ctrl(CTRL_BUTTON, "A", BTN_SOUTH, 0.785, 0.84, 0.043, 0.043, true, 0.20, 0.83, 0.60);
        add_ctrl(CTRL_BUTTON, "B", BTN_EAST,  0.885, 0.86, 0.040, 0.040, true, 0.97, 0.44, 0.44);
        add_ctrl(CTRL_BUTTON, "X", BTN_WEST,  0.745, 0.69, 0.040, 0.040, true, 0.38, 0.65, 0.98);
        add_ctrl(CTRL_BUTTON, "Y", BTN_NORTH, 0.795, 0.54, 0.040, 0.040, true, 0.98, 0.75, 0.14);
        add_ctrl(CTRL_BUTTON, "R3", BTN_THUMBR, 0.955, 0.76, 0.034, 0.034, false, 0, 0, 0);
        add_ctrl(CTRL_PILL, "MENU", BTN_START, 0.615, 0.92, 0.048, 0.026, false, 0, 0, 0);

        add_top_bar(false);
        export_layout_file(g_current_layout_path);
        g_dirty = true;
        g_full_redraw = true;
        return;
    }

    if (cur == LAYOUT_FULL) {
        add_ctrl(CTRL_STICK_L, "L", 0, 0.125, 0.74, 0.105, 0.105, false, 0, 0, 0);
        add_ctrl(CTRL_DPAD, "DPAD", 0, 0.255, 0.80, 0.088, 0.088, false, 0, 0, 0);
        add_ctrl(CTRL_BUTTON, "L3", BTN_THUMBL, 0.055, 0.56, 0.036, 0.036, false, 0, 0, 0);
        add_ctrl(CTRL_PILL, "LB", BTN_TL, 0.100, 0.36, 0.068, 0.034, false, 0, 0, 0);
        add_ctrl(CTRL_TRIGGER_L, "LT", 0, 0.100, 0.25, 0.072, 0.040, false, 0, 0, 0);
        add_ctrl(CTRL_PILL, "VIEW", BTN_SELECT, 0.380, 0.92, 0.052, 0.028, false, 0, 0, 0);

        double bx = 0.858, by = 0.69, spread = 0.068 * sc;
        double asp = H / W;
        add_ctrl(CTRL_BUTTON, "A", BTN_SOUTH, bx, by + spread, 0.043, 0.043, true, 0.20, 0.83, 0.60);
        add_ctrl(CTRL_BUTTON, "B", BTN_EAST,  bx + spread * asp * 1.05, by, 0.043, 0.043, true, 0.97, 0.44, 0.44);
        add_ctrl(CTRL_BUTTON, "X", BTN_WEST,  bx - spread * asp * 1.05, by, 0.043, 0.043, true, 0.38, 0.65, 0.98);
        add_ctrl(CTRL_BUTTON, "Y", BTN_NORTH, bx, by - spread, 0.043, 0.043, true, 0.98, 0.75, 0.14);

        add_ctrl(CTRL_STICK_R, "R", 0, 0.720, 0.80, 0.092, 0.092, false, 0, 0, 0);
        add_ctrl(CTRL_BUTTON, "R3", BTN_THUMBR, 0.945, 0.56, 0.036, 0.036, false, 0, 0, 0);
        add_ctrl(CTRL_PILL, "RB", BTN_TR, 0.900, 0.36, 0.068, 0.034, false, 0, 0, 0);
        add_ctrl(CTRL_TRIGGER_R, "RT", 0, 0.900, 0.25, 0.072, 0.040, false, 0, 0, 0);
        add_ctrl(CTRL_PILL, "MENU", BTN_START, 0.620, 0.92, 0.052, 0.028, false, 0, 0, 0);
    } else if (cur == LAYOUT_RACING) {
        add_ctrl(CTRL_STICK_L, "L", 0, 0.145, 0.74, 0.125, 0.125, false, 0, 0, 0);
        add_ctrl(CTRL_TRIGGER_L, "LT", 0, 0.115, 0.36, 0.088, 0.054, true, 0.97, 0.44, 0.44);
        add_ctrl(CTRL_PILL, "LB", BTN_TL, 0.115, 0.23, 0.068, 0.034, false, 0, 0, 0);
        add_ctrl(CTRL_PILL, "VIEW", BTN_SELECT, 0.380, 0.92, 0.052, 0.028, false, 0, 0, 0);

        add_ctrl(CTRL_TRIGGER_R, "RT", 0, 0.885, 0.76, 0.092, 0.066, true, 0.20, 0.83, 0.60);
        double bx = 0.850, by = 0.43, spread = 0.062 * sc;
        double asp = H / W;
        add_ctrl(CTRL_BUTTON, "A", BTN_SOUTH, bx, by + spread, 0.039, 0.039, true, 0.20, 0.83, 0.60);
        add_ctrl(CTRL_BUTTON, "B", BTN_EAST,  bx + spread * asp * 1.05, by, 0.039, 0.039, true, 0.97, 0.44, 0.44);
        add_ctrl(CTRL_BUTTON, "X", BTN_WEST,  bx - spread * asp * 1.05, by, 0.039, 0.039, true, 0.38, 0.65, 0.98);
        add_ctrl(CTRL_BUTTON, "Y", BTN_NORTH, bx, by - spread, 0.039, 0.039, true, 0.98, 0.75, 0.14);
        add_ctrl(CTRL_PILL, "RB", BTN_TR, 0.885, 0.23, 0.068, 0.034, false, 0, 0, 0);
        add_ctrl(CTRL_PILL, "MENU", BTN_START, 0.620, 0.92, 0.052, 0.028, false, 0, 0, 0);
    } else if (cur == LAYOUT_KBD_FPS) {
        /* PC FPS Keyboard + Mouse: WASD movement pad + Shift/Ctrl/Tab/Esc left; Mouse Aim + LMB/RMB + Space/R/E/F/1-3 right */
        add_ctrl(CTRL_WASD_PAD, "WASD", 0, 0.140, 0.72, 0.115, 0.115, true, 0.36, 0.72, 0.98);
        add_ctrl(CTRL_KBD_KEY, "SHIFT", KEY_LEFTSHIFT, 0.062, 0.44, 0.052, 0.032, false, 0, 0, 0);
        add_ctrl(CTRL_KBD_KEY, "CTRL",  KEY_LEFTCTRL,  0.062, 0.54, 0.052, 0.032, false, 0, 0, 0);
        add_ctrl(CTRL_KBD_KEY, "TAB",   KEY_TAB,       0.062, 0.34, 0.048, 0.028, false, 0, 0, 0);
        add_ctrl(CTRL_KBD_KEY, "ESC",   KEY_ESC,       0.062, 0.24, 0.048, 0.028, false, 0, 0, 0);
        add_ctrl(CTRL_KBD_KEY, "Q",     KEY_Q,         0.165, 0.44, 0.034, 0.032, false, 0, 0, 0);
        add_ctrl(CTRL_KBD_KEY, "G",     KEY_G,         0.245, 0.88, 0.034, 0.032, false, 0, 0, 0);

        add_ctrl(CTRL_AIM_ZONE, "AIM", 0, 0.720, 0.54, 0.270, 0.390, true, 0.24, 0.76, 0.98);
        add_ctrl(CTRL_MOUSE_BTN, "LMB", BTN_LEFT,  0.905, 0.74, 0.068, 0.052, true, 0.97, 0.40, 0.36);
        add_ctrl(CTRL_MOUSE_BTN, "RMB", BTN_RIGHT, 0.905, 0.58, 0.060, 0.042, true, 0.36, 0.72, 0.98);
        add_ctrl(CTRL_KBD_KEY, "SPACE", KEY_SPACE, 0.760, 0.88, 0.072, 0.036, true, 0.20, 0.83, 0.60);
        add_ctrl(CTRL_KBD_KEY, "R",     KEY_R,     0.790, 0.72, 0.036, 0.034, true, 0.98, 0.75, 0.14);
        add_ctrl(CTRL_KBD_KEY, "E",     KEY_E,     0.805, 0.56, 0.036, 0.034, true, 0.20, 0.83, 0.60);
        add_ctrl(CTRL_KBD_KEY, "F",     KEY_F,     0.915, 0.42, 0.036, 0.034, false, 0, 0, 0);
        add_ctrl(CTRL_KBD_KEY, "1",     KEY_1,     0.740, 0.22, 0.032, 0.030, false, 0, 0, 0);
        add_ctrl(CTRL_KBD_KEY, "2",     KEY_2,     0.815, 0.22, 0.032, 0.030, false, 0, 0, 0);
        add_ctrl(CTRL_KBD_KEY, "3",     KEY_3,     0.890, 0.22, 0.032, 0.030, false, 0, 0, 0);
    } else if (cur == LAYOUT_KBD_RPG) {
        /* PC RPG / Strategy Keyboard + Mouse: WASD + Hotbar 1-5 + Inventory/Map/QuickSave + Mouse clicks */
        add_ctrl(CTRL_WASD_PAD, "WASD", 0, 0.130, 0.74, 0.105, 0.105, true, 0.36, 0.72, 0.98);
        add_ctrl(CTRL_KBD_KEY, "ESC",   KEY_ESC,       0.058, 0.22, 0.044, 0.028, false, 0, 0, 0);
        add_ctrl(CTRL_KBD_KEY, "TAB",   KEY_TAB,       0.058, 0.32, 0.044, 0.028, false, 0, 0, 0);
        add_ctrl(CTRL_KBD_KEY, "I",     KEY_I,         0.058, 0.42, 0.038, 0.030, true, 0.98, 0.75, 0.14);
        add_ctrl(CTRL_KBD_KEY, "M",     KEY_M,         0.058, 0.52, 0.038, 0.030, true, 0.36, 0.72, 0.98);
        add_ctrl(CTRL_KBD_KEY, "F5",    KEY_F5,        0.135, 0.22, 0.040, 0.028, true, 0.20, 0.83, 0.60);

        add_ctrl(CTRL_KBD_KEY, "1",     KEY_1,         0.340, 0.91, 0.034, 0.032, false, 0, 0, 0);
        add_ctrl(CTRL_KBD_KEY, "2",     KEY_2,         0.415, 0.91, 0.034, 0.032, false, 0, 0, 0);
        add_ctrl(CTRL_KBD_KEY, "3",     KEY_3,         0.490, 0.91, 0.034, 0.032, false, 0, 0, 0);
        add_ctrl(CTRL_KBD_KEY, "4",     KEY_4,         0.565, 0.91, 0.034, 0.032, false, 0, 0, 0);
        add_ctrl(CTRL_KBD_KEY, "5",     KEY_5,         0.640, 0.91, 0.034, 0.032, false, 0, 0, 0);

        add_ctrl(CTRL_TRACKPAD_R, "MOUSE", 0,          0.830, 0.62, 0.115, 0.130, true, 0.36, 0.72, 0.96);
        add_ctrl(CTRL_MOUSE_BTN, "LMB", BTN_LEFT,      0.775, 0.87, 0.056, 0.036, true, 0.20, 0.83, 0.60);
        add_ctrl(CTRL_MOUSE_BTN, "RMB", BTN_RIGHT,     0.900, 0.87, 0.056, 0.036, true, 0.97, 0.44, 0.44);
        add_ctrl(CTRL_KBD_KEY, "SPACE", KEY_SPACE,     0.895, 0.32, 0.068, 0.034, true, 0.98, 0.75, 0.14);
        add_ctrl(CTRL_KBD_KEY, "E",     KEY_E,         0.895, 0.43, 0.040, 0.034, true, 0.20, 0.83, 0.60);
    } else if (cur == LAYOUT_COMPACT) {
        add_ctrl(CTRL_STICK_L, "L", 0, 0.105, 0.79, 0.090, 0.090, false, 0, 0, 0);
        add_ctrl(CTRL_DPAD, "DPAD", 0, 0.215, 0.83, 0.070, 0.070, false, 0, 0, 0);
        add_ctrl(CTRL_PILL, "LB", BTN_TL, 0.085, 0.50, 0.058, 0.030, false, 0, 0, 0);
        add_ctrl(CTRL_TRIGGER_L, "LT", 0, 0.085, 0.40, 0.062, 0.034, false, 0, 0, 0);

        double bx = 0.888, by = 0.75, spread = 0.058 * sc;
        double asp = H / W;
        add_ctrl(CTRL_BUTTON, "A", BTN_SOUTH, bx, by + spread, 0.037, 0.037, true, 0.20, 0.83, 0.60);
        add_ctrl(CTRL_BUTTON, "B", BTN_EAST,  bx + spread * asp * 1.05, by, 0.037, 0.037, true, 0.97, 0.44, 0.44);
        add_ctrl(CTRL_BUTTON, "X", BTN_WEST,  bx - spread * asp * 1.05, by, 0.037, 0.037, true, 0.38, 0.65, 0.98);
        add_ctrl(CTRL_BUTTON, "Y", BTN_NORTH, bx, by - spread, 0.037, 0.037, true, 0.98, 0.75, 0.14);
        add_ctrl(CTRL_STICK_R, "R", 0, 0.770, 0.83, 0.076, 0.076, false, 0, 0, 0);
        add_ctrl(CTRL_PILL, "RB", BTN_TR, 0.915, 0.50, 0.058, 0.030, false, 0, 0, 0);
        add_ctrl(CTRL_TRIGGER_R, "RT", 0, 0.915, 0.40, 0.062, 0.034, false, 0, 0, 0);
        add_ctrl(CTRL_PILL, "MENU", BTN_START, 0.600, 0.93, 0.048, 0.024, false, 0, 0, 0);
        add_ctrl(CTRL_PILL, "VIEW", BTN_SELECT, 0.400, 0.93, 0.048, 0.024, false, 0, 0, 0);
    } else {
        add_ctrl(CTRL_STICK_L, "L", 0, 0.140, 0.75, 0.118, 0.118, false, 0, 0, 0);
        add_ctrl(CTRL_TRIGGER_L, "LT", 0, 0.120, 0.24, 0.088, 0.054, false, 0, 0, 0);
        add_ctrl(CTRL_PILL, "LB", BTN_TL, 0.120, 0.37, 0.068, 0.034, false, 0, 0, 0);
        add_ctrl(CTRL_DPAD, "DPAD", 0, 0.270, 0.83, 0.072, 0.072, false, 0, 0, 0);
        add_ctrl(CTRL_BUTTON, "L3", BTN_THUMBL, 0.052, 0.54, 0.038, 0.038, false, 0, 0, 0);

        add_ctrl(CTRL_STICK_R, "R", 0, 0.840, 0.75, 0.118, 0.118, false, 0, 0, 0);
        add_ctrl(CTRL_TRIGGER_R, "RT", 0, 0.880, 0.24, 0.088, 0.054, true, 0.97, 0.44, 0.44);
        add_ctrl(CTRL_PILL, "RB", BTN_TR, 0.880, 0.37, 0.068, 0.034, false, 0, 0, 0);
        add_ctrl(CTRL_BUTTON, "R3", BTN_THUMBR, 0.948, 0.54, 0.038, 0.038, false, 0, 0, 0);
        add_ctrl(CTRL_BUTTON, "A", BTN_SOUTH, 0.725, 0.62, 0.042, 0.042, true, 0.20, 0.83, 0.60);
        add_ctrl(CTRL_BUTTON, "B", BTN_EAST,  0.775, 0.53, 0.040, 0.040, true, 0.97, 0.44, 0.44);
        add_ctrl(CTRL_BUTTON, "X", BTN_WEST,  0.675, 0.53, 0.040, 0.040, true, 0.38, 0.65, 0.98);
        add_ctrl(CTRL_BUTTON, "Y", BTN_NORTH, 0.725, 0.45, 0.040, 0.040, true, 0.98, 0.75, 0.14);
        add_ctrl(CTRL_PILL, "VIEW", BTN_SELECT, 0.390, 0.92, 0.048, 0.026, false, 0, 0, 0);
        add_ctrl(CTRL_PILL, "MENU", BTN_START,  0.610, 0.92, 0.048, 0.026, false, 0, 0, 0);
    }

    add_top_bar(false);
    export_layout_file(g_current_layout_path);
    g_dirty = true;
    g_full_redraw = true;
}

/* =========================================================================
 * Cairo Precision Rendering with Dirty-Rect Clipping (Near-Zero CPU/BW)
 * ========================================================================= */
static void cairo_rounded_rect(cairo_t *cr, double x, double y, double w, double h, double r) {
    if (r > h * 0.5) r = h * 0.5;
    if (r > w * 0.5) r = w * 0.5;
    G.cairo_new_sub_path(cr);
    G.cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2.0, 0.0);
    G.cairo_arc(cr, x + w - r, y + h - r, r, 0.0, M_PI / 2.0);
    G.cairo_arc(cr, x + r, y + h - r, r, M_PI / 2.0, M_PI);
    G.cairo_arc(cr, x + r, y + r, r, M_PI, 3.0 * M_PI / 2.0);
    G.cairo_close_path(cr);
}

static void draw_centered_text(cairo_t *cr, double cx, double cy, const char *txt,
                               double font_size, double r, double g, double b, double a) {
    cairo_text_extents_t ext;
    G.cairo_select_font_face(cr, "sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    G.cairo_set_font_size(cr, font_size);
    G.cairo_text_extents(cr, txt, &ext);
    G.cairo_set_source_rgba(cr, r, g, b, a);
    G.cairo_move_to(cr, cx - ext.width * 0.5 - ext.x_bearing,
                    cy - ext.height * 0.5 - ext.y_bearing);
    G.cairo_show_text(cr, txt);
}

static void control_dirty_bounds(const Control *c, double *x, double *y, double *w, double *h) {
    double pad = 20.0;
    double rx = c->rx, ry = c->ry;
    if (c->kind == CTRL_STICK_L || c->kind == CTRL_STICK_R) {
        /* Generous bounds covering max 35% floating shift + full outer ring + knob + shadow */
        rx = c->rx * 1.72;
        ry = c->ry * 1.72;
        pad = 24.0;
    }
    double x0 = floor(c->cx - rx - pad);
    double y0 = floor(c->cy - ry - pad);
    double x1 = ceil(c->cx + rx + pad);
    double y1 = ceil(c->cy + ry + pad);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > g_win_w) x1 = g_win_w;
    if (y1 > g_scr_h) y1 = g_scr_h;
    *x = x0; *y = y0; *w = x1 - x0; *h = y1 - y0;
}

static const char *tp_mode_tag(TrackpadMode m) {
    switch (m) {
        case TP_MOUSE:   return "MOUSE";
        case TP_STICK_R: return "AIM";
        case TP_STICK_L: return "MOVE";
        case TP_SCROLL:  return "SCROLL";
        default:         return "DPAD";
    }
}

static void draw_control(cairo_t *cr, const Control *c, double op) {
    if (c->btn_alpha >= 0.20 && c->btn_alpha <= 1.0)
        op = c->btn_alpha;
    bool active_vis = c->pressed || c->latched;
    double press_scale = active_vis ? 0.95 : 1.0;

    if (c->kind == CTRL_AIM_ZONE) {
        double left = c->cx - c->rx, top = c->cy - c->ry;
        double w = c->rx * 2.0, h = c->ry * 2.0;
        if (g_cfg.edit_mode || g_cfg.preview_mode) {
            cairo_rounded_rect(cr, left, top, w, h, 24.0);
            G.cairo_set_source_rgba(cr, 0.16, 0.64, 0.95, 0.11);
            G.cairo_fill_preserve(cr);
            G.cairo_set_line_width(cr, 2.4);
            G.cairo_set_source_rgba(cr, 0.28, 0.80, 1.0, 0.68);
            G.cairo_stroke(cr);
            const char *mode_s = (g_cfg.aim_mode == AIM_MOUSE)
                ? (g_cfg.lang_ru ? "\xD0\x9E\xD0\x91\xD0\x97\xD0\x9E\xD0\xA0 (\xD0\x9C\xD0\xAB\xD0\xA8\xD0\xAC)" : "TOUCH AIM (MOUSE)")
                : (g_cfg.lang_ru ? "\xD0\x9E\xD0\x91\xD0\x97\xD0\x9E\xD0\xA0 (\xD0\xA1\xD0\xA2\xD0\x98\xD0\x9A R)" : "TOUCH AIM (R-STICK)");
            draw_centered_text(cr, c->cx, top + 36.0, mode_s, 22.0, 0.72, 0.92, 1.0, 0.88);
        } else {
            /* Ultra-subtle corner brackets during gameplay so screen stays spotless */
            double br = 26.0;
            G.cairo_set_line_width(cr, 2.0);
            G.cairo_set_source_rgba(cr, 0.78, 0.90, 1.0, op * 0.22);
            G.cairo_move_to(cr, left, top + br); G.cairo_line_to(cr, left, top); G.cairo_line_to(cr, left + br, top);
            G.cairo_move_to(cr, left + w - br, top); G.cairo_line_to(cr, left + w, top); G.cairo_line_to(cr, left + w, top + br);
            G.cairo_move_to(cr, left, top + h - br); G.cairo_line_to(cr, left, top + h); G.cairo_line_to(cr, left + br, top + h);
            G.cairo_move_to(cr, left + w - br, top + h); G.cairo_line_to(cr, left + w, top + h); G.cairo_line_to(cr, left + w, top + h - br);
            G.cairo_stroke(cr);
        }
        return;
    }

    if (c->kind == CTRL_TRACKPAD_L || c->kind == CTRL_TRACKPAD_R) {
        double hw = c->rx * (c->pressed ? 0.985 : 1.0);
        double hh = c->ry * (c->pressed ? 0.985 : 1.0);
        double left = c->cx - hw, top = c->cy - hh;
        double w = hw * 2.0, h = hh * 2.0;
        double rad = (w < h ? w : h) * 0.14;

        /* Subtle drop shadow */
        cairo_rounded_rect(cr, left, top + 4.0, w, h, rad);
        G.cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, op * 0.34);
        G.cairo_fill(cr);

        /* Frosted dark Steam Deck capacitive surface */
        cairo_rounded_rect(cr, left, top, w, h, rad);
        if (c->pressed)
            G.cairo_set_source_rgba(cr, 0.12, 0.18, 0.24, op * 0.84);
        else
            G.cairo_set_source_rgba(cr, 0.07, 0.09, 0.12, op * 0.72);
        G.cairo_fill_preserve(cr);

        G.cairo_set_line_width(cr, c->pressed ? 3.2 : 2.2);
        if (c->pressed)
            G.cairo_set_source_rgba(cr, 0.36, 0.78, 1.0, op * 0.98);
        else
            G.cairo_set_source_rgba(cr, 0.86, 0.92, 0.98, op * 0.56);
        G.cairo_stroke(cr);

        /* Subtle 5x5 tactile capacitive grid dots */
        G.cairo_set_source_rgba(cr, 0.86, 0.92, 0.98, op * (c->pressed ? 0.28 : 0.16));
        for (int gx = -2; gx <= 2; gx++) {
            for (int gy = -2; gy <= 2; gy++) {
                double px = c->cx + gx * (w * 0.16);
                double py = c->cy + gy * (h * 0.16);
                G.cairo_new_path(cr);
                G.cairo_arc(cr, px, py, 2.0, 0, 2.0 * M_PI);
                G.cairo_fill(cr);
            }
        }

        /* Hairline center cross */
        G.cairo_set_line_width(cr, 1.2);
        G.cairo_set_source_rgba(cr, 0.86, 0.92, 0.98, op * 0.18);
        G.cairo_move_to(cr, c->cx - w * 0.36, c->cy); G.cairo_line_to(cr, c->cx + w * 0.36, c->cy);
        G.cairo_move_to(cr, c->cx, c->cy - h * 0.36); G.cairo_line_to(cr, c->cx, c->cy + h * 0.36);
        G.cairo_stroke(cr);

        /* Mode badge in bottom corner */
        TrackpadMode tm = (c->kind == CTRL_TRACKPAD_L) ? g_cfg.trackpad_l_mode : g_cfg.trackpad_r_mode;
        draw_centered_text(cr, c->cx, top + h - 18.0, tp_mode_tag(tm), 15.0,
                           0.76, 0.88, 0.98, op * 0.78);

        /* Live glowing finger reticle while touched */
        if (c->pressed) {
            double fx = c->cx + c->touch_nx * (hw * 0.82);
            double fy = c->cy + c->touch_ny * (hh * 0.82);
            G.cairo_new_path(cr);
            G.cairo_arc(cr, fx, fy, 26.0, 0, 2.0 * M_PI);
            G.cairo_set_source_rgba(cr, 0.36, 0.80, 1.0, 0.24);
            G.cairo_fill(cr);
            G.cairo_new_path(cr);
            G.cairo_arc(cr, fx, fy, 11.0, 0, 2.0 * M_PI);
            G.cairo_set_source_rgba(cr, 0.86, 0.96, 1.0, 0.92);
            G.cairo_fill(cr);
        }
        return;
    }

    if (c->kind == CTRL_STEER_L || c->kind == CTRL_STEER_R) {
        double hw = c->rx * (c->pressed ? 0.97 : 1.0);
        double hh = c->ry * (c->pressed ? 0.97 : 1.0);
        double rad = (hw < hh ? hw : hh) * 0.24;

        cairo_rounded_rect(cr, c->cx - hw, c->cy - hh + 3.0, hw * 2.0, hh * 2.0, rad);
        G.cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, op * 0.30);
        G.cairo_fill(cr);

        cairo_rounded_rect(cr, c->cx - hw, c->cy - hh, hw * 2.0, hh * 2.0, rad);
        if (c->pressed)
            G.cairo_set_source_rgba(cr, 0.20, 0.36, 0.46, op * 0.86);
        else
            G.cairo_set_source_rgba(cr, 0.09, 0.11, 0.14, op * 0.72);
        G.cairo_fill_preserve(cr);

        G.cairo_set_line_width(cr, c->pressed ? 3.8 : 2.6);
        if (c->pressed)
            G.cairo_set_source_rgba(cr, c->accent_r, c->accent_g, c->accent_b, op * 0.98);
        else
            G.cairo_set_source_rgba(cr, 0.86, 0.91, 0.96, op * 0.62);
        G.cairo_stroke(cr);

        double gs = (hw < hh ? hw : hh) * 0.40;
        G.cairo_new_path(cr);
        if (c->kind == CTRL_STEER_L) {
            G.cairo_move_to(cr, c->cx - gs * 0.75, c->cy);
            G.cairo_line_to(cr, c->cx + gs * 0.55, c->cy - gs * 0.72);
            G.cairo_line_to(cr, c->cx + gs * 0.55, c->cy + gs * 0.72);
        } else {
            G.cairo_move_to(cr, c->cx + gs * 0.75, c->cy);
            G.cairo_line_to(cr, c->cx - gs * 0.55, c->cy - gs * 0.72);
            G.cairo_line_to(cr, c->cx - gs * 0.55, c->cy + gs * 0.72);
        }
        G.cairo_close_path(cr);
        if (c->pressed)
            G.cairo_set_source_rgba(cr, 0.97, 0.99, 1.0, 0.96);
        else
            G.cairo_set_source_rgba(cr, 0.88, 0.92, 0.96, op * 0.82);
        G.cairo_fill(cr);

    } else if (c->kind == CTRL_PEDAL_GAS || c->kind == CTRL_PEDAL_BRAKE) {
        bool is_gas = (c->kind == CTRL_PEDAL_GAS);
        double hw = c->rx * (c->pressed ? 0.97 : 1.0);
        double hh = c->ry * (c->pressed ? 0.97 : 1.0);
        double left = c->cx - hw, top = c->cy - hh;
        double w = hw * 2.0, h = hh * 2.0;
        double rad = w * 0.14;

        cairo_rounded_rect(cr, left, top + 4.0, w, h, rad);
        G.cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, op * 0.34);
        G.cairo_fill(cr);

        cairo_rounded_rect(cr, left, top, w, h, rad);
        if (c->pressed)
            G.cairo_set_source_rgba(cr, c->accent_r * 0.48, c->accent_g * 0.48, c->accent_b * 0.48, op * 0.90);
        else
            G.cairo_set_source_rgba(cr, 0.09, 0.11, 0.14, op * 0.78);
        G.cairo_fill_preserve(cr);

        int ribs = is_gas ? 5 : 4;
        double rib_pad = w * 0.22;
        double y_start = top + h * 0.19;
        double y_end = top + h * 0.66;
        G.cairo_set_line_width(cr, 3.2);
        G.cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        if (c->pressed)
            G.cairo_set_source_rgba(cr, c->accent_r, c->accent_g, c->accent_b, op * 0.96);
        else
            G.cairo_set_source_rgba(cr, 0.78, 0.84, 0.90, op * 0.46);
        for (int r = 0; r < ribs; r++) {
            double ry = y_start + (y_end - y_start) * ((double)r / (double)(ribs - 1));
            G.cairo_move_to(cr, left + rib_pad, ry);
            G.cairo_line_to(cr, left + w - rib_pad, ry);
        }
        G.cairo_stroke(cr);

        cairo_rounded_rect(cr, left, top, w, h, rad);
        G.cairo_set_line_width(cr, c->pressed ? 3.8 : 2.8);
        G.cairo_set_source_rgba(cr, c->accent_r, c->accent_g, c->accent_b, c->pressed ? 0.98 : op * 0.84);
        G.cairo_stroke(cr);

        double fsz = is_gas ? (w * 0.22) : (w * 0.165);
        draw_centered_text(cr, c->cx, top + h * 0.84, c->label, fsz,
                           c->pressed ? 0.99 : 0.92,
                           c->pressed ? 1.00 : 0.95,
                           c->pressed ? 1.00 : 0.98,
                           c->pressed ? 0.98 : op * 0.92);

    } else if (c->kind == CTRL_KEY_RECT && c->custom_shape == 0) {
        double hw = c->rx * press_scale;
        double hh = c->ry * press_scale;
        double rad = hh * 0.34;
        cairo_rounded_rect(cr, c->cx - hw, c->cy - hh, hw * 2.0, hh * 2.0, rad);
        if (c->pressed) {
            if (c->has_accent)
                G.cairo_set_source_rgba(cr, c->accent_r, c->accent_g, c->accent_b, op * 0.88);
            else
                G.cairo_set_source_rgba(cr, 0.90, 0.94, 0.98, op * 0.86);
        } else {
            G.cairo_set_source_rgba(cr, 0.08, 0.10, 0.13, op * 0.78);
        }
        G.cairo_fill_preserve(cr);
        G.cairo_set_line_width(cr, c->pressed ? 3.0 : 2.4);
        if (c->has_accent)
            G.cairo_set_source_rgba(cr, c->accent_r, c->accent_g, c->accent_b, c->pressed ? 0.98 : op * 0.92);
        else
            G.cairo_set_source_rgba(cr, 0.88, 0.92, 0.96, op * (c->pressed ? 0.96 : 0.66));
        G.cairo_stroke(cr);

        double fsz = (strlen(c->label) > 3) ? hh * 0.68 : hh * 0.82;
        draw_centered_text(cr, c->cx, c->cy, c->label, fsz,
                           c->pressed ? 0.06 : 0.95,
                           c->pressed ? 0.08 : 0.97,
                           c->pressed ? 0.11 : 1.00,
                           c->pressed ? 0.96 : op * 0.96);

    } else if (c->kind == CTRL_STICK_L || c->kind == CTRL_STICK_R) {
        double ox = isfinite(c->orig_x) ? c->orig_x : c->cx;
        double oy = isfinite(c->orig_y) ? c->orig_y : c->cy;
        double vx = isfinite(c->vis_x) ? c->vis_x : 0.0;
        double vy = isfinite(c->vis_y) ? c->vis_y : 0.0;
        double vmag = hypot(vx, vy);
        if (vmag > 1.0) { vx /= vmag; vy /= vmag; }
        double R = c->rx;

        G.cairo_new_path(cr);
        G.cairo_arc(cr, ox, oy, R, 0, 2.0 * M_PI);
        G.cairo_set_source_rgba(cr, 0.06, 0.07, 0.09, op * 0.56);
        G.cairo_fill_preserve(cr);
        G.cairo_set_line_width(cr, 2.4);
        G.cairo_set_source_rgba(cr, 0.92, 0.95, 0.98, op * (c->pressed ? 0.92 : 0.60));
        G.cairo_stroke(cr);

        G.cairo_set_line_width(cr, 1.5);
        G.cairo_set_source_rgba(cr, 0.92, 0.95, 0.98, op * 0.22);
        for (int d = 0; d < 4; d++) {
            double ang = d * M_PI * 0.5;
            G.cairo_move_to(cr, ox + cos(ang) * (R * 0.78), oy + sin(ang) * (R * 0.78));
            G.cairo_line_to(cr, ox + cos(ang) * (R * 0.91), oy + sin(ang) * (R * 0.91));
        }
        G.cairo_stroke(cr);

        double travel = R * 0.54;
        double kx = ox + vx * travel;
        double ky = oy + vy * travel;
        double kr = R * 0.42 * (c->pressed ? 0.96 : 1.0);

        G.cairo_new_path(cr);
        G.cairo_arc(cr, kx, ky + 3.0, kr, 0, 2.0 * M_PI);
        G.cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, op * 0.35);
        G.cairo_fill(cr);

        G.cairo_new_path(cr);
        G.cairo_arc(cr, kx, ky, kr, 0, 2.0 * M_PI);
        if (c->pressed)
            G.cairo_set_source_rgba(cr, 0.94, 0.96, 0.99, op * 0.88);
        else
            G.cairo_set_source_rgba(cr, 0.14, 0.16, 0.20, op * 0.86);
        G.cairo_fill_preserve(cr);
        G.cairo_set_line_width(cr, 2.4);
        G.cairo_set_source_rgba(cr, 0.95, 0.97, 1.0, op * (c->pressed ? 0.98 : 0.65));
        G.cairo_stroke(cr);

        G.cairo_new_path(cr);
        G.cairo_arc(cr, kx, ky, kr * 0.62, 0, 2.0 * M_PI);
        G.cairo_set_line_width(cr, 1.4);
        if (c->pressed)
            G.cairo_set_source_rgba(cr, 0.10, 0.12, 0.16, op * 0.30);
        else
            G.cairo_set_source_rgba(cr, 0.92, 0.95, 0.98, op * 0.22);
        G.cairo_stroke(cr);

        draw_centered_text(cr, kx, ky, c->label, kr * 0.56,
                           c->pressed ? 0.08 : 0.94,
                           c->pressed ? 0.10 : 0.96,
                           c->pressed ? 0.14 : 0.99,
                           c->pressed ? 0.95 : op * 0.92);

    } else if (c->kind == CTRL_DPAD) {
        double R = c->rx;
        double arm = R * 0.34;
        double rad = arm * 0.35;

        G.cairo_new_path(cr);
        G.cairo_arc(cr, c->cx, c->cy, R * 0.98, 0, 2.0 * M_PI);
        G.cairo_set_source_rgba(cr, 0.06, 0.07, 0.09, op * 0.42);
        G.cairo_fill(cr);

        G.cairo_set_line_width(cr, 4.4);
        G.cairo_set_source_rgba(cr, 0.92, 0.95, 0.98, op * 0.68);
        cairo_rounded_rect(cr, c->cx - R * 0.88, c->cy - arm, R * 1.76, arm * 2.0, rad);
        G.cairo_stroke(cr);
        cairo_rounded_rect(cr, c->cx - arm, c->cy - R * 0.88, arm * 2.0, R * 1.76, rad);
        G.cairo_stroke(cr);

        G.cairo_set_source_rgba(cr, 0.11, 0.13, 0.16, op * 0.88);
        cairo_rounded_rect(cr, c->cx - R * 0.88, c->cy - arm, R * 1.76, arm * 2.0, rad);
        G.cairo_fill(cr);
        cairo_rounded_rect(cr, c->cx - arm, c->cy - R * 0.88, arm * 2.0, R * 1.76, rad);
        G.cairo_fill(cr);

        G.cairo_new_path(cr);
        G.cairo_arc(cr, c->cx, c->cy, arm * 0.42, 0, 2.0 * M_PI);
        G.cairo_set_source_rgba(cr, 0.06, 0.07, 0.09, op * 0.65);
        G.cairo_fill(cr);

        const int dirs[4][2] = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}};
        for (int d = 0; d < 4; d++) {
            int dx = dirs[d][0], dy = dirs[d][1];
            bool active = (dx != 0 && c->dpad_x == dx) || (dy != 0 && c->dpad_y == dy);
            double px = c->cx + dx * (R * 0.56);
            double py = c->cy + dy * (R * 0.56);
            if (active) {
                G.cairo_new_path(cr);
                G.cairo_arc(cr, px, py, arm * 0.72, 0, 2.0 * M_PI);
                G.cairo_set_source_rgba(cr, 0.94, 0.96, 0.99, op * 0.88);
                G.cairo_fill(cr);
            }
            double s = arm * 0.34;
            G.cairo_new_path(cr);
            if (dy == -1) {
                G.cairo_move_to(cr, px, py - s);
                G.cairo_line_to(cr, px - s, py + s * 0.6);
                G.cairo_line_to(cr, px + s, py + s * 0.6);
            } else if (dy == 1) {
                G.cairo_move_to(cr, px, py + s);
                G.cairo_line_to(cr, px - s, py - s * 0.6);
                G.cairo_line_to(cr, px + s, py - s * 0.6);
            } else if (dx == -1) {
                G.cairo_move_to(cr, px - s, py);
                G.cairo_line_to(cr, px + s * 0.6, py - s);
                G.cairo_line_to(cr, px + s * 0.6, py + s);
            } else {
                G.cairo_move_to(cr, px + s, py);
                G.cairo_line_to(cr, px - s * 0.6, py - s);
                G.cairo_line_to(cr, px - s * 0.6, py + s);
            }
            G.cairo_close_path(cr);
            if (active)
                G.cairo_set_source_rgba(cr, 0.08, 0.10, 0.14, 0.95);
            else
                G.cairo_set_source_rgba(cr, 0.92, 0.95, 0.98, op * 0.72);
            G.cairo_fill(cr);
        }

    } else if (c->kind == CTRL_WASD_PAD) {
        double R = c->rx;
        double kw = R * 0.56;
        double kh = R * 0.52;
        double rad = kw * 0.22;
        const struct { int dx; int dy; const char *ch; double ox; double oy; } ks[4] = {
            { 0, -1, "W",  0.0,       -R * 0.56 },
            { 0,  1, "S",  0.0,        R * 0.56 },
            {-1,  0, "A", -R * 0.62,   R * 0.10 },
            { 1,  0, "D",  R * 0.62,   R * 0.10 }
        };
        G.cairo_new_path(cr);
        G.cairo_arc(cr, c->cx, c->cy, R * 1.02, 0, 2.0 * M_PI);
        G.cairo_set_source_rgba(cr, 0.05, 0.07, 0.10, op * 0.36);
        G.cairo_fill(cr);

        for (int k = 0; k < 4; k++) {
            bool act = (ks[k].dx != 0 && c->dpad_x == ks[k].dx) || (ks[k].dy != 0 && c->dpad_y == ks[k].dy);
            double kx = c->cx + ks[k].ox - kw * 0.5;
            double ky = c->cy + ks[k].oy - kh * 0.5;
            cairo_rounded_rect(cr, kx, ky + 3.0, kw, kh, rad);
            G.cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, op * 0.34);
            G.cairo_fill(cr);

            cairo_rounded_rect(cr, kx, ky, kw, kh, rad);
            if (act)
                G.cairo_set_source_rgba(cr, c->has_accent ? c->accent_r : 0.28, c->has_accent ? c->accent_g : 0.80, c->has_accent ? c->accent_b : 1.0, op * 0.94);
            else
                G.cairo_set_source_rgba(cr, 0.10, 0.13, 0.18, op * 0.86);
            G.cairo_fill_preserve(cr);
            G.cairo_set_line_width(cr, act ? 2.8 : 2.0);
            G.cairo_set_source_rgba(cr, c->has_accent ? c->accent_r : 0.85, c->has_accent ? c->accent_g : 0.92, c->has_accent ? c->accent_b : 0.98, op * (act ? 0.98 : 0.68));
            G.cairo_stroke(cr);

            /* 3D keycap top face bevel */
            cairo_rounded_rect(cr, kx + 4.0, ky + 3.0, kw - 8.0, kh - 9.0, rad * 0.72);
            G.cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, act ? 0.18 : 0.06);
            G.cairo_fill(cr);

            draw_centered_text(cr, c->cx + ks[k].ox, c->cy + ks[k].oy - 1.5, ks[k].ch, kh * 0.54,
                               act ? 0.05 : 0.94, act ? 0.08 : 0.97, act ? 0.12 : 1.0, act ? 0.98 : op * 0.96);
        }

    } else if (c->kind == CTRL_BUTTON && c->custom_shape <= 1) {
        double R = c->rx * press_scale;
        G.cairo_new_path(cr);
        G.cairo_arc(cr, c->cx, c->cy + 2.5, R, 0, 2.0 * M_PI);
        G.cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, op * 0.30);
        G.cairo_fill(cr);

        G.cairo_new_path(cr);
        G.cairo_arc(cr, c->cx, c->cy, R, 0, 2.0 * M_PI);
        if (active_vis) {
            if (c->has_accent)
                G.cairo_set_source_rgba(cr, c->accent_r, c->accent_g, c->accent_b, op * 0.92);
            else
                G.cairo_set_source_rgba(cr, 0.94, 0.96, 0.99, op * 0.88);
        } else {
            G.cairo_set_source_rgba(cr, 0.09, 0.11, 0.14, op * 0.78);
        }
        G.cairo_fill_preserve(cr);

        G.cairo_set_line_width(cr, active_vis ? 3.2 : 2.6);
        if (c->latched)
            G.cairo_set_source_rgba(cr, 0.22, 0.86, 1.0, 0.98);
        else if (c->has_accent && !active_vis)
            G.cairo_set_source_rgba(cr, c->accent_r, c->accent_g, c->accent_b, op * 0.96);
        else
            G.cairo_set_source_rgba(cr, 0.95, 0.97, 1.0, op * (active_vis ? 0.98 : 0.72));
        G.cairo_stroke(cr);

        double tr = active_vis ? 0.06 : (c->has_accent ? c->accent_r : 0.95);
        double tg = active_vis ? 0.08 : (c->has_accent ? c->accent_g : 0.97);
        double tb = active_vis ? 0.11 : (c->has_accent ? c->accent_b : 1.00);
        double fsz = R * 0.72;
        cairo_text_extents_t ext;
        G.cairo_select_font_face(cr, "sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        G.cairo_set_font_size(cr, fsz);
        G.cairo_text_extents(cr, c->label, &ext);
        if (ext.width > R * 1.56 && ext.width > 1.0) fsz *= ((R * 1.56) / ext.width);
        draw_centered_text(cr, c->cx, c->cy, c->label, fsz, tr, tg, tb,
                           active_vis ? 0.96 : op * 0.98);

    } else if (c->kind == CTRL_QUICK_HIDE) {
        double hw = c->rx * press_scale;
        double hh = c->ry * press_scale;
        bool hidden_ui = (g_quick_hidden && !g_cfg.edit_mode);
        double local_op = hidden_ui ? 0.72 : (op * 0.84);
        cairo_rounded_rect(cr, c->cx - hw, c->cy - hh, hw * 2.0, hh * 2.0, hh);
        if (c->pressed) {
            G.cairo_set_source_rgba(cr, 0.24, 0.76, 0.98, local_op * 0.92);
        } else if (hidden_ui) {
            G.cairo_set_source_rgba(cr, 0.06, 0.10, 0.15, local_op * 0.82);
        } else {
            G.cairo_set_source_rgba(cr, 0.09, 0.11, 0.14, local_op * 0.74);
        }
        G.cairo_fill_preserve(cr);
        G.cairo_set_line_width(cr, (c->pressed || hidden_ui) ? 2.4 : 2.0);
        if (hidden_ui && !c->pressed)
            G.cairo_set_source_rgba(cr, 0.28, 0.80, 1.0, 0.88);
        else
            G.cairo_set_source_rgba(cr, 0.92, 0.95, 0.98, local_op * (c->pressed ? 0.96 : 0.68));
        G.cairo_stroke(cr);

        /* Crisp vector eye / crossed-eye icon (zero font-glyph dependency) */
        double ew = hh * 0.78;
        double eh = hh * 0.44;
        double r_eye = (ew * ew + eh * eh) / (2.0 * eh);
        double dy_c = r_eye - eh;
        double ang = asin(ew / r_eye);
        double ir = c->pressed ? 0.06 : (hidden_ui ? 0.34 : 0.93);
        double ig = c->pressed ? 0.08 : (hidden_ui ? 0.84 : 0.96);
        double ib = c->pressed ? 0.12 : (hidden_ui ? 1.00 : 0.99);
        double ia = c->pressed ? 0.96 : (hidden_ui ? 0.96 : local_op * 0.96);

        G.cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        G.cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        G.cairo_set_line_width(cr, 2.3);
        G.cairo_set_source_rgba(cr, ir, ig, ib, ia);
        G.cairo_new_path(cr);
        G.cairo_arc(cr, c->cx, c->cy + dy_c, r_eye, -M_PI * 0.5 - ang, -M_PI * 0.5 + ang);
        G.cairo_stroke(cr);
        G.cairo_new_path(cr);
        G.cairo_arc(cr, c->cx, c->cy - dy_c, r_eye, M_PI * 0.5 - ang, M_PI * 0.5 + ang);
        G.cairo_stroke(cr);

        G.cairo_new_path(cr);
        G.cairo_arc(cr, c->cx, c->cy, eh * 0.46, 0, 2.0 * M_PI);
        if (hidden_ui)
            G.cairo_fill(cr);
        else
            G.cairo_stroke(cr);

        if (!hidden_ui) {
            /* Diagonal slash = tap to hide gamepad */
            G.cairo_set_line_width(cr, 4.4);
            G.cairo_set_source_rgba(cr, 0.08, 0.10, 0.13, local_op * 0.85);
            G.cairo_new_path(cr);
            G.cairo_move_to(cr, c->cx - ew * 0.78, c->cy + eh * 0.95);
            G.cairo_line_to(cr, c->cx + ew * 0.78, c->cy - eh * 0.95);
            G.cairo_stroke(cr);

            G.cairo_set_line_width(cr, 2.4);
            G.cairo_set_source_rgba(cr, ir, ig, ib, ia);
            G.cairo_new_path(cr);
            G.cairo_move_to(cr, c->cx - ew * 0.78, c->cy + eh * 0.95);
            G.cairo_line_to(cr, c->cx + ew * 0.78, c->cy - eh * 0.95);
            G.cairo_stroke(cr);
        }

    } else {
        double hw = c->rx * press_scale;
        double hh = c->ry * press_scale;
        double local_op = (c->kind == CTRL_STEAM_GUIDE || c->kind == CTRL_STEAM_QAM ||
                           c->kind == CTRL_MODE_TOGGLE) ? op * 0.82 : op;
        int eff_shape = c->custom_shape;
        if (eff_shape == 0) {
            eff_shape = (c->kind == CTRL_KBD_KEY) ? 4 :
                        (c->kind == CTRL_KEY_RECT) ? 2 : 3;
        }

        if (eff_shape == 1) {
            /* Template 1: Circle */
            double R = (hw < hh ? hw : hh);
            G.cairo_new_path(cr);
            G.cairo_arc(cr, c->cx, c->cy, R, 0, 2.0 * M_PI);
        } else if (eff_shape == 5) {
            /* Template 5: Diamond / Action Crystal */
            G.cairo_new_path(cr);
            G.cairo_move_to(cr, c->cx, c->cy - hh);
            G.cairo_line_to(cr, c->cx + hw, c->cy);
            G.cairo_line_to(cr, c->cx, c->cy + hh);
            G.cairo_line_to(cr, c->cx - hw, c->cy);
            G.cairo_close_path(cr);
        } else if (eff_shape == 4) {
            /* Template 4: 3D Mechanical Keycap */
            double rad = (hw < hh ? hw : hh) * 0.28;
            cairo_rounded_rect(cr, c->cx - hw, c->cy - hh + 4.0, hw * 2.0, hh * 2.0, rad);
            G.cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, local_op * 0.36);
            G.cairo_fill(cr);
            cairo_rounded_rect(cr, c->cx - hw, c->cy - hh, hw * 2.0, hh * 2.0, rad);
        } else {
            /* Template 2: Rounded Rect | Template 3: Pill */
            if (eff_shape == 3 && c->custom_shape == 3 && hw < hh * 1.25) {
                hh = hw * 0.62;
            }
            double rad = (eff_shape == 2) ? ((hw < hh ? hw : hh) * 0.34) : hh;
            cairo_rounded_rect(cr, c->cx - hw, c->cy - hh, hw * 2.0, hh * 2.0, rad);
        }

        if (active_vis) {
            if (c->has_accent)
                G.cairo_set_source_rgba(cr, c->accent_r, c->accent_g, c->accent_b, local_op * 0.90);
            else
                G.cairo_set_source_rgba(cr, 0.94, 0.96, 0.99, local_op * 0.88);
        } else {
            G.cairo_set_source_rgba(cr, eff_shape == 4 ? 0.11 : 0.09, eff_shape == 4 ? 0.14 : 0.11, eff_shape == 4 ? 0.19 : 0.14, local_op * (eff_shape == 4 ? 0.86 : 0.74));
        }
        G.cairo_fill_preserve(cr);
        G.cairo_set_line_width(cr, active_vis ? 2.8 : 2.1);
        if (c->latched)
            G.cairo_set_source_rgba(cr, 0.22, 0.86, 1.0, 0.98);
        else if (c->has_accent && !active_vis)
            G.cairo_set_source_rgba(cr, c->accent_r, c->accent_g, c->accent_b, local_op * 0.94);
        else
            G.cairo_set_source_rgba(cr, 0.92, 0.95, 0.98, local_op * (active_vis ? 0.96 : 0.68));
        G.cairo_stroke(cr);

        if (eff_shape == 4) {
            /* Keycap inner top highlight face */
            double pad_x = hw * 0.12;
            double pad_t = hh * 0.10;
            double pad_b = hh * 0.22;
            double r2 = (hw < hh ? hw : hh) * 0.18;
            if (hw - pad_x > 6.0 && hh - pad_b > 4.0) {
                cairo_rounded_rect(cr, c->cx - hw + pad_x, c->cy - hh + pad_t,
                                   (hw - pad_x) * 2.0, (hh * 2.0) - pad_t - pad_b, r2);
                G.cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, active_vis ? 0.18 : 0.065);
                G.cairo_fill(cr);
            }
        }

        double fsz = (eff_shape == 5 ? hh * 0.52 : hh * 0.80);
        cairo_text_extents_t ext;
        G.cairo_select_font_face(cr, "sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
        G.cairo_set_font_size(cr, fsz);
        G.cairo_text_extents(cr, c->label, &ext);
        double max_tw = (eff_shape == 5 ? hw * 1.15 : hw * 1.62);
        if (ext.width > max_tw && ext.width > 1.0) fsz *= (max_tw / ext.width);
        double ty = (eff_shape == 4) ? (c->cy - hh * 0.06) : c->cy;
        draw_centered_text(cr, c->cx, ty, c->label, fsz,
                           active_vis ? 0.07 : (c->has_accent ? c->accent_r : 0.94),
                           active_vis ? 0.09 : (c->has_accent ? c->accent_g : 0.96),
                           active_vis ? 0.12 : (c->has_accent ? c->accent_b : 0.99),
                           active_vis ? 0.96 : local_op * 0.96);
    }
}

/* =========================================================================
 * Steam Link Android-Style Full-Custom Visual Layout Editor
 * (Control Tray with drag-out placement, direct corner & 2-finger pinch
 *  resize, drag-to-trash, RGBA + Opacity / Shape / Toggle-Latch Inspector,
 *  and Copy/Paste/Preset/Clear-Blank layout menu — bilingual RU / EN)
 * ========================================================================= */
#define EDIT_BTN_COUNT 6
#define EDIT_TRAY_ITEMS 27
#define EDIT_TPL_ITEMS 7
#define EDIT_SHAPE_TPLS 5
#define EDIT_MENU_ITEMS 9

typedef struct {
    double x, y, w, h;
} EditRect;

typedef struct {
    ControlKind kind;
    const char *label;
    int keycode;
    double def_rx, def_ry;
    bool acc;
    double r, g, b;
    int row, col; /* Visual Steam Link controller tray grid (3 rows x 9 cols) */
} TrayDef;

static const TrayDef kTrayItems[EDIT_TRAY_ITEMS] = {
    /* Row 0: Triggers, Shoulders & System (9 items — base scale=1.0 radii, multiplied by g_cfg.scale on spawn) */
    { CTRL_TRIGGER_L,   "LT",    0,          102, 54,  true,  0.36, 0.72, 0.98, 0, 0 },
    { CTRL_PILL,        "LB",    BTN_TL,     92,  46,  false, 0.0,  0.0,  0.0,  0, 1 },
    { CTRL_PILL,        "VIEW",  BTN_SELECT, 78,  38,  false, 0.0,  0.0,  0.0,  0, 2 },
    { CTRL_STEAM_GUIDE, "STEAM", BTN_MODE,   88,  32,  false, 0.0,  0.0,  0.0,  0, 3 },
    { CTRL_STEAM_QAM,   "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2", 0, 68, 32, false, 0, 0, 0, 0, 4 },
    { CTRL_QUICK_HIDE,  "HIDE",  0,          58,  32,  true,  0.28, 0.80, 1.00, 0, 5 },
    { CTRL_PILL,        "MENU",  BTN_START,  78,  38,  false, 0.0,  0.0,  0.0,  0, 6 },
    { CTRL_PILL,        "RB",    BTN_TR,     92,  46,  false, 0.0,  0.0,  0.0,  0, 7 },
    { CTRL_TRIGGER_R,   "RT",    0,          102, 54,  true,  0.97, 0.36, 0.36, 0, 8 },

    /* Row 1: Sticks, D-Pad & Face Buttons (9 items) */
    { CTRL_STICK_L,     "L",     0,          148, 148, false, 0.0,  0.0,  0.0,  1, 0 },
    { CTRL_BUTTON,      "L3",    BTN_THUMBL, 52,  52,  false, 0.0,  0.0,  0.0,  1, 1 },
    { CTRL_DPAD,        "DPAD",  0,          124, 124, false, 0.0,  0.0,  0.0,  1, 2 },
    { CTRL_BUTTON,      "A",     BTN_SOUTH,  64,  64,  true,  0.20, 0.83, 0.60, 1, 3 },
    { CTRL_BUTTON,      "B",     BTN_EAST,   64,  64,  true,  0.97, 0.44, 0.44, 1, 4 },
    { CTRL_BUTTON,      "X",     BTN_WEST,   64,  64,  true,  0.38, 0.65, 0.98, 1, 5 },
    { CTRL_BUTTON,      "Y",     BTN_NORTH,  64,  64,  true,  0.98, 0.75, 0.14, 1, 6 },
    { CTRL_BUTTON,      "R3",    BTN_THUMBR, 52,  52,  false, 0.0,  0.0,  0.0,  1, 7 },
    { CTRL_STICK_R,     "R",     0,          134, 134, false, 0.0,  0.0,  0.0,  1, 8 },

    /* Row 2: Steam Deck Touchpads, Aim Zone, Racing Pedals/Steer & Mouse (9 items) */
    { CTRL_TRACKPAD_L,  "PAD L", 0,          134, 134, true,  0.36, 0.72, 0.96, 2, 0 },
    { CTRL_TRACKPAD_R,  "PAD R", 0,          134, 134, true,  0.36, 0.72, 0.96, 2, 1 },
    { CTRL_AIM_ZONE,    "AIM",   0,          320, 250, true,  0.24, 0.76, 0.98, 2, 2 },
    { CTRL_PEDAL_GAS,   "GAS",   0,          100, 168, true,  0.36, 0.78, 0.50, 2, 3 },
    { CTRL_PEDAL_BRAKE, "BRAKE", 0,          96,  140, true,  0.91, 0.27, 0.36, 2, 4 },
    { CTRL_STEER_L,     "STEER L", 0,        135, 122, true,  0.48, 0.78, 0.90, 2, 5 },
    { CTRL_STEER_R,     "STEER R", 0,        135, 122, true,  0.48, 0.78, 0.90, 2, 6 },
    { CTRL_MOUSE_BTN,   "LMB",   BTN_LEFT,   84,  44,  true,  0.97, 0.55, 0.20, 2, 7 },
    { CTRL_MOUSE_BTN,   "RMB",   BTN_RIGHT,  84,  44,  true,  0.36, 0.72, 0.98, 2, 8 },
};

static const TrayDef kKbdTrayItems[EDIT_TRAY_ITEMS] = {
    /* Row 0: Core Movement & Modifiers */
    { CTRL_WASD_PAD,    "WASD",  0,             126, 126, true,  0.36, 0.72, 0.98, 0, 0 },
    { CTRL_KBD_KEY,     "W",     KEY_W,         54,  50,  true,  0.36, 0.72, 0.98, 0, 1 },
    { CTRL_KBD_KEY,     "A",     KEY_A,         54,  50,  true,  0.36, 0.72, 0.98, 0, 2 },
    { CTRL_KBD_KEY,     "S",     KEY_S,         54,  50,  true,  0.36, 0.72, 0.98, 0, 3 },
    { CTRL_KBD_KEY,     "D",     KEY_D,         54,  50,  true,  0.36, 0.72, 0.98, 0, 4 },
    { CTRL_KBD_KEY,     "SPACE", KEY_SPACE,     106, 44,  true,  0.20, 0.83, 0.60, 0, 5 },
    { CTRL_KBD_KEY,     "SHIFT", KEY_LEFTSHIFT, 82,  44,  false, 0.0,  0.0,  0.0,  0, 6 },
    { CTRL_KBD_KEY,     "CTRL",  KEY_LEFTCTRL,  76,  44,  false, 0.0,  0.0,  0.0,  0, 7 },
    { CTRL_KBD_KEY,     "ALT",   KEY_LEFTALT,   68,  44,  false, 0.0,  0.0,  0.0,  0, 8 },

    /* Row 1: Action Keys & System */
    { CTRL_KBD_KEY,     "ESC",   KEY_ESC,       68,  42,  true,  0.97, 0.40, 0.40, 1, 0 },
    { CTRL_KBD_KEY,     "TAB",   KEY_TAB,       68,  42,  false, 0.0,  0.0,  0.0,  1, 1 },
    { CTRL_KBD_KEY,     "ENTER", KEY_ENTER,     82,  42,  true,  0.20, 0.83, 0.60, 1, 2 },
    { CTRL_KBD_KEY,     "E",     KEY_E,         54,  50,  true,  0.20, 0.83, 0.60, 1, 3 },
    { CTRL_KBD_KEY,     "F",     KEY_F,         54,  50,  true,  0.98, 0.75, 0.14, 1, 4 },
    { CTRL_KBD_KEY,     "R",     KEY_R,         54,  50,  true,  0.98, 0.75, 0.14, 1, 5 },
    { CTRL_KBD_KEY,     "Q",     KEY_Q,         54,  50,  false, 0.0,  0.0,  0.0,  1, 6 },
    { CTRL_KBD_KEY,     "G",     KEY_G,         54,  50,  false, 0.0,  0.0,  0.0,  1, 7 },
    { CTRL_KBD_KEY,     "C",     KEY_C,         54,  50,  false, 0.0,  0.0,  0.0,  1, 8 },

    /* Row 2: Hotbar, RPG & Mouse */
    { CTRL_KBD_KEY,     "1",     KEY_1,         50,  48,  false, 0.0,  0.0,  0.0,  2, 0 },
    { CTRL_KBD_KEY,     "2",     KEY_2,         50,  48,  false, 0.0,  0.0,  0.0,  2, 1 },
    { CTRL_KBD_KEY,     "3",     KEY_3,         50,  48,  false, 0.0,  0.0,  0.0,  2, 2 },
    { CTRL_KBD_KEY,     "4",     KEY_4,         50,  48,  false, 0.0,  0.0,  0.0,  2, 3 },
    { CTRL_KBD_KEY,     "I",     KEY_I,         52,  48,  true,  0.98, 0.75, 0.14, 2, 4 },
    { CTRL_KBD_KEY,     "M",     KEY_M,         52,  48,  true,  0.36, 0.72, 0.98, 2, 5 },
    { CTRL_KBD_KEY,     "F5",    KEY_F5,        62,  44,  true,  0.20, 0.83, 0.60, 2, 6 },
    { CTRL_MOUSE_BTN,   "LMB",   BTN_LEFT,      84,  46,  true,  0.97, 0.44, 0.36, 2, 7 },
    { CTRL_MOUSE_BTN,   "RMB",   BTN_RIGHT,     84,  46,  true,  0.36, 0.72, 0.98, 2, 8 },
};

static const TrayDef *active_tray_defs(void) {
    return (g_edit_tray_tab == 1) ? kKbdTrayItems : kTrayItems;
}

typedef struct {
    int shape;
    ControlKind kind;
    const char *label;
    int keycode;
    double def_rx, def_ry;
    double r, g, b;
    const char *name_ru;
    const char *name_en;
} ShapeTplDef;

static const ShapeTplDef kShapeTemplates[EDIT_SHAPE_TPLS] = {
    { 1, CTRL_BUTTON,   "A",    BTN_SOUTH, 64, 64, 0.20, 0.83, 0.60, "\xD0\x9A\xD1\x80\xD1\x83\xD0\xB3",                                 "Circle" },
    { 2, CTRL_KEY_RECT, "BTN",  BTN_WEST,  76, 50, 0.38, 0.65, 0.98, "\xD0\x9F\xD1\x80\xD1\x8F\xD0\xBC\xD0\xBE\xD1\x83\xD0\xB3.",         "Rounded Rect" },
    { 3, CTRL_PILL,     "PILL", BTN_TR,    96, 42, 0.98, 0.75, 0.14, "\xD0\x9A\xD0\xB0\xD0\xBF\xD1\x81\xD1\x83\xD0\xBB\xD0\xB0",         "Pill" },
    { 4, CTRL_KBD_KEY,  "E",    KEY_E,     58, 54, 0.36, 0.72, 0.98, "\xD0\x9A\xD0\xBB\xD0\xB0\xD0\xB2\xD0\xB8\xD1\x88\xD0\xB0 3D",      "3D Keycap" },
    { 5, CTRL_BUTTON,   "ACT",  BTN_NORTH, 68, 68, 0.97, 0.44, 0.44, "\xD0\xA0\xD0\xBE\xD0\xBC\xD0\xB1",                                 "Diamond" },
};

static const double kEditSwatches[8][4] = {
    {0, 0.0,  0.0,  0.0 }, /* Default Glass */
    {1, 0.20, 0.83, 0.60}, /* Emerald */
    {1, 0.97, 0.40, 0.40}, /* Coral */
    {1, 0.36, 0.72, 0.98}, /* Sky */
    {1, 0.98, 0.75, 0.14}, /* Amber */
    {1, 1.00, 0.55, 0.12}, /* Orange */
    {1, 0.76, 0.48, 0.98}, /* Violet */
    {1, 0.95, 0.97, 1.00}, /* White */
};

static bool edit_in_rect(double x, double y, const EditRect *r, double pad) {
    return (x >= r->x - pad && x <= r->x + r->w + pad &&
            y >= r->y - pad && y <= r->y + r->h + pad);
}

static void compute_editor_bar(EditRect btns[EDIT_BTN_COUNT], bool *at_top) {
    double W = (double)g_win_w;
    double H = (double)g_scr_h;
    bool top = false;
    if (g_edit_sel >= 0 && g_edit_sel < g_nctrls && g_ctrls[g_edit_sel].cy > H * 0.66) {
        top = true;
    }
    if (at_top) *at_top = top;

    double bar_h = 72.0;
    double gap = 14.0;
    double widths[EDIT_BTN_COUNT] = {200.0, 210.0, 165.0, 96.0, 175.0, 200.0};
    double total_w = (EDIT_BTN_COUNT - 1) * gap;
    for (int i = 0; i < EDIT_BTN_COUNT; i++) total_w += widths[i];
    double x0 = (W - total_w) * 0.5;
    double y0 = top ? 26.0 : (H - bar_h - 26.0);
    double cx = x0;
    for (int i = 0; i < EDIT_BTN_COUNT; i++) {
        btns[i].x = cx; btns[i].y = y0; btns[i].w = widths[i]; btns[i].h = bar_h;
        cx += widths[i] + gap;
    }
}

static EditRect compute_trash_rect(bool bar_at_top) {
    double W = (double)g_win_w;
    double H = (double)g_scr_h;
    EditRect r;
    r.w = 340.0; r.h = 74.0;
    r.x = (W - r.w) * 0.5;
    r.y = bar_at_top ? (H - r.h - 26.0) : 24.0;
    return r;
}

static void compute_tray_geometry(EditRect *panel, EditRect *close_btn, EditRect tabs[3], EditRect cells[EDIT_TRAY_ITEMS]) {
    double W = (double)g_win_w;
    double H = (double)g_scr_h;
    panel->w = W * 0.88;
    panel->h = H * 0.82;
    panel->x = (W - panel->w) * 0.5;
    panel->y = (H - panel->h) * 0.5;

    close_btn->w = 64.0; close_btn->h = 54.0;
    close_btn->x = panel->x + panel->w - close_btn->w - 24.0;
    close_btn->y = panel->y + 18.0;

    double tw = 240.0, th = 50.0, tgap = 12.0;
    double tx0 = panel->x + 34.0;
    double ty0 = panel->y + 20.0;
    for (int t = 0; t < 3; t++) {
        tabs[t] = (EditRect){ tx0 + t * (tw + tgap), ty0, tw, th };
    }

    double pad_x = 34.0, top_y = panel->y + 102.0, bot_pad = 32.0;
    double grid_w = panel->w - pad_x * 2.0;
    double grid_h = panel->h - (top_y - panel->y) - bot_pad;
    if (g_edit_tray_tab == 2) {
        /* Top: 7 Layout Template cards (4 on row 0, 3 on row 1) + Bottom: 5 Button Shape Templates (cells[7..11]) */
        double gap_x = 20.0, gap_y = 18.0;
        double cw = (grid_w - 3.0 * gap_x) / 4.0;
        double ch = 228.0;
        double top_l = top_y + 34.0;
        for (int i = 0; i < EDIT_TRAY_ITEMS; i++) cells[i] = (EditRect){0,0,0,0};
        for (int i = 0; i < EDIT_TPL_ITEMS; i++) {
            int row = i / 4, col = i % 4;
            double rx0 = panel->x + pad_x + (row == 1 ? (cw + gap_x) * 0.5 : 0.0);
            cells[i] = (EditRect){ rx0 + col * (cw + gap_x), top_l + row * (ch + gap_y), cw, ch };
        }
        double sh_y = top_l + 2.0 * (ch + gap_y) + 52.0;
        double sh_h = (panel->y + panel->h - bot_pad) - sh_y;
        if (sh_h < 180.0) sh_h = 180.0;
        double sw = (grid_w - 4.0 * gap_x) / 5.0;
        for (int s = 0; s < EDIT_SHAPE_TPLS; s++) {
            cells[EDIT_TPL_ITEMS + s] = (EditRect){ panel->x + pad_x + s * (sw + gap_x), sh_y, sw, sh_h };
        }
        return;
    }

    double gap_x = 16.0, gap_y = 20.0;
    double cell_w = (grid_w - 8.0 * gap_x) / 9.0;
    double cell_h = (grid_h - 2.0 * gap_y) / 3.0;
    const TrayDef *defs = active_tray_defs();
    for (int i = 0; i < EDIT_TRAY_ITEMS; i++) {
        cells[i].x = panel->x + pad_x + defs[i].col * (cell_w + gap_x);
        cells[i].y = top_y + defs[i].row * (cell_h + gap_y);
        cells[i].w = cell_w;
        cells[i].h = cell_h;
    }
}

typedef struct {
    EditRect panel, close_btn, done_btn;
    EditRect rename_btn, bind_prev, bind_next, shape_btn, toggle_btn, del_btn, reset_btn;
    EditRect sliders[5]; /* 0=R 1=G 2=B 3=A 4=SIZE */
    EditRect swatches[8];
    double preview_cx, preview_cy;
} InspGeom;

static void compute_inspector_geometry(InspGeom *ig) {
    double W = (double)g_win_w;
    double H = (double)g_scr_h;
    ig->panel.w = W * 0.76;
    ig->panel.h = H * 0.80;
    ig->panel.x = (W - ig->panel.w) * 0.5;
    ig->panel.y = (H - ig->panel.h) * 0.5;

    ig->close_btn = (EditRect){ ig->panel.x + ig->panel.w - 84.0, ig->panel.y + 18.0, 62.0, 52.0 };
    ig->done_btn  = (EditRect){ ig->panel.x + ig->panel.w - 246.0, ig->panel.y + ig->panel.h - 82.0, 216.0, 60.0 };
    ig->del_btn   = (EditRect){ ig->panel.x + 30.0, ig->panel.y + ig->panel.h - 82.0, 190.0, 60.0 };
    ig->reset_btn = (EditRect){ ig->panel.x + 236.0, ig->panel.y + ig->panel.h - 82.0, 210.0, 60.0 };

    double lx = ig->panel.x + 36.0;
    double lw = ig->panel.w * 0.44;
    double top = ig->panel.y + 94.0;

    ig->preview_cx = lx + lw * 0.5;
    ig->preview_cy = top + 115.0;

    double ry = top + 242.0;
    ig->rename_btn = (EditRect){ lx, ry, lw, 58.0 };

    ry += 72.0;
    ig->bind_prev = (EditRect){ lx, ry, 74.0, 58.0 };
    ig->bind_next = (EditRect){ lx + lw - 74.0, ry, 74.0, 58.0 };

    ry += 72.0;
    ig->shape_btn  = (EditRect){ lx, ry, (lw - 14.0) * 0.5, 58.0 };
    ig->toggle_btn = (EditRect){ lx + (lw + 14.0) * 0.5, ry, (lw - 14.0) * 0.5, 58.0 };

    ry += 102.0;
    ig->sliders[4] = (EditRect){ lx, ry, lw, 52.0 }; /* SIZE */

    /* Right column: 8 color swatches + 4 RGBA sliders */
    double rx0 = lx + lw + 46.0;
    double rw = (ig->panel.x + ig->panel.w - 36.0) - rx0;
    double sw_gap = 12.0;
    double sw_w = (rw - 3.0 * sw_gap) / 4.0;
    double sw_h = 56.0;
    for (int i = 0; i < 8; i++) {
        int r = i / 4, col = i % 4;
        ig->swatches[i] = (EditRect){ rx0 + col * (sw_w + sw_gap), top + 20.0 + r * (sw_h + 12.0), sw_w, sw_h };
    }
    double sy0 = top + 190.0;
    for (int s = 0; s < 4; s++) {
        ig->sliders[s] = (EditRect){ rx0 + 52.0, sy0 + s * 96.0, rw - 52.0, 52.0 };
    }
}

/* Built-in Bilingual On-Screen Keyboard for Custom Button Renaming (Steam Link style) */
static const char *kOskRowsEn[4][12] = {
    { "1","2","3","4","5","6","7","8","9","0","-","+" },
    { "Q","W","E","R","T","Y","U","I","O","P","[","]" },
    { "A","S","D","F","G","H","J","K","L","/","!","?" },
    { "Z","X","C","V","B","N","M",".","_","*","#","@" }
};
static const char *kOskRowsRu[4][12] = {
    { "1","2","3","4","5","6","7","8","9","0","-","+" },
    { "\xD0\x99","\xD0\xA6","\xD0\xA3","\xD0\x9A","\xD0\x95","\xD0\x9D","\xD0\x93","\xD0\xA8","\xD0\xA9","\xD0\x97","\xD0\xA5","\xD0\xAA" },
    { "\xD0\xA4","\xD0\xAB","\xD0\x92","\xD0\x90","\xD0\x9F","\xD0\xA0","\xD0\x9E","\xD0\x9B","\xD0\x94","\xD0\x96","\xD0\xAD","\xD0\x81" },
    { "\xD0\xAF","\xD0\xA7","\xD0\xA1","\xD0\x9C","\xD0\x98","\xD0\xA2","\xD0\xAC","\xD0\x91","\xD0\xAE",".","!","?" }
};

static void compute_rename_osk(EditRect *panel, EditRect keys[4][12], EditRect act[5]) {
    double W = (double)g_win_w, H = (double)g_scr_h;
    panel->w = W * 0.80;
    panel->h = 668.0;
    panel->x = (W - panel->w) * 0.5;
    panel->y = (H - panel->h) * 0.5;
    double pad = 28.0, gap = 10.0;
    double gw = panel->w - pad * 2.0;
    double kw = (gw - 11.0 * gap) / 12.0;
    double kh = 82.0;
    double y0 = panel->y + 186.0;
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 12; c++) {
            keys[r][c] = (EditRect){ panel->x + pad + c * (kw + gap), y0 + r * (kh + gap), kw, kh };
        }
    }
    double ay = y0 + 4.0 * (kh + gap) + 8.0;
    double ah = 74.0;
    double aw[5] = { gw * 0.14, gw * 0.30, gw * 0.16, gw * 0.16, gw * 0.20 };
    double ax = panel->x + pad;
    double agap = (gw - (aw[0] + aw[1] + aw[2] + aw[3] + aw[4])) / 4.0;
    for (int i = 0; i < 5; i++) {
        act[i] = (EditRect){ ax, ay, aw[i], ah };
        ax += aw[i] + agap;
    }
}

static void osk_append_utf8(char *buf, size_t cap, const char *ch) {
    size_t cur = strlen(buf);
    size_t add = strlen(ch);
    if (cur + add < cap - 1) {
        memcpy(buf + cur, ch, add);
        buf[cur + add] = '\0';
    }
}

static void osk_backspace_utf8(char *buf) {
    size_t n = strlen(buf);
    while (n > 0) {
        n--;
        unsigned char b = (unsigned char)buf[n];
        buf[n] = '\0';
        if ((b & 0xC0) != 0x80) break; /* stop after removing leading UTF-8 byte */
    }
}

static void compute_menu_geometry(bool bar_at_top, const EditRect *menu_btn, EditRect *box, EditRect items[EDIT_MENU_ITEMS]) {
    double iw = 410.0, ih = 58.0, gap = 7.0, pad = 14.0;
    box->w = iw + pad * 2.0;
    box->h = EDIT_MENU_ITEMS * ih + (EDIT_MENU_ITEMS - 1) * gap + pad * 2.0;
    box->x = menu_btn->x + menu_btn->w * 0.5 - box->w * 0.5;
    if (box->x < 24.0) box->x = 24.0;
    if (box->x + box->w > g_win_w - 24.0) box->x = g_win_w - 24.0 - box->w;
    box->y = bar_at_top ? (menu_btn->y + menu_btn->h + 14.0) : (menu_btn->y - box->h - 14.0);
    for (int i = 0; i < EDIT_MENU_ITEMS; i++) {
        items[i] = (EditRect){ box->x + pad, box->y + pad + i * (ih + gap), iw, ih };
    }
}

static void draw_editor_slider(cairo_t *cr, const EditRect *r, double val, double cr_c, double cg_c, double cb_c, const char *tag, const char *val_txt) {
    double cy = r->y + r->h * 0.5;
    double track_h = 16.0;
    if (tag && tag[0]) {
        draw_centered_text(cr, r->x - 28.0, cy, tag, 22.0, 0.90, 0.95, 1.0, 0.94);
    }
    cairo_rounded_rect(cr, r->x, cy - track_h * 0.5, r->w, track_h, track_h * 0.5);
    G.cairo_set_source_rgba(cr, 0.16, 0.20, 0.26, 0.92);
    G.cairo_fill(cr);

    double fill_w = r->w * val;
    if (fill_w < track_h) fill_w = track_h;
    cairo_rounded_rect(cr, r->x, cy - track_h * 0.5, fill_w, track_h, track_h * 0.5);
    G.cairo_set_source_rgba(cr, cr_c, cg_c, cb_c, 0.94);
    G.cairo_fill(cr);

    double kx = r->x + r->w * val;
    G.cairo_new_path(cr);
    G.cairo_arc(cr, kx, cy, 20.0, 0, 2.0 * M_PI);
    G.cairo_set_source_rgba(cr, 0.96, 0.98, 1.0, 0.98);
    G.cairo_fill_preserve(cr);
    G.cairo_set_line_width(cr, 2.8);
    G.cairo_set_source_rgba(cr, cr_c, cg_c, cb_c, 0.95);
    G.cairo_stroke(cr);

    if (val_txt && val_txt[0]) {
        draw_centered_text(cr, r->x + r->w * 0.5, r->y - 12.0, val_txt, 17.0, 0.78, 0.86, 0.94, 0.92);
    }
}

static void ensure_edit_bg_surf(void) {
    if (g_edit_bg_surf) return;
    if (g_win_w <= 0 || g_scr_h <= 0) return;
    g_edit_bg_surf = G.cairo_image_surface_create(CAIRO_FORMAT_ARGB32, g_win_w, g_scr_h);
    if (!g_edit_bg_surf) return;
    cairo_t *cr = G.cairo_create(g_edit_bg_surf);
    double W = (double)g_win_w, H = (double)g_scr_h;
    G.cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    G.cairo_set_source_rgba(cr, 0.03, 0.05, 0.08, 0.36);
    G.cairo_rectangle(cr, 0, 0, W, H);
    G.cairo_fill(cr);

    G.cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    G.cairo_set_line_width(cr, 1.0);
    G.cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.075);
    for (int i = 1; i < 20; i++) {
        double gx = W * (i / 20.0);
        G.cairo_move_to(cr, gx, 0); G.cairo_line_to(cr, gx, H);
    }
    for (int j = 1; j < 20; j++) {
        double gy = H * (j / 20.0);
        G.cairo_move_to(cr, 0, gy); G.cairo_line_to(cr, W, gy);
    }
    G.cairo_stroke(cr);

    G.cairo_set_line_width(cr, 1.6);
    G.cairo_set_source_rgba(cr, 0.24, 0.78, 1.0, 0.22);
    G.cairo_move_to(cr, W * 0.5, 0); G.cairo_line_to(cr, W * 0.5, H);
    G.cairo_move_to(cr, 0, H * 0.5); G.cairo_line_to(cr, W, H * 0.5);
    G.cairo_stroke(cr);
    G.cairo_destroy(cr);
}

static void editor_sel_bbox(const Control *c, double *x, double *y, double *w, double *h) {
    double pad = 64.0;
    double x0 = floor(c->cx - c->rx - pad);
    double y0 = floor(c->cy - c->ry - pad);
    double x1 = ceil(c->cx + c->rx + pad);
    double y1 = ceil(c->cy + c->ry + pad);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > g_win_w) x1 = g_win_w;
    if (y1 > g_scr_h) y1 = g_scr_h;
    *x = x0; *y = y0; *w = x1 - x0; *h = y1 - y0;
}

static void draw_editor_selection(cairo_t *cr) {
    if (g_edit_sel < 0 || g_edit_sel >= g_nctrls) return;
    const Control *c = &g_ctrls[g_edit_sel];
    double W = (double)g_win_w, H = (double)g_scr_h;
    double x = c->cx - c->rx - 10.0;
    double y = c->cy - c->ry - 10.0;
    double w = (c->rx + 10.0) * 2.0;
    double h = (c->ry + 10.0) * 2.0;

    /* Crisp local magnetic-snap ticks (stay strictly inside fast dirty rect -> zero trails!) */
    if (g_edit_drag_slot >= 0 && g_edit_resize_corner < 0) {
        bool align_x = (fabs(c->cx - W * 0.5) < 7.0);
        bool align_y = (fabs(c->cy - H * 0.5) < 7.0);
        for (int j = 0; j < g_nctrls; j++) {
            if (j == g_edit_sel) continue;
            if (fabs(g_ctrls[j].cx - c->cx) < 7.0) align_x = true;
            if (fabs(g_ctrls[j].cy - c->cy) < 7.0) align_y = true;
        }
        if (align_x || align_y) {
            G.cairo_set_line_width(cr, 2.4);
            G.cairo_set_source_rgba(cr, 0.22, 0.94, 1.0, 0.90);
            if (align_x) {
                G.cairo_move_to(cr, c->cx, y - 34.0); G.cairo_line_to(cr, c->cx, y - 4.0);
                G.cairo_move_to(cr, c->cx, y + h + 4.0); G.cairo_line_to(cr, c->cx, y + h + 34.0);
            }
            if (align_y) {
                G.cairo_move_to(cr, x - 34.0, c->cy); G.cairo_line_to(cr, x - 4.0, c->cy);
                G.cairo_move_to(cr, x + w + 4.0, c->cy); G.cairo_line_to(cr, x + w + 34.0, c->cy);
            }
            G.cairo_stroke(cr);
        }
    }

    cairo_rounded_rect(cr, x, y, w, h, 16.0);
    G.cairo_set_source_rgba(cr, 0.20, 0.80, 1.0, g_edit_trash_hover ? 0.08 : 0.14);
    G.cairo_fill_preserve(cr);
    G.cairo_set_line_width(cr, 3.2);
    if (g_edit_trash_hover)
        G.cairo_set_source_rgba(cr, 0.97, 0.32, 0.36, 0.98);
    else
        G.cairo_set_source_rgba(cr, 0.22, 0.84, 1.0, 0.96);
    G.cairo_stroke(cr);

    /* 4 large drag-to-resize corner handles */
    double corners[4][2] = {{x, y}, {x + w, y}, {x, y + h}, {x + w, y + h}};
    for (int k = 0; k < 4; k++) {
        bool active_c = (g_edit_resize_corner == k);
        G.cairo_new_path(cr);
        G.cairo_arc(cr, corners[k][0], corners[k][1], active_c ? 16.0 : 12.0, 0, 2.0 * M_PI);
        G.cairo_set_source_rgba(cr, active_c ? 0.22 : 0.96, active_c ? 0.86 : 0.98, 1.0, 0.98);
        G.cairo_fill_preserve(cr);
        G.cairo_set_line_width(cr, 2.4);
        G.cairo_set_source_rgba(cr, 0.08, 0.14, 0.22, 0.95);
        G.cairo_stroke(cr);
    }
}

static void draw_editor_chrome(cairo_t *cr, const EditRect btns[EDIT_BTN_COUNT], bool at_top) {
    double W = (double)g_win_w;
    double H = (double)g_scr_h;

    /* Steam Link Drag-to-Trash drop target when actively dragging a control */
    if (g_edit_sub == EDIT_SUB_CANVAS && g_edit_drag_slot >= 0 && g_edit_resize_corner < 0 && g_nctrls > 1) {
        EditRect tr = compute_trash_rect(at_top);
        cairo_rounded_rect(cr, tr.x, tr.y, tr.w, tr.h, 20.0);
        G.cairo_set_source_rgba(cr, g_edit_trash_hover ? 0.90 : 0.56, 0.16, 0.20, g_edit_trash_hover ? 0.96 : 0.82);
        G.cairo_fill_preserve(cr);
        G.cairo_set_line_width(cr, g_edit_trash_hover ? 3.2 : 2.0);
        G.cairo_set_source_rgba(cr, 1.0, 0.72, 0.74, 0.96);
        G.cairo_stroke(cr);
        const char *tlbl = g_cfg.lang_ru
            ? (g_edit_trash_hover ? "\xD0\x9E\xD0\xA2\xD0\x9F\xD0\xA3\xD0\xA1\xD0\xA2\xD0\x98\xD0\xA2\xD0\x95 \xD0\x94\xD0\x9B\xD0\xAF \xD0\xA3\xD0\x94\xD0\x90\xD0\x9B\xD0\x95\xD0\x9D\xD0\x98\xD0\xAF" : "\xD0\x9F\xD0\x95\xD0\xA0\xD0\x95\xD0\xA2\xD0\x90\xD0\xA9\xD0\x98\xD0\xA2\xD0\x95 \xD0\xA1\xD0\xAE\xD0\x94\xD0\x90 (\xD0\xA3\xD0\x94\xD0\x90\xD0\x9B\xD0\x98\xD0\xA2\xD0\xAC)")
            : (g_edit_trash_hover ? "RELEASE TO REMOVE" : "DROP HERE TO REMOVE");
        draw_centered_text(cr, tr.x + tr.w * 0.5, tr.y + tr.h * 0.5, tlbl, 20.0, 1.0, 0.96, 0.96, 0.98);
    } else if (g_edit_sub == EDIT_SUB_CANVAS) {
        /* Status / hint pill at opposite vertical edge */
        char info[160];
        if (g_edit_sel >= 0 && g_edit_sel < g_nctrls) {
            const Control *c = &g_ctrls[g_edit_sel];
            int px = (int)llround((c->cx / W) * 100.0);
            int py = (int)llround((c->cy / H) * 100.0);
            int pa = (int)llround(((c->btn_alpha >= 0.20 ? c->btn_alpha : g_cfg.opacity)) * 100.0);
            snprintf(info, sizeof(info), "%s [%s] \xC2\xB7 %d%%,%d%% \xC2\xB7 %d%% \xC2\xB7 %s",
                     c->label, kind_to_str(c->kind), px, py, pa,
                     g_cfg.lang_ru ? "\xD1\x83\xD0\xB3\xD0\xBB\xD1\x8B/\xD1\x89\xD0\xB8\xD0\xBF\xD0\xBE\xD0\xBA = \xD1\x80\xD0\xB0\xD0\xB7\xD0\xBC\xD0\xB5\xD1\x80" : "corners/pinch = resize");
        } else {
            snprintf(info, sizeof(info), "%s",
                     g_cfg.lang_ru
                     ? "\xD0\xA0\xD0\xB5\xD0\xB4\xD0\xB0\xD0\xBA\xD1\x82\xD0\xBE\xD1\x80 Steam Link \xC2\xB7 \xD1\x82\xD0\xB0\xD0\xBF\xD0\xBD\xD0\xB8\xD1\x82\xD0\xB5 \xD0\xBA\xD0\xBD\xD0\xBE\xD0\xBF\xD0\xBA\xD1\x83 \xD0\xB8\xD0\xBB\xD0\xB8 + \xD0\x9B\xD0\x9E\xD0\xA2\xD0\x9E\xD0\x9A"
                     : "Steam Link Layout Editor \xC2\xB7 tap any button or + TRAY");
        }
        double pill_w = 840.0, pill_h = 46.0;
        double pill_x = (W - pill_w) * 0.5;
        double pill_y = at_top ? (H - pill_h - 24.0) : 22.0;
        cairo_rounded_rect(cr, pill_x, pill_y, pill_w, pill_h, 23.0);
        G.cairo_set_source_rgba(cr, 0.06, 0.08, 0.12, 0.86);
        G.cairo_fill_preserve(cr);
        G.cairo_set_line_width(cr, 1.8);
        G.cairo_set_source_rgba(cr, 0.36, 0.78, 1.0, 0.52);
        G.cairo_stroke(cr);
        draw_centered_text(cr, W * 0.5, pill_y + pill_h * 0.5, info, 19.0, 0.92, 0.96, 1.0, 0.96);
    }

    /* Compact 6-button Steam Link dock */
    double bx0 = btns[0].x - 16.0;
    double by0 = btns[0].y - 12.0;
    double bw = (btns[EDIT_BTN_COUNT - 1].x + btns[EDIT_BTN_COUNT - 1].w + 16.0) - bx0;
    double bh = btns[0].h + 24.0;
    cairo_rounded_rect(cr, bx0, by0, bw, bh, 18.0);
    G.cairo_set_source_rgba(cr, 0.06, 0.08, 0.12, 0.92);
    G.cairo_fill_preserve(cr);
    G.cairo_set_line_width(cr, 2.0);
    G.cairo_set_source_rgba(cr, 0.36, 0.78, 1.0, 0.45);
    G.cairo_stroke(cr);

    const char *labels_ru[EDIT_BTN_COUNT] = {
        "+ \xD0\x9B\xD0\x9E\xD0\xA2\xD0\x9E\xD0\x9A", "\xD0\xA1\xD0\x92\xD0\x9E\xD0\x99\xD0\xA1\xD0\xA2\xD0\x92\xD0\x90", "\xD0\x9A\xD0\x9E\xD0\x9F\xD0\x98\xD0\xAF",
        "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2", "\xD0\x9E\xD0\xA2\xD0\x9C\xD0\x95\xD0\x9D\xD0\x90", "\xD0\xA1\xD0\x9E\xD0\xA5\xD0\xA0\xD0\x90\xD0\x9D\xD0\x98\xD0\xA2\xD0\xAC"
    };
    const char *labels_en[EDIT_BTN_COUNT] = {
        "+ TRAY", "INSPECT", "CLONE", "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2", "CANCEL", "SAVE"
    };

    for (int i = 0; i < EDIT_BTN_COUNT; i++) {
        bool pr = (g_edit_btn_pressed == i);
        bool dim = ((i == 1 || i == 2) && (g_edit_sel < 0 || g_edit_sel >= g_nctrls));
        cairo_rounded_rect(cr, btns[i].x, btns[i].y, btns[i].w, btns[i].h, 12.0);
        if (i == 5)      G.cairo_set_source_rgba(cr, 0.16, 0.76, 0.50, pr ? 1.0 : 0.90);
        else if (i == 4) G.cairo_set_source_rgba(cr, 0.82, 0.26, 0.30, pr ? 1.0 : 0.84);
        else if (i == 0) G.cairo_set_source_rgba(cr, 0.15, 0.52, 0.84, pr ? 1.0 : 0.88);
        else if (i == 1) G.cairo_set_source_rgba(cr, 0.22, 0.44, 0.74, dim ? 0.30 : (pr ? 1.0 : 0.86));
        else             G.cairo_set_source_rgba(cr, 0.18, 0.22, 0.28, dim ? 0.35 : (pr ? 0.98 : 0.86));
        G.cairo_fill_preserve(cr);
        G.cairo_set_line_width(cr, 1.8);
        G.cairo_set_source_rgba(cr, 0.92, 0.96, 1.0, dim ? 0.18 : (pr ? 0.96 : 0.38));
        G.cairo_stroke(cr);

        const char *lbl = g_cfg.lang_ru ? labels_ru[i] : labels_en[i];
        draw_centered_text(cr, btns[i].x + btns[i].w * 0.5, btns[i].y + btns[i].h * 0.5,
                           lbl, 21.0, 0.97, 0.99, 1.0, dim ? 0.45 : 0.98);
    }
}

static const char *shape_label(int sh, bool ru) {
    switch (sh) {
        case 1:  return ru ? "\xD0\xA4\xD0\xBE\xD1\x80\xD0\xBC\xD0\xB0: \xD0\x9A\xD1\x80\xD1\x83\xD0\xB3" : "Shape: Circle";
        case 2:  return ru ? "\xD0\xA4\xD0\xBE\xD1\x80\xD0\xBC\xD0\xB0: \xD0\x9F\xD1\x80\xD1\x8F\xD0\xBC." : "Shape: Rect";
        case 3:  return ru ? "\xD0\xA4\xD0\xBE\xD1\x80\xD0\xBC\xD0\xB0: \xD0\x9A\xD0\xB0\xD0\xBF\xD1\x81\xD1\x83\xD0\xBB\xD0\xB0" : "Shape: Pill";
        case 4:  return ru ? "\xD0\xA4\xD0\xBE\xD1\x80\xD0\xBC\xD0\xB0: \xD0\x9A\xD0\xBB\xD0\xB0\xD0\xB2\xD0\xB8\xD1\x88\xD0\xB0" : "Shape: Keycap";
        case 5:  return ru ? "\xD0\xA4\xD0\xBE\xD1\x80\xD0\xBC\xD0\xB0: \xD0\xA0\xD0\xBE\xD0\xBC\xD0\xB1" : "Shape: Diamond";
        default: return ru ? "\xD0\xA4\xD0\xBE\xD1\x80\xD0\xBC\xD0\xB0: \xD0\x90\xD0\xB2\xD1\x82\xD0\xBE" : "Shape: Auto";
    }
}

static void draw_editor_hud(cairo_t *cr) {
    double W = (double)g_win_w;
    double H = (double)g_scr_h;

    draw_editor_selection(cr);

    EditRect btns[EDIT_BTN_COUNT];
    bool at_top = false;
    compute_editor_bar(btns, &at_top);
    draw_editor_chrome(cr, btns, at_top);

    /* Submode 1: Steam Link Visual Control Tray (Gamepad / Keyboard / Templates & Shapes) */
    if (g_edit_sub == EDIT_SUB_TRAY) {
        G.cairo_set_source_rgba(cr, 0.02, 0.04, 0.07, 0.64);
        G.cairo_rectangle(cr, 0, 0, W, H);
        G.cairo_fill(cr);

        EditRect panel, close_btn, tabs[3], cells[EDIT_TRAY_ITEMS];
        compute_tray_geometry(&panel, &close_btn, tabs, cells);
        cairo_rounded_rect(cr, panel.x, panel.y, panel.w, panel.h, 24.0);
        G.cairo_set_source_rgba(cr, 0.07, 0.10, 0.15, 0.96);
        G.cairo_fill_preserve(cr);
        G.cairo_set_line_width(cr, 2.4);
        G.cairo_set_source_rgba(cr, 0.26, 0.72, 1.0, 0.62);
        G.cairo_stroke(cr);

        const char *tab_ru[3] = {
            "\xD0\x93\xD0\xB5\xD0\xB9\xD0\xBC\xD0\xBF\xD0\xB0\xD0\xB4",
            "\xD0\x9A\xD0\xBB\xD0\xB0\xD0\xB2\xD0\xB8\xD0\xB0\xD1\x82\xD1\x83\xD1\x80\xD0\xB0",
            "\xD0\xA8\xD0\xB0\xD0\xB1\xD0\xBB\xD0\xBE\xD0\xBD\xD1\x8B"
        };
        const char *tab_en[3] = { "Gamepad", "Keyboard", "Templates" };
        for (int t = 0; t < 3; t++) {
            bool act = (g_edit_tray_tab == t);
            cairo_rounded_rect(cr, tabs[t].x, tabs[t].y, tabs[t].w, tabs[t].h, 13.0);
            if (act) G.cairo_set_source_rgba(cr, 0.14, 0.56, 0.88, 0.96);
            else     G.cairo_set_source_rgba(cr, 0.14, 0.18, 0.25, 0.90);
            G.cairo_fill_preserve(cr);
            G.cairo_set_line_width(cr, act ? 2.2 : 1.4);
            G.cairo_set_source_rgba(cr, act ? 0.52 : 0.70, act ? 0.88 : 0.78, 1.0, act ? 0.95 : 0.30);
            G.cairo_stroke(cr);
            draw_centered_text(cr, tabs[t].x + tabs[t].w * 0.5, tabs[t].y + tabs[t].h * 0.5,
                               g_cfg.lang_ru ? tab_ru[t] : tab_en[t], 21.0,
                               0.96, 0.98, 1.0, act ? 0.99 : 0.78);
        }

        const char *hint = g_cfg.lang_ru
            ? "\xD0\x9F\xD0\xB5\xD1\x80\xD0\xB5\xD1\x82\xD0\xB0\xD1\x89\xD0\xB8\xD1\x82\xD0\xB5 \xD0\xB8\xD0\xBB\xD0\xB8 \xD1\x82\xD0\xB0\xD0\xBF\xD0\xBD\xD0\xB8\xD1\x82\xD0\xB5 \xD1\x8D\xD0\xBB\xD0\xB5\xD0\xBC\xD0\xB5\xD0\xBD\xD1\x82"
            : "Drag out or tap any element to place";
        draw_centered_text(cr, panel.x + panel.w * 0.67, panel.y + 45.0, hint, 20.0, 0.76, 0.86, 0.95, 0.88);

        cairo_rounded_rect(cr, close_btn.x, close_btn.y, close_btn.w, close_btn.h, 14.0);
        G.cairo_set_source_rgba(cr, 0.80, 0.26, 0.30, 0.88);
        G.cairo_fill(cr);
        draw_centered_text(cr, close_btn.x + close_btn.w * 0.5, close_btn.y + close_btn.h * 0.5, "X", 24.0, 1.0, 1.0, 1.0, 0.98);

        if (g_edit_tray_tab == 2) {
            /* Section 1: 7 Full Layout Presets (including PC Keyboard WASD & RPG Keyboard) */
            draw_centered_text(cr, panel.x + panel.w * 0.5, panel.y + 114.0,
                               g_cfg.lang_ru ? "\xD0\x93\xD0\x9E\xD0\xA2\xD0\x9E\xD0\x92\xD0\xAB\xD0\x95 \xD0\xA0\xD0\x90\xD0\xA1\xD0\x9A\xD0\x9B\xD0\x90\xD0\x94\xD0\x9A\xD0\x98 (1 \xD1\x82\xD0\xB0\xD0\xBF)" : "FULL LAYOUT PRESETS (1-TAP LOAD)",
                               20.0, 0.64, 0.86, 1.0, 0.94);

            static const struct { const char *t_ru; const char *t_en; const char *s_ru; const char *s_en; double r, g, b; } kTpls[EDIT_TPL_ITEMS] = {
                { "\xD0\x9F\xD0\x9A WASD + \xD0\x9C\xD1\x8B\xD1\x88\xD1\x8C",  "PC WASD + Mouse",    "WASD \xC2\xB7 1-4 \xC2\xB7 E/F/R \xC2\xB7 LMB/RMB", "WASD \xC2\xB7 1-4 \xC2\xB7 E/F/R \xC2\xB7 LMB/RMB", 0.22, 0.82, 1.00 },
                { "\xD0\x9A\xD0\xBB\xD0\xB0\xD0\xB2\xD0\xB8\xD0\xB0\xD1\x82\xD1\x83\xD1\x80\xD0\xB0 RPG", "RPG / Strategy KBD", "WASD \xC2\xB7 1-6 \xC2\xB7 I/M/F5 \xC2\xB7 SPACE", "WASD \xC2\xB7 1-6 \xC2\xB7 I/M/F5 \xC2\xB7 SPACE", 0.20, 0.84, 0.60 },
                { "Steam Deck",                                            "Steam Deck",         "2 \xD1\x82\xD0\xB0\xD1\x87\xD0\xBF\xD0\xB0\xD0\xB4\xD0\xB0 + L4/R4", "Dual Touchpads + L4/R4", 0.38, 0.66, 0.98 },
                { "\xD0\x93\xD0\xB8\xD0\xB1\xD1\x80\xD0\xB8\xD0\xB4 FPS",  "Hybrid FPS",         "\xD0\xA1\xD1\x82\xD0\xB8\xD0\xBA + \xD0\xA2\xD0\xB0\xD1\x87-\xD0\xBE\xD0\xB1\xD0\xB7\xD0\xBE\xD1\x80", "Left Stick + Touch Aim", 0.98, 0.56, 0.22 },
                { "FlatOut \xD0\x93\xD0\xBE\xD0\xBD\xD0\xBA\xD0\xB8",       "FlatOut Racing",     "\xD0\x9F\xD0\xB5\xD0\xB4\xD0\xB0\xD0\xBB\xD0\xB8 + \xD0\xA0\xD1\x83\xD0\xBB\xD1\x8C + \xD0\x9D\xD0\xB8\xD1\x82\xD1\x80\xD0\xBE", "Pedals + Steer + Nitro", 0.98, 0.75, 0.14 },
                { "\xD0\x9F\xD0\xBE\xD0\xBB\xD0\xBD\xD1\x8B\xD0\xB9 \xD0\xBF\xD0\xB0\xD0\xB4", "Full Gamepad", "2 \xD1\x81\xD1\x82\xD0\xB8\xD0\xBA\xD0\xB0 \xC2\xB7 D-Pad \xC2\xB7 ABXY", "Dual Sticks \xC2\xB7 D-Pad \xC2\xB7 ABXY", 0.72, 0.78, 0.92 },
                { "\xD0\x9F\xD1\x83\xD1\x81\xD1\x82\xD0\xBE\xD0\xB9 \xD1\x8D\xD0\xBA\xD1\x80\xD0\xB0\xD0\xBD", "Blank Canvas", "\xD0\xA1\xD0\xBE\xD0\xB1\xD1\x80\xD0\xB0\xD1\x82\xD1\x8C \xD1\x81 \xD0\xBD\xD1\x83\xD0\xBB\xD1\x8F", "Build from scratch", 0.94, 0.36, 0.40 },
            };
            for (int i = 0; i < EDIT_TPL_ITEMS; i++) {
                const EditRect *cr_r = &cells[i];
                cairo_rounded_rect(cr, cr_r->x, cr_r->y, cr_r->w, cr_r->h, 18.0);
                G.cairo_set_source_rgba(cr, 0.10, 0.14, 0.21, 0.94);
                G.cairo_fill_preserve(cr);
                G.cairo_set_line_width(cr, 2.2);
                G.cairo_set_source_rgba(cr, kTpls[i].r, kTpls[i].g, kTpls[i].b, 0.72);
                G.cairo_stroke(cr);

                /* Colored top accent strip */
                cairo_rounded_rect(cr, cr_r->x + 18.0, cr_r->y + 18.0, cr_r->w - 36.0, 8.0, 4.0);
                G.cairo_set_source_rgba(cr, kTpls[i].r, kTpls[i].g, kTpls[i].b, 0.88);
                G.cairo_fill(cr);

                draw_centered_text(cr, cr_r->x + cr_r->w * 0.5, cr_r->y + cr_r->h * 0.46,
                                   g_cfg.lang_ru ? kTpls[i].t_ru : kTpls[i].t_en, 26.0, 0.96, 0.98, 1.0, 0.98);
                draw_centered_text(cr, cr_r->x + cr_r->w * 0.5, cr_r->y + cr_r->h * 0.73,
                                   g_cfg.lang_ru ? kTpls[i].s_ru : kTpls[i].s_en, 18.0, 0.74, 0.84, 0.94, 0.88);
            }

            /* Section 2: 5 Button Shape Templates (drag out or tap to spawn!) */
            double sh_lbl_y = cells[EDIT_TPL_ITEMS].y - 24.0;
            draw_centered_text(cr, panel.x + panel.w * 0.5, sh_lbl_y,
                               g_cfg.lang_ru
                               ? "\xD0\xA8\xD0\x90\xD0\x91\xD0\x9B\xD0\x9E\xD0\x9D\xD0\xAB \xD0\xA4\xD0\x9E\xD0\xA0\xD0\x9C \xD0\x9A\xD0\x9D\xD0\x9E\xD0\x9F\xD0\x9E\xD0\x9A \xC2\xB7 \xD0\xBF\xD0\xB5\xD1\x80\xD0\xB5\xD1\x82\xD0\xB0\xD1\x89\xD0\xB8\xD1\x82\xD0\xB5 \xD0\xBD\xD0\xB0 \xD1\x8D\xD0\xBA\xD1\x80\xD0\xB0\xD0\xBD"
                               : "BUTTON SHAPE TEMPLATES \xC2\xB7 drag out or tap to place",
                               20.0, 0.64, 0.86, 1.0, 0.94);

            for (int s = 0; s < EDIT_SHAPE_TPLS; s++) {
                const ShapeTplDef *st = &kShapeTemplates[s];
                const EditRect *cr_r = &cells[EDIT_TPL_ITEMS + s];
                bool hl = (g_edit_tray_item == EDIT_TPL_ITEMS + s);
                cairo_rounded_rect(cr, cr_r->x, cr_r->y, cr_r->w, cr_r->h, 18.0);
                G.cairo_set_source_rgba(cr, hl ? 0.16 : 0.10, hl ? 0.30 : 0.14, hl ? 0.44 : 0.21, 0.94);
                G.cairo_fill_preserve(cr);
                G.cairo_set_line_width(cr, hl ? 2.8 : 1.8);
                G.cairo_set_source_rgba(cr, st->r, st->g, st->b, hl ? 0.98 : 0.68);
                G.cairo_stroke(cr);

                Control tmp;
                memset(&tmp, 0, sizeof(tmp));
                tmp.kind = st->kind;
                snprintf(tmp.label, sizeof(tmp.label), "%s", st->label);
                tmp.keycode = st->keycode;
                tmp.custom_shape = st->shape;
                tmp.has_accent = true;
                tmp.accent_r = st->r; tmp.accent_g = st->g; tmp.accent_b = st->b;
                tmp.cx = tmp.orig_x = cr_r->x + cr_r->w * 0.5;
                tmp.cy = tmp.orig_y = cr_r->y + cr_r->h * 0.44;
                tmp.rx = st->def_rx * 1.15;
                tmp.ry = st->def_ry * 1.15;
                if (tmp.rx > cr_r->w * 0.36) tmp.rx = cr_r->w * 0.36;
                if (tmp.ry > cr_r->h * 0.28) tmp.ry = cr_r->h * 0.28;
                draw_control(cr, &tmp, 0.92);

                draw_centered_text(cr, cr_r->x + cr_r->w * 0.5, cr_r->y + cr_r->h - 32.0,
                                   g_cfg.lang_ru ? st->name_ru : st->name_en, 22.0, 0.92, 0.96, 1.0, 0.96);
            }
        } else {
            const TrayDef *defs = active_tray_defs();
            for (int i = 0; i < EDIT_TRAY_ITEMS; i++) {
                const TrayDef *td = &defs[i];
                const EditRect *cr_r = &cells[i];
                bool hl = (g_edit_tray_item == i);
                cairo_rounded_rect(cr, cr_r->x, cr_r->y, cr_r->w, cr_r->h, 16.0);
                G.cairo_set_source_rgba(cr, hl ? 0.16 : 0.11, hl ? 0.30 : 0.15, hl ? 0.44 : 0.21, 0.92);
                G.cairo_fill_preserve(cr);
                G.cairo_set_line_width(cr, hl ? 2.6 : 1.6);
                if (td->acc)
                    G.cairo_set_source_rgba(cr, td->r, td->g, td->b, hl ? 0.98 : 0.62);
                else
                    G.cairo_set_source_rgba(cr, 0.72, 0.80, 0.90, hl ? 0.92 : 0.32);
                G.cairo_stroke(cr);

                Control tmp;
                memset(&tmp, 0, sizeof(tmp));
                tmp.kind = td->kind;
                snprintf(tmp.label, sizeof(tmp.label), "%s", td->label);
                tmp.keycode = td->keycode;
                tmp.has_accent = td->acc;
                tmp.accent_r = td->r; tmp.accent_g = td->g; tmp.accent_b = td->b;
                tmp.cx = cr_r->x + cr_r->w * 0.5;
                tmp.cy = cr_r->y + cr_r->h * 0.45;
                tmp.orig_x = tmp.cx; tmp.orig_y = tmp.cy;
                double max_r = (cr_r->w < cr_r->h ? cr_r->w : cr_r->h) * 0.30;
                if (is_circular_kind(td->kind)) {
                    tmp.rx = tmp.ry = max_r;
                } else {
                    tmp.rx = cr_r->w * 0.34;
                    tmp.ry = cr_r->h * 0.22;
                }
                draw_control(cr, &tmp, 0.90);
                draw_centered_text(cr, cr_r->x + cr_r->w * 0.5, cr_r->y + cr_r->h - 22.0,
                                   td->label, 17.0, 0.84, 0.90, 0.96, 0.90);
            }
        }
    }

    /* Submode 2: Steam Link Per-Button Inspector (Custom Name + Action + 6 Shapes + RGBA + Opacity) */
    if (g_edit_sub == EDIT_SUB_INSPECTOR && g_edit_sel >= 0 && g_edit_sel < g_nctrls) {
        G.cairo_set_source_rgba(cr, 0.02, 0.04, 0.07, 0.64);
        G.cairo_rectangle(cr, 0, 0, W, H);
        G.cairo_fill(cr);

        InspGeom ig;
        compute_inspector_geometry(&ig);
        const Control *c = &g_ctrls[g_edit_sel];

        cairo_rounded_rect(cr, ig.panel.x, ig.panel.y, ig.panel.w, ig.panel.h, 24.0);
        G.cairo_set_source_rgba(cr, 0.07, 0.10, 0.15, 0.97);
        G.cairo_fill_preserve(cr);
        G.cairo_set_line_width(cr, 2.4);
        G.cairo_set_source_rgba(cr, 0.26, 0.72, 1.0, 0.64);
        G.cairo_stroke(cr);

        char hdr[128];
        snprintf(hdr, sizeof(hdr), "%s: %s [%s]",
                 g_cfg.lang_ru ? "\xD0\x9D\xD0\x90\xD0\xA1\xD0\xA2\xD0\xA0\xD0\x9E\xD0\x99\xD0\x9A\xD0\x90 \xD0\x9A\xD0\x9D\xD0\x9E\xD0\x9F\xD0\x9A\xD0\x98" : "BUTTON INSPECTOR",
                 c->label, kind_to_str(c->kind));
        draw_centered_text(cr, ig.panel.x + ig.panel.w * 0.5, ig.panel.y + 48.0, hdr, 25.0, 0.95, 0.98, 1.0, 0.98);

        cairo_rounded_rect(cr, ig.close_btn.x, ig.close_btn.y, ig.close_btn.w, ig.close_btn.h, 14.0);
        G.cairo_set_source_rgba(cr, 0.30, 0.35, 0.44, 0.88);
        G.cairo_fill(cr);
        draw_centered_text(cr, ig.close_btn.x + ig.close_btn.w * 0.5, ig.close_btn.y + ig.close_btn.h * 0.5, "X", 24.0, 1.0, 1.0, 1.0, 0.96);

        /* Live Preview Box */
        double plx = ig.panel.x + 36.0, plw = ig.panel.w * 0.44;
        cairo_rounded_rect(cr, plx, ig.panel.y + 96.0, plw, 224.0, 18.0);
        G.cairo_set_source_rgba(cr, 0.04, 0.06, 0.09, 0.88);
        G.cairo_fill_preserve(cr);
        G.cairo_set_line_width(cr, 1.6);
        G.cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.14);
        G.cairo_stroke(cr);

        Control prev = *c;
        prev.cx = prev.orig_x = ig.preview_cx;
        prev.cy = prev.orig_y = ig.preview_cy;
        prev.pressed = false;
        double sc_fit = 1.0;
        if (prev.rx > 120.0) sc_fit = 120.0 / prev.rx;
        if (prev.ry * sc_fit > 90.0) sc_fit = 90.0 / prev.ry;
        prev.rx *= sc_fit; prev.ry *= sc_fit;
        draw_control(cr, &prev, g_cfg.opacity);

        /* Custom Name button (opens built-in RU/EN on-screen keyboard!) */
        cairo_rounded_rect(cr, ig.rename_btn.x, ig.rename_btn.y, ig.rename_btn.w, ig.rename_btn.h, 12.0);
        G.cairo_set_source_rgba(cr, 0.12, 0.24, 0.38, 0.94);
        G.cairo_fill_preserve(cr);
        G.cairo_set_line_width(cr, 1.8);
        G.cairo_set_source_rgba(cr, 0.30, 0.78, 1.0, 0.76);
        G.cairo_stroke(cr);
        char rnlbl[80];
        snprintf(rnlbl, sizeof(rnlbl), "%s: \"%s\"  [%s]",
                 g_cfg.lang_ru ? "\xD0\x98\xD0\xBC\xD1\x8F" : "Name",
                 c->label,
                 g_cfg.lang_ru ? "\xD0\x98\xD0\xB7\xD0\xBC\xD0\xB5\xD0\xBD\xD0\xB8\xD1\x82\xD1\x8C" : "Rename");
        draw_centered_text(cr, ig.rename_btn.x + ig.rename_btn.w * 0.5, ig.rename_btn.y + ig.rename_btn.h * 0.5,
                           rnlbl, 20.0, 0.95, 0.98, 1.0, 0.98);

        /* Bind Prev / Action / Next */
        cairo_rounded_rect(cr, ig.bind_prev.x, ig.bind_prev.y, ig.bind_prev.w, ig.bind_prev.h, 12.0);
        G.cairo_set_source_rgba(cr, 0.18, 0.24, 0.34, 0.92); G.cairo_fill(cr);
        draw_centered_text(cr, ig.bind_prev.x + ig.bind_prev.w * 0.5, ig.bind_prev.y + ig.bind_prev.h * 0.5, "<", 28.0, 1.0, 1.0, 1.0, 0.96);

        cairo_rounded_rect(cr, ig.bind_next.x, ig.bind_next.y, ig.bind_next.w, ig.bind_next.h, 12.0);
        G.cairo_set_source_rgba(cr, 0.18, 0.24, 0.34, 0.92); G.cairo_fill(cr);
        draw_centered_text(cr, ig.bind_next.x + ig.bind_next.w * 0.5, ig.bind_next.y + ig.bind_next.h * 0.5, ">", 28.0, 1.0, 1.0, 1.0, 0.96);

        const char *act_name = (c->keycode > 0) ? keycode_to_bind(c->keycode) : kind_to_str(c->kind);
        char blbl[64];
        snprintf(blbl, sizeof(blbl), "%s: %s", g_cfg.lang_ru ? "\xD0\x94\xD0\xB5\xD0\xB9\xD1\x81\xD1\x82\xD0\xB2\xD0\xB8\xD0\xB5" : "Action", act_name);
        draw_centered_text(cr, plx + plw * 0.5, ig.bind_prev.y + ig.bind_prev.h * 0.5, blbl, 21.0, 0.94, 0.97, 1.0, 0.96);

        /* 6 Shape Templates & Toggle-Latch buttons */
        const char *sh_txt = shape_label(c->custom_shape, g_cfg.lang_ru);
        cairo_rounded_rect(cr, ig.shape_btn.x, ig.shape_btn.y, ig.shape_btn.w, ig.shape_btn.h, 12.0);
        G.cairo_set_source_rgba(cr, 0.16, 0.22, 0.30, 0.92); G.cairo_fill_preserve(cr);
        G.cairo_set_line_width(cr, 1.6); G.cairo_set_source_rgba(cr, 0.5, 0.7, 0.9, 0.45); G.cairo_stroke(cr);
        draw_centered_text(cr, ig.shape_btn.x + ig.shape_btn.w * 0.5, ig.shape_btn.y + ig.shape_btn.h * 0.5, sh_txt, 19.0, 0.94, 0.97, 1.0, 0.96);

        const char *tg_txt = c->toggle_mode
            ? (g_cfg.lang_ru ? "\xD0\xA0\xD0\xB5\xD0\xB6\xD0\xB8\xD0\xBC: \xD0\xA4\xD0\xB8\xD0\xBA\xD1\x81\xD0\xB0\xD1\x86\xD0\xB8\xD1\x8F" : "Mode: Toggle")
            : (g_cfg.lang_ru ? "\xD0\xA0\xD0\xB5\xD0\xB6\xD0\xB8\xD0\xBC: \xD0\xA3\xD0\xB4\xD0\xB5\xD1\x80\xD0\xB6." : "Mode: Hold");
        cairo_rounded_rect(cr, ig.toggle_btn.x, ig.toggle_btn.y, ig.toggle_btn.w, ig.toggle_btn.h, 12.0);
        G.cairo_set_source_rgba(cr, c->toggle_mode ? 0.14 : 0.16, c->toggle_mode ? 0.46 : 0.22, c->toggle_mode ? 0.68 : 0.30, 0.94);
        G.cairo_fill_preserve(cr);
        G.cairo_set_line_width(cr, 1.8); G.cairo_set_source_rgba(cr, 0.34, 0.80, 1.0, c->toggle_mode ? 0.92 : 0.40); G.cairo_stroke(cr);
        draw_centered_text(cr, ig.toggle_btn.x + ig.toggle_btn.w * 0.5, ig.toggle_btn.y + ig.toggle_btn.h * 0.5, tg_txt, 19.0, 0.95, 0.98, 1.0, 0.96);

        /* Size Slider */
        double max_sz = (c->kind == CTRL_AIM_ZONE) ? (W * 0.44) : 280.0;
        double sz_norm = (c->rx - 30.0) / (max_sz - 30.0);
        if (sz_norm < 0.0) sz_norm = 0.0;
        if (sz_norm > 1.0) sz_norm = 1.0;
        char sz_t[48];
        snprintf(sz_t, sizeof(sz_t), "%s: %d px", g_cfg.lang_ru ? "\xD0\xA0\xD0\xB0\xD0\xB7\xD0\xBC\xD0\xB5\xD1\x80" : "Size", (int)llround(c->rx * 2.0));
        draw_editor_slider(cr, &ig.sliders[4], sz_norm, 0.24, 0.76, 1.0, "", sz_t);

        /* Right Column: Swatches + RGBA Sliders */
        for (int i = 0; i < 8; i++) {
            const EditRect *sr = &ig.swatches[i];
            cairo_rounded_rect(cr, sr->x, sr->y, sr->w, sr->h, 12.0);
            if (kEditSwatches[i][0] < 0.5)
                G.cairo_set_source_rgba(cr, 0.14, 0.17, 0.22, 0.95);
            else
                G.cairo_set_source_rgba(cr, kEditSwatches[i][1], kEditSwatches[i][2], kEditSwatches[i][3], 0.92);
            G.cairo_fill_preserve(cr);
            G.cairo_set_line_width(cr, 2.0);
            G.cairo_set_source_rgba(cr, 0.95, 0.98, 1.0, 0.55);
            G.cairo_stroke(cr);
            if (i == 0) {
                draw_centered_text(cr, sr->x + sr->w * 0.5, sr->y + sr->h * 0.5,
                                   g_cfg.lang_ru ? "\xD0\xA1\xD1\x82\xD0\xBE\xD0\xBA" : "Glass", 16.0, 0.9, 0.94, 0.98, 0.92);
            }
        }
        double cur_r = c->has_accent ? c->accent_r : 0.92;
        double cur_g = c->has_accent ? c->accent_g : 0.95;
        double cur_b = c->has_accent ? c->accent_b : 0.98;
        double cur_a = (c->btn_alpha >= 0.20) ? c->btn_alpha : g_cfg.opacity;
        double a_norm = (cur_a - 0.20) / 0.80;
        if (a_norm < 0.0) a_norm = 0.0;
        if (a_norm > 1.0) a_norm = 1.0;

        char rt[32], gt[32], bt[32], at[48];
        snprintf(rt, sizeof(rt), "R %d", (int)llround(cur_r * 255.0));
        snprintf(gt, sizeof(gt), "G %d", (int)llround(cur_g * 255.0));
        snprintf(bt, sizeof(bt), "B %d", (int)llround(cur_b * 255.0));
        snprintf(at, sizeof(at), "%s %d%%", g_cfg.lang_ru ? "\xD0\x9F\xD1\x80\xD0\xBE\xD0\xB7\xD1\x80\xD0\xB0\xD1\x87\xD0\xBD." : "Opacity", (int)llround(cur_a * 100.0));
        draw_editor_slider(cr, &ig.sliders[0], cur_r, 0.94, 0.28, 0.28, "R", rt);
        draw_editor_slider(cr, &ig.sliders[1], cur_g, 0.22, 0.84, 0.44, "G", gt);
        draw_editor_slider(cr, &ig.sliders[2], cur_b, 0.24, 0.56, 0.98, "B", bt);
        draw_editor_slider(cr, &ig.sliders[3], a_norm, 0.84, 0.90, 0.98, "A", at);

        cairo_rounded_rect(cr, ig.del_btn.x, ig.del_btn.y, ig.del_btn.w, ig.del_btn.h, 12.0);
        G.cairo_set_source_rgba(cr, 0.72, 0.20, 0.24, 0.90); G.cairo_fill(cr);
        draw_centered_text(cr, ig.del_btn.x + ig.del_btn.w * 0.5, ig.del_btn.y + ig.del_btn.h * 0.5,
                           g_cfg.lang_ru ? "\xD0\xA3\xD0\xB4\xD0\xB0\xD0\xBB\xD0\xB8\xD1\x82\xD1\x8C" : "Delete", 21.0, 1.0, 0.97, 0.97, 0.98);

        cairo_rounded_rect(cr, ig.reset_btn.x, ig.reset_btn.y, ig.reset_btn.w, ig.reset_btn.h, 12.0);
        G.cairo_set_source_rgba(cr, 0.20, 0.25, 0.34, 0.90); G.cairo_fill(cr);
        draw_centered_text(cr, ig.reset_btn.x + ig.reset_btn.w * 0.5, ig.reset_btn.y + ig.reset_btn.h * 0.5,
                           g_cfg.lang_ru ? "\xD0\xA1\xD0\xB1\xD1\x80\xD0\xBE\xD1\x81 \xD1\x81\xD1\x82\xD0\xB8\xD0\xBB\xD1\x8F" : "Reset Style", 20.0, 0.92, 0.96, 1.0, 0.96);

        cairo_rounded_rect(cr, ig.done_btn.x, ig.done_btn.y, ig.done_btn.w, ig.done_btn.h, 12.0);
        G.cairo_set_source_rgba(cr, 0.16, 0.76, 0.50, 0.94); G.cairo_fill(cr);
        draw_centered_text(cr, ig.done_btn.x + ig.done_btn.w * 0.5, ig.done_btn.y + ig.done_btn.h * 0.5,
                           g_cfg.lang_ru ? "\xD0\x93\xD0\xBE\xD1\x82\xD0\xBE\xD0\xB2\xD0\xBE" : "Done", 22.0, 0.04, 0.16, 0.10, 0.98);
    }

    /* Submode 4: Built-in Bilingual EN/RU On-Screen Keyboard for Custom Button Renaming */
    if (g_edit_sub == EDIT_SUB_RENAME && g_edit_sel >= 0 && g_edit_sel < g_nctrls) {
        G.cairo_set_source_rgba(cr, 0.02, 0.04, 0.07, 0.72);
        G.cairo_rectangle(cr, 0, 0, W, H);
        G.cairo_fill(cr);

        EditRect panel, keys[4][12], act[5];
        compute_rename_osk(&panel, keys, act);
        cairo_rounded_rect(cr, panel.x, panel.y, panel.w, panel.h, 24.0);
        G.cairo_set_source_rgba(cr, 0.07, 0.10, 0.15, 0.98);
        G.cairo_fill_preserve(cr);
        G.cairo_set_line_width(cr, 2.4);
        G.cairo_set_source_rgba(cr, 0.26, 0.78, 1.0, 0.72);
        G.cairo_stroke(cr);

        draw_centered_text(cr, panel.x + panel.w * 0.5, panel.y + 44.0,
                           g_cfg.lang_ru ? "\xD0\xA1\xD0\x92\xD0\x9E\xD0\x95 \xD0\x9D\xD0\x90\xD0\x97\xD0\x92\xD0\x90\xD0\x9D\xD0\x98\xD0\x95 \xD0\x9A\xD0\x9D\xD0\x9E\xD0\x9F\xD0\x9A\xD0\x98" : "CUSTOM BUTTON NAME",
                           25.0, 0.95, 0.98, 1.0, 0.98);

        /* Input preview field */
        EditRect fld = { panel.x + 28.0, panel.y + 82.0, panel.w - 56.0, 78.0 };
        cairo_rounded_rect(cr, fld.x, fld.y, fld.w, fld.h, 14.0);
        G.cairo_set_source_rgba(cr, 0.03, 0.05, 0.09, 0.95);
        G.cairo_fill_preserve(cr);
        G.cairo_set_line_width(cr, 2.2);
        G.cairo_set_source_rgba(cr, 0.30, 0.80, 1.0, 0.78);
        G.cairo_stroke(cr);

        char disp[40];
        snprintf(disp, sizeof(disp), "%s|", g_edit_rename_buf);
        draw_centered_text(cr, fld.x + fld.w * 0.5, fld.y + fld.h * 0.5, disp, 34.0, 0.97, 0.99, 1.0, 0.98);

        const char *(*rows)[12] = g_edit_rename_ru ? kOskRowsRu : kOskRowsEn;
        for (int r = 0; r < 4; r++) {
            for (int col = 0; col < 12; col++) {
                const EditRect *kr = &keys[r][col];
                cairo_rounded_rect(cr, kr->x, kr->y, kr->w, kr->h, 12.0);
                G.cairo_set_source_rgba(cr, 0.14, 0.19, 0.27, 0.94);
                G.cairo_fill_preserve(cr);
                G.cairo_set_line_width(cr, 1.6);
                G.cairo_set_source_rgba(cr, 0.76, 0.86, 0.98, 0.36);
                G.cairo_stroke(cr);
                draw_centered_text(cr, kr->x + kr->w * 0.5, kr->y + kr->h * 0.5, rows[r][col], 28.0, 0.96, 0.98, 1.0, 0.96);
            }
        }

        const char *act_lbl[5] = {
            g_edit_rename_ru ? "EN" : "RU",
            g_cfg.lang_ru ? "\xD0\x9F\xD0\xA0\xD0\x9E\xD0\x91\xD0\x95\xD0\x9B" : "SPACE",
            g_cfg.lang_ru ? "\xD0\xA1\xD0\xA2\xD0\x95\xD0\xA0." : "BKSP",
            g_cfg.lang_ru ? "\xD0\x9E\xD0\xA7\xD0\x98\xD0\xA1\xD0\xA2." : "CLEAR",
            g_cfg.lang_ru ? "\xD0\x93\xD0\x9E\xD0\xA2\xD0\x9E\xD0\x92\xD0\x9E" : "OK"
        };
        for (int i = 0; i < 5; i++) {
            cairo_rounded_rect(cr, act[i].x, act[i].y, act[i].w, act[i].h, 13.0);
            if (i == 4)      G.cairo_set_source_rgba(cr, 0.16, 0.76, 0.50, 0.96);
            else if (i == 3) G.cairo_set_source_rgba(cr, 0.70, 0.22, 0.26, 0.90);
            else if (i == 0) G.cairo_set_source_rgba(cr, 0.16, 0.48, 0.80, 0.94);
            else             G.cairo_set_source_rgba(cr, 0.18, 0.24, 0.34, 0.94);
            G.cairo_fill(cr);
            draw_centered_text(cr, act[i].x + act[i].w * 0.5, act[i].y + act[i].h * 0.5,
                               act_lbl[i], 23.0, i == 4 ? 0.04 : 0.96, i == 4 ? 0.16 : 0.98, i == 4 ? 0.10 : 1.0, 0.98);
        }
    }

    /* Submode 3: Steam Link '...' Layout Menu (Copy / Paste / Presets / Clear Blank) */
    if (g_edit_sub == EDIT_SUB_MENU) {
        EditRect box, items[EDIT_MENU_ITEMS];
        compute_menu_geometry(at_top, &btns[3], &box, items);
        cairo_rounded_rect(cr, box.x, box.y, box.w, box.h, 18.0);
        G.cairo_set_source_rgba(cr, 0.07, 0.10, 0.15, 0.97);
        G.cairo_fill_preserve(cr);
        G.cairo_set_line_width(cr, 2.2);
        G.cairo_set_source_rgba(cr, 0.30, 0.76, 1.0, 0.62);
        G.cairo_stroke(cr);

        const char *m_ru[EDIT_MENU_ITEMS] = {
            "\xD0\x9A\xD0\xBE\xD0\xBF\xD0\xB8\xD1\x80\xD0\xBE\xD0\xB2\xD0\xB0\xD1\x82\xD1\x8C \xD1\x80\xD0\xB0\xD1\x81\xD0\xBA\xD0\xBB\xD0\xB0\xD0\xB4\xD0\xBA\xD1\x83",
            "\xD0\x92\xD1\x81\xD1\x82\xD0\xB0\xD0\xB2\xD0\xB8\xD1\x82\xD1\x8C \xD1\x80\xD0\xB0\xD1\x81\xD0\xBA\xD0\xBB\xD0\xB0\xD0\xB4\xD0\xBA\xD1\x83",
            "\xD0\x91\xD0\xB0\xD0\xB7\xD0\xB0: \xD0\x9F\xD0\xBE\xD0\xBB\xD0\xBD\xD1\x8B\xD0\xB9 \xD0\xBF\xD0\xB0\xD0\xB4",
            "\xD0\x91\xD0\xB0\xD0\xB7\xD0\xB0: Steam Deck",
            "\xD0\x91\xD0\xB0\xD0\xB7\xD0\xB0: \xD0\x93\xD0\xB8\xD0\xB1\xD1\x80\xD0\xB8\xD0\xB4 FPS",
            "\xD0\x91\xD0\xB0\xD0\xB7\xD0\xB0: FlatOut \xD0\x93\xD0\xBE\xD0\xBD\xD0\xBA\xD0\xB8",
            "\xD0\x91\xD0\xB0\xD0\xB7\xD0\xB0: \xD0\x9F\xD0\x9A WASD + \xD0\x9C\xD1\x8B\xD1\x88\xD1\x8C",
            "\xD0\x91\xD0\xB0\xD0\xB7\xD0\xB0: \xD0\x9A\xD0\xBB\xD0\xB0\xD0\xB2\xD0\xB8\xD0\xB0\xD1\x82\xD1\x83\xD1\x80\xD0\xB0 RPG",
            "\xD0\x9E\xD1\x87\xD0\xB8\xD1\x81\xD1\x82\xD0\xB8\xD1\x82\xD1\x8C \xD1\x8D\xD0\xBA\xD1\x80\xD0\xB0\xD0\xBD (\xD1\x81 \xD0\xBD\xD1\x83\xD0\xBB\xD1\x8F)"
        };
        const char *m_en[EDIT_MENU_ITEMS] = {
            "Copy Layout",
            "Paste Layout",
            "Base: Full Gamepad",
            "Base: Steam Deck",
            "Base: Hybrid FPS",
            "Base: FlatOut Racing",
            "Base: PC WASD + Mouse",
            "Base: RPG Keyboard",
            "Clear Screen (Start Blank)"
        };
        for (int i = 0; i < EDIT_MENU_ITEMS; i++) {
            bool dim = (i == 1 && g_edit_clip_count <= 0);
            cairo_rounded_rect(cr, items[i].x, items[i].y, items[i].w, items[i].h, 11.0);
            if (i == EDIT_MENU_ITEMS - 1) G.cairo_set_source_rgba(cr, 0.56, 0.18, 0.22, 0.86);
            else                           G.cairo_set_source_rgba(cr, 0.15, 0.20, 0.28, dim ? 0.35 : 0.90);
            G.cairo_fill(cr);
            draw_centered_text(cr, items[i].x + items[i].w * 0.5, items[i].y + items[i].h * 0.5,
                               g_cfg.lang_ru ? m_ru[i] : m_en[i], 20.0, 0.95, 0.98, 1.0, dim ? 0.42 : 0.96);
        }
    }
}

static void render_frame(void) {
    if (!g_mapped || !g_img_surf || !g_xlib_surf) return;

    double op = g_cfg.edit_mode ? 0.85 : g_cfg.opacity;
    if (op < 0.20) op = 0.20;
    if (op > 0.92) op = 0.92;

    if (g_cfg.edit_mode) {
        ensure_edit_bg_surf();

        /* ULTRA-FAST 60 FPS dirty-rect drag/resize path: blits ONLY the union of old+new button bbox! */
        if (!g_full_redraw && g_edit_sub == EDIT_SUB_CANVAS &&
            (g_edit_drag_slot >= 0 || g_edit_pinch_active) &&
            g_edit_has_prev_rect && g_edit_sel >= 0 && g_edit_sel < g_nctrls && g_edit_bg_surf) {
            double cx0, cy0, cw0, ch0;
            editor_sel_bbox(&g_ctrls[g_edit_sel], &cx0, &cy0, &cw0, &ch0);
            double ux0 = (cx0 < g_edit_prev_x) ? cx0 : g_edit_prev_x;
            double uy0 = (cy0 < g_edit_prev_y) ? cy0 : g_edit_prev_y;
            double ux1 = ((cx0 + cw0) > (g_edit_prev_x + g_edit_prev_w)) ? (cx0 + cw0) : (g_edit_prev_x + g_edit_prev_w);
            double uy1 = ((cy0 + ch0) > (g_edit_prev_y + g_edit_prev_h)) ? (cy0 + ch0) : (g_edit_prev_y + g_edit_prev_h);
            double uw = ux1 - ux0, uh = uy1 - uy0;

            cairo_t *cr = G.cairo_create(g_img_surf);
            G.cairo_rectangle(cr, ux0, uy0, uw, uh);
            G.cairo_clip(cr);
            G.cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
            G.cairo_set_source_surface(cr, g_edit_bg_surf, 0, 0);
            G.cairo_paint(cr);
            G.cairo_set_operator(cr, CAIRO_OPERATOR_OVER);

            for (int j = 0; j < g_nctrls; j++) {
                double ox, oy, ow, oh;
                control_dirty_bounds(&g_ctrls[j], &ox, &oy, &ow, &oh);
                if (ox < ux1 && ox + ow > ux0 && oy < uy1 && oy + oh > uy0) {
                    draw_control(cr, &g_ctrls[j], op);
                }
            }
            draw_editor_selection(cr);
            /* Re-overlay dock/trash if dragged button touches either edge (Cairo clips cleanly!) */
            if (uy0 < 150.0 || uy1 > (double)g_scr_h - 150.0) {
                EditRect btns[EDIT_BTN_COUNT];
                bool at_top = false;
                compute_editor_bar(btns, &at_top);
                draw_editor_chrome(cr, btns, at_top);
            }
            G.cairo_destroy(cr);

            cairo_t *xcr = G.cairo_create(g_xlib_surf);
            G.cairo_rectangle(xcr, ux0, uy0, uw, uh);
            G.cairo_clip(xcr);
            G.cairo_set_operator(xcr, CAIRO_OPERATOR_SOURCE);
            G.cairo_set_source_surface(xcr, g_img_surf, 0, 0);
            G.cairo_paint(xcr);
            G.cairo_destroy(xcr);
            G.cairo_surface_flush(g_xlib_surf);
            G.XFlush(g_dpy);

            g_edit_prev_x = cx0; g_edit_prev_y = cy0;
            g_edit_prev_w = cw0; g_edit_prev_h = ch0;
            g_dirty = false;
            return;
        }

        /* Full editor frame redraw (on open/tap/release/modal) using cached g_edit_bg_surf */
        cairo_t *cr = G.cairo_create(g_img_surf);
        if (g_edit_bg_surf) {
            G.cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
            G.cairo_set_source_surface(cr, g_edit_bg_surf, 0, 0);
            G.cairo_paint(cr);
        } else {
            G.cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
            G.cairo_paint(cr);
        }
        G.cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
        for (int i = 0; i < g_nctrls; i++) {
            draw_control(cr, &g_ctrls[i], op);
            g_ctrls[i].dirty = false;
        }
        draw_editor_hud(cr);
        G.cairo_destroy(cr);

        cairo_t *xcr = G.cairo_create(g_xlib_surf);
        G.cairo_set_operator(xcr, CAIRO_OPERATOR_SOURCE);
        G.cairo_set_source_surface(xcr, g_img_surf, 0, 0);
        G.cairo_paint(xcr);
        G.cairo_destroy(xcr);
        G.cairo_surface_flush(g_xlib_surf);
        G.XFlush(g_dpy);

        if (g_edit_sel >= 0 && g_edit_sel < g_nctrls) {
            editor_sel_bbox(&g_ctrls[g_edit_sel], &g_edit_prev_x, &g_edit_prev_y, &g_edit_prev_w, &g_edit_prev_h);
            g_edit_has_prev_rect = true;
        } else {
            g_edit_has_prev_rect = false;
        }
        g_full_redraw = false;
        g_dirty = false;
        return;
    }

    if (g_full_redraw) {
        cairo_t *cr = G.cairo_create(g_img_surf);
        G.cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
        G.cairo_paint(cr);
        G.cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
        for (int i = 0; i < g_nctrls; i++) {
            if (g_quick_hidden && g_ctrls[i].kind != CTRL_QUICK_HIDE) {
                g_ctrls[i].dirty = false;
                continue;
            }
            draw_control(cr, &g_ctrls[i], op);
            g_ctrls[i].dirty = false;
        }
        G.cairo_destroy(cr);

        cairo_t *xcr = G.cairo_create(g_xlib_surf);
        G.cairo_set_operator(xcr, CAIRO_OPERATOR_SOURCE);
        G.cairo_set_source_surface(xcr, g_img_surf, 0, 0);
        G.cairo_paint(xcr);
        G.cairo_destroy(xcr);
        G.cairo_surface_flush(g_xlib_surf);
        G.XFlush(g_dpy);
        g_full_redraw = false;
        g_dirty = false;
        return;
    }

    /* Fast 2-pass dirty-rect update: clean clear & single redraw per overlapping control */
    double drect[MAX_CONTROLS][4];
    int ndrects = 0;
    for (int i = 0; i < g_nctrls; i++) {
        if (!g_ctrls[i].dirty) continue;
        double bx, by, bw, bh;
        control_dirty_bounds(&g_ctrls[i], &bx, &by, &bw, &bh);
        g_ctrls[i].dirty = false;
        if (bw <= 0 || bh <= 0) continue;
        /* Merge overlapping dirty rects so neighboring controls (Stick + D-Pad) share one clean rect */
        bool merged = false;
        for (int r = 0; r < ndrects; r++) {
            double rx0 = drect[r][0], ry0 = drect[r][1];
            double rx1 = rx0 + drect[r][2], ry1 = ry0 + drect[r][3];
            if (bx < rx1 && bx + bw > rx0 && by < ry1 && by + bh > ry0) {
                double nx0 = bx < rx0 ? bx : rx0;
                double ny0 = by < ry0 ? by : ry0;
                double nx1 = (bx + bw) > rx1 ? (bx + bw) : rx1;
                double ny1 = (by + bh) > ry1 ? (by + bh) : ry1;
                drect[r][0] = nx0; drect[r][1] = ny0;
                drect[r][2] = nx1 - nx0; drect[r][3] = ny1 - ny0;
                merged = true;
                break;
            }
        }
        if (!merged) {
            drect[ndrects][0] = bx; drect[ndrects][1] = by;
            drect[ndrects][2] = bw; drect[ndrects][3] = bh;
            ndrects++;
        }
    }

    if (ndrects > 0) {
        cairo_t *cr = G.cairo_create(g_img_surf);
        cairo_t *xcr = G.cairo_create(g_xlib_surf);
        for (int r = 0; r < ndrects; r++) {
            double bx = drect[r][0], by = drect[r][1], bw = drect[r][2], bh = drect[r][3];
            G.cairo_save(cr);
            G.cairo_rectangle(cr, bx, by, bw, bh);
            G.cairo_clip(cr);
            G.cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
            G.cairo_paint(cr);
            G.cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
            for (int j = 0; j < g_nctrls; j++) {
                if (!g_cfg.edit_mode && g_quick_hidden && g_ctrls[j].kind != CTRL_QUICK_HIDE)
                    continue;
                double ox, oy, ow, oh;
                control_dirty_bounds(&g_ctrls[j], &ox, &oy, &ow, &oh);
                if (ox < bx + bw && ox + ow > bx && oy < by + bh && oy + oh > by) {
                    draw_control(cr, &g_ctrls[j], op);
                }
            }
            G.cairo_restore(cr);

            G.cairo_save(xcr);
            G.cairo_rectangle(xcr, bx, by, bw, bh);
            G.cairo_clip(xcr);
            G.cairo_set_operator(xcr, CAIRO_OPERATOR_SOURCE);
            G.cairo_set_source_surface(xcr, g_img_surf, 0, 0);
            G.cairo_paint(xcr);
            G.cairo_restore(xcr);
        }
        G.cairo_destroy(cr);
        G.cairo_destroy(xcr);
        G.cairo_surface_flush(g_xlib_surf);
        G.XFlush(g_dpy);
    }
    g_dirty = false;
}

/* =========================================================================
 * X11 Overlay Window & Gamescope Property Tracking
 * ========================================================================= */
static uint32_t read_win_cardinal(Window w, Atom prop, bool *found) {
    if (found) *found = false;
    if (!g_dpy || !w || !prop) return 0;
    Atom actual_type = 0;
    int actual_fmt = 0;
    unsigned long nitems = 0, bytes_after = 0;
    unsigned char *data = NULL;
    if (G.XGetWindowProperty(g_dpy, w, prop, 0, 16, 0, X_XA_CARDINAL,
                             &actual_type, &actual_fmt, &nitems, &bytes_after, &data) == 0) {
        uint32_t val = 0;
        if (data && nitems > 0 && actual_fmt == 32) {
            unsigned long *arr = (unsigned long *)data;
            val = (uint32_t)arr[0];
            if (found) *found = true;
        }
        if (data) G.XFree(data);
        return val;
    }
    return 0;
}

static uint32_t read_root_cardinal(Atom prop, bool *found) {
    return read_win_cardinal(g_root, prop, found);
}

static Window find_steam_overlay_window(void) {
    if (!g_dpy || !g_atom_focusable_windows) return 0;
    Atom actual_type = 0;
    int actual_fmt = 0;
    unsigned long nitems = 0, bytes_after = 0;
    unsigned char *data = NULL;
    Window found_win = 0;
    if (G.XGetWindowProperty(g_dpy, g_root, g_atom_focusable_windows, 0, 96, 0, X_XA_CARDINAL,
                             &actual_type, &actual_fmt, &nitems, &bytes_after, &data) == 0) {
        if (data && actual_fmt == 32) {
            unsigned long *arr = (unsigned long *)data;
            for (unsigned long i = 0; i + 2 < nitems; i += 3) {
                if (arr[i + 1] == 769 && arr[i] != 0) {
                    found_win = (Window)arr[i];
                    break;
                }
            }
        }
        if (data) G.XFree(data);
    }
    return found_win;
}

static bool read_root_has_games(void) {
    if (!g_dpy || !g_atom_games_running) return false;
    Atom actual_type = 0;
    int actual_fmt = 0;
    unsigned long nitems = 0, bytes_after = 0;
    unsigned char *data = NULL;
    bool running = false;
    if (G.XGetWindowProperty(g_dpy, g_root, g_atom_games_running, 0, 32, 0, X_XA_CARDINAL,
                             &actual_type, &actual_fmt, &nitems, &bytes_after, &data) == 0) {
        if (data && actual_fmt == 32) {
            unsigned long *arr = (unsigned long *)data;
            for (unsigned long i = 0; i < nitems; i++) {
                if (arr[i] != 0 && arr[i] != 769) {
                    running = true;
                    break;
                }
            }
        }
        if (data) G.XFree(data);
    }
    return running;
}

static void refresh_x11_focus(void) {
    bool ok = false;
    g_x11_focused_app = read_root_cardinal(g_atom_focused_app, &ok);
    g_x11_input_focus = read_root_cardinal(g_atom_input_focus, &ok);
    g_x11_blur_mode = read_root_cardinal(g_atom_blur_mode, &ok);
    g_x11_has_running_game = read_root_has_games();

    /* Track Steam Big Picture / QAM window (AppID 769): Gamescope sets STEAM_INPUT_FOCUS
     * and STEAM_OVERLAY on this window whenever Steam Menu or Decky QAM opens over a game! */
    Window sw = find_steam_overlay_window();
    if (sw != 0 && sw != g_steam_win) {
        g_steam_win = sw;
        G.XSelectInput(g_dpy, g_steam_win, X_PropertyChangeM);
    }
    if (g_steam_win != 0) {
        g_steam_win_input_focus = read_win_cardinal(g_steam_win, g_atom_input_focus, &ok);
        g_steam_win_overlay = read_win_cardinal(g_steam_win, g_atom_steam_overlay, &ok);
    } else {
        g_steam_win_input_focus = 0;
        g_steam_win_overlay = 0;
    }

    uint32_t cvis = read_root_cardinal(g_atom_cursor_visible, &ok);
    if (ok && cvis != g_x11_cursor_visible) {
        if (!g_cursor_change_pending || g_pending_cursor_vis != cvis) {
            g_pending_cursor_vis = cvis;
            g_cursor_change_ts = now_sec();
            g_cursor_change_pending = true;
        }
    } else if (ok && cvis == g_x11_cursor_visible) {
        g_cursor_change_pending = false;
    }
}

static uid_t detect_x11_uid(const char *disp) {
    int dnum = 0;
    if (disp && disp[0] == ':') dnum = atoi(disp + 1);
    char spath[128];
    snprintf(spath, sizeof(spath), "/tmp/.X11-unix/X%d", dnum);
    struct stat st;
    if (stat(spath, &st) == 0 && st.st_uid != 0) return st.st_uid;
    if (stat("/run/user/1000/gamescope-environment", &st) == 0 && st.st_uid != 0) return st.st_uid;
    return 1000;
}

static bool init_x11(void) {
    if (g_dpy) return true;
    const char *disp = getenv("DISPLAY");
    if (!disp || !disp[0]) disp = ":0";
    G.XSetErrorHandler(x11_error_handler);
    G.XSetIOErrorHandler(x11_io_error_handler);
    g_x11_lost = 0;

    uid_t orig_euid = geteuid();
    uid_t xuid = detect_x11_uid(disp);
    if (orig_euid == 0 && xuid != 0) {
        if (seteuid(xuid) != 0) {}
    }
    g_dpy = G.XOpenDisplay(disp);
    if (orig_euid == 0 && geteuid() != 0) {
        if (seteuid(0) != 0) {}
    }
    if (!g_dpy) return false;

    g_screen = G.XDefaultScreen(g_dpy);
    g_root = G.XRootWindow(g_dpy, g_screen);
    g_scr_w = G.XDisplayWidth(g_dpy, g_screen);
    g_scr_h = G.XDisplayHeight(g_dpy, g_screen);
    if (g_scr_w < 320 || g_scr_h < 200) {
        g_scr_w = 2560;
        g_scr_h = 1600;
    }
    /* Width strictly < root_width (and even for GPU/DRM stride alignment):
     * Gamescope routes STEAM_OVERLAY=1 + (w < root_width) + no STEAM_INPUT_FOCUS
     * onto its dedicated notificationWindow plane — leaving EXTERNAL_OVERLAY 100%
     * free for mangoapp and overlayWindow 100% free for Steam Menu / QAM! */
    g_win_w = (g_scr_w > 4) ? ((g_scr_w - 2) & ~1) : g_scr_w;

    XVisualInfo vinfo;
    if (!G.XMatchVisualInfo(g_dpy, g_screen, 32, X_TrueColor, &vinfo)) {
        fprintf(stderr, "armada-touch-overlay: no 32-bit ARGB TrueColor visual\n");
        G.XCloseDisplay(g_dpy);
        g_dpy = NULL;
        return false;
    }

    g_cmap = G.XCreateColormap(g_dpy, g_root, vinfo.visual, X_AllocNone);
    XSetWindowAttributes swa;
    memset(&swa, 0, sizeof(swa));
    swa.colormap = g_cmap;
    swa.background_pixel = 0;
    swa.border_pixel = 0;
    swa.override_redirect = 1;

    g_win = G.XCreateWindow(g_dpy, g_root, 0, 0,
                            (unsigned int)g_win_w, (unsigned int)g_scr_h,
                            0, 32, X_InputOutput, vinfo.visual,
                            X_CWBackPixel | X_CWBorderPixel | X_CWColormap | X_CWOverrideRedir,
                            &swa);
    G.XStoreName(g_dpy, g_win, "Armada Touch Controls");

    g_atom_steam_overlay  = G.XInternAtom(g_dpy, "STEAM_OVERLAY", 0);
    g_atom_ext_overlay    = G.XInternAtom(g_dpy, "GAMESCOPE_EXTERNAL_OVERLAY", 0);
    g_atom_no_focus       = G.XInternAtom(g_dpy, "GAMESCOPE_NO_FOCUS", 0);
    g_atom_opacity        = G.XInternAtom(g_dpy, "_NET_WM_WINDOW_OPACITY", 0);
    g_atom_focused_app       = G.XInternAtom(g_dpy, "GAMESCOPE_FOCUSED_APP", 0);
    g_atom_input_focus       = G.XInternAtom(g_dpy, "STEAM_INPUT_FOCUS", 0);
    g_atom_games_running     = G.XInternAtom(g_dpy, "STEAM_GAMES_RUNNING", 0);
    g_atom_cursor_visible    = G.XInternAtom(g_dpy, "GAMESCOPE_CURSOR_VISIBLE_FEEDBACK", 0);
    g_atom_focusable_windows = G.XInternAtom(g_dpy, "GAMESCOPE_FOCUSABLE_WINDOWS", 0);
    g_atom_blur_mode         = G.XInternAtom(g_dpy, "GAMESCOPE_BLUR_MODE", 0);
    g_steam_win = 0;

    unsigned long one = 1;
    unsigned long zero = 0;
    G.XChangeProperty(g_dpy, g_win, g_atom_no_focus, X_XA_CARDINAL, 32,
                      X_PropModeReplace, (unsigned char *)&one, 1);
    G.XChangeProperty(g_dpy, g_win, g_atom_opacity, X_XA_CARDINAL, 32,
                      X_PropModeReplace, (unsigned char *)&zero, 1);
    G.XChangeProperty(g_dpy, g_win, g_atom_steam_overlay, X_XA_CARDINAL, 32,
                      X_PropModeReplace, (unsigned char *)&zero, 1);
    G.XChangeProperty(g_dpy, g_win, g_atom_ext_overlay, X_XA_CARDINAL, 32,
                      X_PropModeReplace, (unsigned char *)&zero, 1);

    G.XSelectInput(g_dpy, g_root, X_PropertyChangeM);

    g_img_surf = G.cairo_image_surface_create(CAIRO_FORMAT_ARGB32, g_win_w, g_scr_h);
    g_xlib_surf = G.cairo_xlib_surface_create(g_dpy, g_win, vinfo.visual, g_win_w, g_scr_h);

    refresh_x11_focus();
    rebuild_layout();
    if (g_ts_fd >= 0) load_touch_matrix();

    fprintf(stderr, "armada-touch-overlay: connected X11 %s (screen %dx%d, overlay %dx%d)\n",
            disp, g_scr_w, g_scr_h, g_win_w, g_scr_h);
    return true;
}

static void teardown_x11(void) {
    g_mapped = false;
    g_mapped_as_preview = false;
    if (g_edit_bg_surf) { G.cairo_surface_destroy(g_edit_bg_surf); g_edit_bg_surf = NULL; }
    if (g_img_surf) { G.cairo_surface_destroy(g_img_surf); g_img_surf = NULL; }
    if (g_xlib_surf) { G.cairo_surface_destroy(g_xlib_surf); g_xlib_surf = NULL; }
    if (g_dpy && !g_x11_lost) {
        if (g_win) G.XDestroyWindow(g_dpy, g_win);
        if (g_cmap) G.XFreeColormap(g_dpy, g_cmap);
        G.XCloseDisplay(g_dpy);
    }
    g_win = 0;
    g_cmap = 0;
    g_dpy = NULL;
}

/* =========================================================================
 * Visibility Policy & MangoHud-Safe Layer Attachment
 * ========================================================================= */
static const char *compute_visibility(bool *want_show, bool *want_pad) {
    *want_show = false;
    *want_pad = false;

    if (g_cfg.edit_mode) {
        *want_show = true;
        *want_pad = true;
        return "editing";
    }

    if (!g_cfg.enabled)
        return "disabled";

    if (g_cfg.auto_hide_gamepad && g_phys_gamepad_count > 0)
        return "gamepad_connected";

    *want_pad = !g_cfg.game_hidden;

    if (g_cfg.preview_mode) {
        *want_show = true;
        *want_pad = true;
        return "preview";
    }

    if (g_cfg.game_hidden)
        return "hidden_for_game";

    /* Authoritative Gamescope + Steam JS focus: hide instantly whenever Steam Menu or Decky QAM opens */
    if (g_x11_focused_app == 769 || g_x11_input_focus == 769 ||
        g_steam_win_input_focus != 0 || g_steam_win_overlay != 0 ||
        g_x11_blur_mode != 0 || g_cfg.steam_menu_open)
        return "steam_overlay";

    bool game_active = g_cfg.decky_has_game || g_x11_has_running_game ||
                       (g_x11_focused_app != 0 && g_x11_focused_app != 769);
    if (!game_active)
        return "no_game";

    *want_show = true;
    *want_pad = true;
    return "active";
}

static void release_all_touches(void) {
    bool any_pass = false;
    for (int i = 0; i < MAX_SLOTS; i++) {
        if (g_slots[i].pass_down && g_uinput_ts >= 0) {
            emit_ev(g_uinput_ts, EV_ABS, ABS_MT_SLOT, i);
            emit_ev(g_uinput_ts, EV_ABS, ABS_MT_TRACKING_ID, -1);
            any_pass = true;
        }
        g_slots[i].active = false;
        g_slots[i].owner_ctrl = OWNER_PASSTHROUGH;
        g_slots[i].pass_down = false;
    }
    if (any_pass && g_uinput_ts >= 0) {
        emit_ev(g_uinput_ts, EV_KEY, BTN_TOUCH, 0);
        emit_ev(g_uinput_ts, EV_SYN, SYN_REPORT, 0);
    }
    g_steer_axis = 0.0;
    g_aim_rx = 0.0;
    g_aim_ry = 0.0;
    g_tap_click_until = 0.0;
    g_tap_click_btn = 0;
    sync_mouse_buttons(false, false, false);
    release_all_kbd_keys();
    for (int i = 0; i < g_nctrls; i++) {
        if (g_ctrls[i].pressed || g_ctrls[i].latched) g_ctrls[i].dirty = true;
        g_ctrls[i].pressed = false;
        g_ctrls[i].latched = false;
        g_ctrls[i].dpad_x = 0;
        g_ctrls[i].dpad_y = 0;
        g_ctrls[i].stick_x = 0;
        g_ctrls[i].stick_y = 0;
        g_ctrls[i].active_origin = false;
    }
    reset_virtual_gamepad_state();
}

static void set_overlay_layer_atoms(bool show, bool preview) {
    (void)preview;
    if (!g_dpy || !g_win) return;
    unsigned long zero = 0, one = 1;
    unsigned long full_op = 0xFFFFFFFFUL;
    if (!show) {
        G.XChangeProperty(g_dpy, g_win, g_atom_opacity, X_XA_CARDINAL, 32,
                          X_PropModeReplace, (unsigned char *)&zero, 1);
        G.XChangeProperty(g_dpy, g_win, g_atom_steam_overlay, X_XA_CARDINAL, 32,
                          X_PropModeReplace, (unsigned char *)&zero, 1);
        G.XChangeProperty(g_dpy, g_win, g_atom_ext_overlay, X_XA_CARDINAL, 32,
                          X_PropModeReplace, (unsigned char *)&zero, 1);
    } else {
        /* Dedicated Gamescope notificationWindow plane (width < root_width, no STEAM_INPUT_FOCUS):
         * leaves GAMESCOPE_EXTERNAL_OVERLAY 100% free for mangoapp and overlayWindow 100% free for QAM! */
        G.XChangeProperty(g_dpy, g_win, g_atom_ext_overlay, X_XA_CARDINAL, 32,
                          X_PropModeReplace, (unsigned char *)&zero, 1);
        G.XChangeProperty(g_dpy, g_win, g_atom_opacity, X_XA_CARDINAL, 32,
                          X_PropModeReplace, (unsigned char *)&full_op, 1);
        G.XChangeProperty(g_dpy, g_win, g_atom_steam_overlay, X_XA_CARDINAL, 32,
                          X_PropModeReplace, (unsigned char *)&one, 1);
    }
}

static void swallow_active_touches_and_reset_pad(void) {
    bool any_pass = false;
    for (int i = 0; i < MAX_SLOTS; i++) {
        if (g_slots[i].pass_down && g_uinput_ts >= 0) {
            emit_ev(g_uinput_ts, EV_ABS, ABS_MT_SLOT, i);
            emit_ev(g_uinput_ts, EV_ABS, ABS_MT_TRACKING_ID, -1);
            any_pass = true;
        }
        g_slots[i].pass_down = false;
        if (g_slots[i].active) {
            /* Keep finger tracked as swallowed until physically lifted so toggle never clicks the game */
            g_slots[i].owner_ctrl = OWNER_SWALLOW;
        } else {
            g_slots[i].owner_ctrl = OWNER_PASSTHROUGH;
        }
    }
    if (any_pass && g_uinput_ts >= 0) {
        emit_ev(g_uinput_ts, EV_KEY, BTN_TOUCH, 0);
        emit_ev(g_uinput_ts, EV_SYN, SYN_REPORT, 0);
    }
    g_steer_axis = 0.0;
    g_aim_rx = 0.0;
    g_aim_ry = 0.0;
    g_tap_click_until = 0.0;
    g_tap_click_btn = 0;
    sync_mouse_buttons(false, false, false);
    release_all_kbd_keys();
    for (int i = 0; i < g_nctrls; i++) {
        if (g_ctrls[i].pressed || g_ctrls[i].latched) g_ctrls[i].dirty = true;
        g_ctrls[i].pressed = false;
        g_ctrls[i].latched = false;
        g_ctrls[i].dpad_x = 0;
        g_ctrls[i].dpad_y = 0;
        g_ctrls[i].stick_x = 0;
        g_ctrls[i].stick_y = 0;
        g_ctrls[i].active_origin = false;
    }
    reset_virtual_gamepad_state();
}

static void apply_visibility(void) {
    bool want_show = false, want_pad = false;
    const char *reason = compute_visibility(&want_show, &want_pad);
    if (strcmp(reason, "no_game") == 0 || strcmp(reason, "disabled") == 0 || g_cfg.edit_mode) {
        g_quick_hidden = false;
    }

    if (want_pad) {
        create_virtual_gamepad();
        create_virtual_mouse();
    } else {
        destroy_virtual_gamepad();
        destroy_virtual_mouse();
    }

    if (!g_dpy || !g_win) return;

    bool want_grab = want_show && (!g_cfg.preview_mode || g_cfg.edit_mode);

    if (want_show && !g_mapped) {
        open_touchscreen();
        create_passthrough_ts();
        if (want_grab && g_ts_fd >= 0 && !g_ts_grabbed) {
            if (ioctl(g_ts_fd, EVIOCGRAB, 1) == 0) {
                g_ts_grabbed = true;
                sync_kernel_mt_slots();
            }
        }
        set_overlay_layer_atoms(true, g_cfg.preview_mode);
        G.XMapRaised(g_dpy, g_win);
        g_mapped = true;
        g_mapped_as_preview = g_cfg.preview_mode;
        g_mapped_as_edit = g_cfg.edit_mode;
        g_dirty = true;
        g_full_redraw = true;
        render_frame();
    } else if (want_show && g_mapped) {
        if (g_mapped_as_preview != g_cfg.preview_mode || g_mapped_as_edit != g_cfg.edit_mode) {
            set_overlay_layer_atoms(true, g_cfg.preview_mode);
            g_mapped_as_preview = g_cfg.preview_mode;
            g_mapped_as_edit = g_cfg.edit_mode;
            if (!g_cfg.edit_mode) rebuild_layout();
            g_full_redraw = true;
            render_frame();
        }
        if (!want_grab && g_ts_grabbed && g_ts_fd >= 0) {
            release_all_touches();
            ioctl(g_ts_fd, EVIOCGRAB, 0);
            g_ts_grabbed = false;
        } else if (want_grab && !g_ts_grabbed && g_ts_fd >= 0) {
            if (ioctl(g_ts_fd, EVIOCGRAB, 1) == 0) {
                g_ts_grabbed = true;
                sync_kernel_mt_slots();
            }
        }
    } else if (!want_show && g_mapped) {
        release_all_touches();
        if (g_ts_fd >= 0 && g_ts_grabbed) {
            ioctl(g_ts_fd, EVIOCGRAB, 0);
            g_ts_grabbed = false;
        }
        set_overlay_layer_atoms(false, false);
        G.XUnmapWindow(g_dpy, g_win);
        G.XFlush(g_dpy);
        g_mapped = false;
        g_mapped_as_preview = false;
        g_mapped_as_edit = false;
    }
}

/* =========================================================================
 * Multi-Touch Hit Testing, Slide-Steer, Gamepad Emission & Passthrough
 * ========================================================================= */
static double compute_steer_paddle_axis(double sx) {
    if (g_steer_l_idx < 0 || g_steer_r_idx < 0) return 0.0;
    Control *cl = &g_ctrls[g_steer_l_idx];
    Control *cr = &g_ctrls[g_steer_r_idx];
    double mid = ((cl->cx + cl->rx) + (cr->cx - cr->rx)) * 0.5;
    double half_span = (cr->cx - cl->cx) * 0.42;
    if (half_span < 1.0) half_span = 1.0;
    double v = (sx - mid) / half_span;
    if (v > 1.0) v = 1.0;
    if (v < -1.0) v = -1.0;
    if (fabs(v) < 0.08) return 0.0;
    return v;
}

static int hit_test_control(double sx, double sy) {
    if (!g_cfg.edit_mode && g_quick_hidden) {
        /* Quick-hidden mode: ONLY the restore eye pill catches touches; whole screen passes straight through! */
        for (int i = 0; i < g_nctrls; i++) {
            Control *c = &g_ctrls[i];
            if (c->kind != CTRL_QUICK_HIDE) continue;
            if (fabs(sx - c->cx) <= c->rx * 1.32 && fabs(sy - c->cy) <= c->ry * 1.48)
                return i;
        }
        return OWNER_PASSTHROUGH;
    }

    if (!g_cfg.edit_mode && g_steer_l_idx >= 0 && g_steer_r_idx >= 0) {
        double U = (double)(g_scr_w < g_scr_h ? g_scr_w : g_scr_h) / 10.0;
        double pad = U * 0.30;
        if (sx >= g_steer_bar_l - pad && sx <= g_steer_bar_r + pad &&
            sy >= g_steer_bar_t - pad && sy <= g_steer_bar_b + pad) {
            return OWNER_STEER_BAR;
        }
    }

    int best = OWNER_PASSTHROUGH;
    double best_dist = 1e18;
    int aim_fallback = OWNER_PASSTHROUGH;

    for (int i = 0; i < g_nctrls; i++) {
        Control *c = &g_ctrls[i];
        if (!g_cfg.edit_mode && (c->kind == CTRL_STEER_L || c->kind == CTRL_STEER_R)) continue;
        if (c->kind == CTRL_AIM_ZONE) {
            double dx = fabs(sx - c->cx);
            double dy = fabs(sy - c->cy);
            if (dx <= c->rx && dy <= c->ry && aim_fallback == OWNER_PASSTHROUGH)
                aim_fallback = i;
            continue;
        }
        if (c->kind == CTRL_BUTTON || c->kind == CTRL_STICK_L ||
            c->kind == CTRL_STICK_R || c->kind == CTRL_DPAD || c->kind == CTRL_WASD_PAD) {
            double dx = sx - c->cx;
            double dy = sy - c->cy;
            double d = hypot(dx, dy);
            double r = c->rx * (g_cfg.edit_mode ? 1.12 : 1.16);
            if (d <= r && d < best_dist) {
                best = i;
                best_dist = d;
            }
        } else {
            double dx = fabs(sx - c->cx);
            double dy = fabs(sy - c->cy);
            double pad_x = (c->kind == CTRL_TRACKPAD_L || c->kind == CTRL_TRACKPAD_R) ? 1.04 :
                           (c->kind == CTRL_PEDAL_GAS || c->kind == CTRL_PEDAL_BRAKE) ? 1.12 : 1.18;
            double pad_y = (c->kind == CTRL_TRACKPAD_L || c->kind == CTRL_TRACKPAD_R) ? 1.04 :
                           (c->kind == CTRL_PEDAL_GAS || c->kind == CTRL_PEDAL_BRAKE) ? 1.12 : 1.32;
            if (dx <= c->rx * pad_x && dy <= c->ry * pad_y) {
                double d = hypot(dx, dy);
                if (d < best_dist) {
                    best = i;
                    best_dist = d;
                }
            }
        }
    }
    if (best == OWNER_PASSTHROUGH && aim_fallback != OWNER_PASSTHROUGH)
        return aim_fallback;

    /* Protective non-clickable guard halo around Left & Right sticks:
     * swallows stray thumb/palm touches near either stick so they never leak mouse/right-click to the game. */
    if (best == OWNER_PASSTHROUGH && !g_cfg.edit_mode) {
        for (int i = 0; i < g_nctrls; i++) {
            Control *c = &g_ctrls[i];
            if (c->kind != CTRL_STICK_L && c->kind != CTRL_STICK_R) continue;
            double dx = sx - c->cx;
            double dy = sy - c->cy;
            double guard_r = c->rx * 1.90;
            if (hypot(dx, dy) <= guard_r ||
                (fabs(dx) <= guard_r && dy >= -c->rx * 1.35 && dy <= c->rx * 2.20)) {
                return OWNER_SWALLOW;
            }
        }
    }
    return best;
}

static void sync_controls_to_gamepad(void) {
    if (g_uinput_pad < 0) return;

    int hat_x = 0, hat_y = 0;
    double lx = 0, ly = 0, rx = 0, ry = 0;
    int lt = 0, rt = 0;
    bool steer_bar_held = false;
    double steer_axis = 0.0;

    bool prev_pressed[MAX_CONTROLS];
    int prev_dx[MAX_CONTROLS], prev_dy[MAX_CONTROLS];
    double prev_vx[MAX_CONTROLS], prev_vy[MAX_CONTROLS];
    for (int i = 0; i < g_nctrls; i++) {
        prev_pressed[i] = g_ctrls[i].pressed;
        prev_dx[i] = g_ctrls[i].dpad_x;
        prev_dy[i] = g_ctrls[i].dpad_y;
        prev_vx[i] = g_ctrls[i].vis_x;
        prev_vy[i] = g_ctrls[i].vis_y;
        g_ctrls[i].pressed = false;
        g_ctrls[i].dpad_x = 0;
        g_ctrls[i].dpad_y = 0;
        g_ctrls[i].stick_x = 0;
        g_ctrls[i].stick_y = 0;
    }

    for (int s = 0; s < MAX_SLOTS; s++) {
        if (!g_slots[s].active) continue;
        int ci = g_slots[s].owner_ctrl;
        if (ci == OWNER_LATCH_RT) {
            rt = 255;
            continue;
        }
        if (ci == OWNER_LATCH_LT) {
            lt = 255;
            continue;
        }
        if (ci == OWNER_STEER_BAR) {
            steer_bar_held = true;
            steer_axis = compute_steer_paddle_axis(g_slots[s].sx);
            continue;
        }
        if (ci < 0 || ci >= g_nctrls) continue;
        Control *c = &g_ctrls[ci];
        c->pressed = true;

        if (c->kind == CTRL_STICK_L || c->kind == CTRL_STICK_R) {
            if (!c->active_origin) {
                if (g_cfg.floating_stick) {
                    double dx = g_slots[s].sx - c->cx;
                    double dy = g_slots[s].sy - c->cy;
                    double d = hypot(dx, dy);
                    double max_shift = c->rx * 0.35;
                    if (d > max_shift && d > 1e-3) {
                        dx = dx * (max_shift / d);
                        dy = dy * (max_shift / d);
                    }
                    c->orig_x = c->cx + dx;
                    c->orig_y = c->cy + dy;
                } else {
                    c->orig_x = c->cx;
                    c->orig_y = c->cy;
                }
                c->active_origin = true;
                c->dirty = true;
            }
            double travel = c->rx * 0.72;
            double nx = (g_slots[s].sx - c->orig_x) / travel;
            double ny = (g_slots[s].sy - c->orig_y) / travel;
            double mag = hypot(nx, ny);
            if (mag > 1.0) { nx /= mag; ny /= mag; mag = 1.0; }
            if (mag < 0.06) {
                c->stick_x = 0;
                c->stick_y = 0;
            } else {
                double scaled = (mag - 0.06) / 0.94;
                c->stick_x = (nx / mag) * scaled;
                c->stick_y = (ny / mag) * scaled;
            }
            c->vis_x = nx;
            c->vis_y = ny;
            c->vis_vx = 0;
            c->vis_vy = 0;
        } else if (c->kind == CTRL_DPAD || c->kind == CTRL_WASD_PAD) {
            double dx = g_slots[s].sx - c->cx;
            double dy = g_slots[s].sy - c->cy;
            double d = hypot(dx, dy);
            if (d > c->rx * 0.18) {
                double ang = atan2(dy, dx);
                double ca = cos(ang), sa = sin(ang);
                if (ca > 0.38) c->dpad_x = 1;
                else if (ca < -0.38) c->dpad_x = -1;
                if (sa > 0.38) c->dpad_y = 1;
                else if (sa < -0.38) c->dpad_y = -1;
            }
        } else if (c->kind == CTRL_TRACKPAD_L || c->kind == CTRL_TRACKPAD_R) {
            double nx = (c->rx > 1.0) ? ((g_slots[s].sx - c->cx) / c->rx) : 0.0;
            double ny = (c->ry > 1.0) ? ((g_slots[s].sy - c->cy) / c->ry) : 0.0;
            if (nx < -1.0) nx = -1.0;
            if (nx > 1.0) nx = 1.0;
            if (ny < -1.0) ny = -1.0;
            if (ny > 1.0) ny = 1.0;
            if (fabs(nx - c->touch_nx) > 0.015 || fabs(ny - c->touch_ny) > 0.015) c->dirty = true;
            c->touch_nx = nx;
            c->touch_ny = ny;

            TrackpadMode tm = (c->kind == CTRL_TRACKPAD_L) ? g_cfg.trackpad_l_mode : g_cfg.trackpad_r_mode;
            if (tm == TP_DPAD) {
                double d = hypot(nx, ny);
                if (d > 0.24) {
                    double ang = atan2(ny, nx);
                    double ca = cos(ang), sa = sin(ang);
                    if (ca > 0.38) c->dpad_x = 1;
                    else if (ca < -0.38) c->dpad_x = -1;
                    if (sa > 0.38) c->dpad_y = 1;
                    else if (sa < -0.38) c->dpad_y = -1;
                }
            } else if (tm == TP_STICK_L) {
                double mag = hypot(nx, ny);
                if (mag > 1.0) { nx /= mag; ny /= mag; mag = 1.0; }
                if (mag >= 0.08) {
                    double sc = (mag - 0.08) / 0.92;
                    c->stick_x = (nx / mag) * sc;
                    c->stick_y = (ny / mag) * sc;
                }
            }
        }
    }

    if (steer_bar_held) {
        lx = steer_axis;
        g_steer_axis = steer_axis;
        if (g_steer_l_idx >= 0) g_ctrls[g_steer_l_idx].pressed = (steer_axis < -0.10);
        if (g_steer_r_idx >= 0) g_ctrls[g_steer_r_idx].pressed = (steer_axis > 0.10);
    } else {
        g_steer_axis = 0.0;
    }

    uint32_t btn_mask = 0;
    bool mouse_l = false, mouse_r = false, mouse_m = false;
    bool next_kbd[256];
    memset(next_kbd, 0, sizeof(next_kbd));
    bool visual_changed = false;

    for (int i = 0; i < g_nctrls; i++) {
        Control *c = &g_ctrls[i];
        if (c->toggle_mode && c->pressed && !prev_pressed[i]) {
            c->latched = !c->latched;
            c->dirty = true;
            visual_changed = true;
        }
        bool eff_pressed = c->toggle_mode ? c->latched : c->pressed;
        if (!c->pressed && c->active_origin) {
            c->active_origin = false;
            c->dirty = true;
        }
        if (c->kind != CTRL_AIM_ZONE &&
            (c->pressed != prev_pressed[i] ||
             c->dpad_x != prev_dx[i] || c->dpad_y != prev_dy[i] ||
             fabs(c->vis_x - prev_vx[i]) > 0.015 || fabs(c->vis_y - prev_vy[i]) > 0.015)) {
            c->dirty = true;
            visual_changed = true;
        }
        if (c->dirty && c->kind != CTRL_AIM_ZONE) visual_changed = true;

        if (c->kind == CTRL_BUTTON || c->kind == CTRL_PILL || c->kind == CTRL_KEY_RECT) {
            if (eff_pressed && c->keycode > 0) {
                if (c->keycode == BTN_LEFT) mouse_l = true;
                else if (c->keycode == BTN_RIGHT) mouse_r = true;
                else if (c->keycode == BTN_MIDDLE) mouse_m = true;
                else if (c->keycode < 256) next_kbd[c->keycode] = true;
                else {
                    int bit = pad_btn_bit(c->keycode);
                    if (bit >= 0) btn_mask |= (1U << bit);
                }
            }
            /* Pressing START while in specialized Gameplay mode opens Pause Menu -> auto-switch to Full Gamepad */
            if (c->keycode == BTN_START && !c->pressed && prev_pressed[i] &&
                g_cfg.auto_menu_layout && !g_in_menu_mode &&
                layout_supports_menu_switch() &&
                !g_cfg.preview_mode) {
                g_pause_to_menu_at = now_sec() + 0.10;
            }
        } else if (c->kind == CTRL_MOUSE_BTN) {
            if (eff_pressed) {
                if (c->keycode == BTN_RIGHT) mouse_r = true;
                else if (c->keycode == BTN_MIDDLE) mouse_m = true;
                else mouse_l = true;
            }
        } else if (c->kind == CTRL_KBD_KEY) {
            if (eff_pressed && c->keycode > 0 && c->keycode < 256) {
                next_kbd[c->keycode] = true;
            }
        } else if (c->kind == CTRL_WASD_PAD) {
            if (c->dpad_y < 0) next_kbd[KEY_W] = true;
            if (c->dpad_y > 0) next_kbd[KEY_S] = true;
            if (c->dpad_x < 0) next_kbd[KEY_A] = true;
            if (c->dpad_x > 0) next_kbd[KEY_D] = true;
        } else if (c->kind == CTRL_TRIGGER_L || c->kind == CTRL_PEDAL_BRAKE) {
            if (eff_pressed) lt = 255;
        } else if (c->kind == CTRL_TRIGGER_R || c->kind == CTRL_PEDAL_GAS) {
            if (eff_pressed) rt = 255;
        } else if (c->kind == CTRL_STICK_L) {
            if (!steer_bar_held && (fabs(c->stick_x) > 0.001 || fabs(c->stick_y) > 0.001 || (lx == 0 && ly == 0))) {
                lx = c->stick_x;
                ly = c->stick_y;
            }
        } else if (c->kind == CTRL_STICK_R) {
            if (fabs(c->stick_x) > 0.001 || fabs(c->stick_y) > 0.001) {
                rx = c->stick_x;
                ry = c->stick_y;
            }
        } else if (c->kind == CTRL_DPAD) {
            if (c->dpad_x != 0) hat_x = c->dpad_x;
            if (c->dpad_y != 0) hat_y = c->dpad_y;
        } else if (c->kind == CTRL_TRACKPAD_L || c->kind == CTRL_TRACKPAD_R) {
            TrackpadMode tm = (c->kind == CTRL_TRACKPAD_L) ? g_cfg.trackpad_l_mode : g_cfg.trackpad_r_mode;
            if (tm == TP_DPAD) {
                if (c->dpad_x != 0) hat_x = c->dpad_x;
                if (c->dpad_y != 0) hat_y = c->dpad_y;
            } else if (tm == TP_STICK_L && !steer_bar_held && c->pressed) {
                if (fabs(c->stick_x) > 0.001 || fabs(c->stick_y) > 0.001) {
                    lx = c->stick_x;
                    ly = c->stick_y;
                }
            }
        } else if (c->kind == CTRL_STEAM_GUIDE && c->pressed && !prev_pressed[i]) {
            g_chord_mode = 1;
            g_chord_until = now_sec() + 0.08;
            int bit = pad_btn_bit(BTN_MODE);
            if (bit >= 0) btn_mask |= (1U << bit);
        } else if (c->kind == CTRL_STEAM_QAM && c->pressed && !prev_pressed[i]) {
            g_chord_mode = 2;
            g_chord_until = now_sec() + 0.03;
            int bit = pad_btn_bit(BTN_MODE);
            if (bit >= 0) btn_mask |= (1U << bit);
        } else if (c->kind == CTRL_MODE_TOGGLE && c->pressed && !prev_pressed[i]) {
            g_pending_mode_toggle = true;
        } else if (c->kind == CTRL_QUICK_HIDE && c->pressed && !prev_pressed[i]) {
            g_pending_quick_hide_toggle = true;
        }
    }

    /* Mix smoothed Touch-Look / Trackpad Right-Stick aim when active */
    if (fabs(g_aim_rx) > 0.01 || fabs(g_aim_ry) > 0.01) {
        if (fabs(rx) < 0.05 && fabs(ry) < 0.05) {
            rx = g_aim_rx;
            ry = g_aim_ry;
        }
    }

    /* Crisp tap-click pulse from Steam Deck touchpads */
    if (g_tap_click_until > 0.0 && now_sec() < g_tap_click_until) {
        if (g_tap_click_btn == BTN_LEFT) mouse_l = true;
        else if (g_tap_click_btn == BTN_RIGHT) mouse_r = true;
        else if (g_tap_click_btn > 0) {
            int bit = pad_btn_bit(g_tap_click_btn);
            if (bit >= 0) btn_mask |= (1U << bit);
        }
    }
    sync_mouse_buttons(mouse_l, mouse_r, mouse_m);
    sync_kbd_keys(next_kbd);

    if (g_chord_mode == 1 || g_chord_mode == 2 || g_chord_mode == 3) {
        int bmode = pad_btn_bit(BTN_MODE);
        if (bmode >= 0) btn_mask |= (1U << bmode);
        if (g_chord_mode == 3) {
            int bs = pad_btn_bit(BTN_SOUTH);
            if (bs >= 0) btn_mask |= (1U << bs);
        }
    }

    int32_t ilx = (int32_t)(lx * 32767.0);
    int32_t ily = (int32_t)(ly * 32767.0);
    int32_t irx = (int32_t)(rx * 32767.0);
    int32_t iry = (int32_t)(ry * 32767.0);

    bool pad_changed = !g_pad_state_inited ||
                       btn_mask != g_last_btn_mask ||
                       ilx != g_last_lx || ily != g_last_ly ||
                       irx != g_last_rx || iry != g_last_ry ||
                       lt != g_last_lt || rt != g_last_rt ||
                       hat_x != g_last_hat_x || hat_y != g_last_hat_y;

    if (pad_changed) {
        for (int b = 0; b < NUM_PAD_BUTTONS; b++) {
            uint32_t cur = (btn_mask >> b) & 1U;
            uint32_t prev = (g_last_btn_mask >> b) & 1U;
            if (!g_pad_state_inited || cur != prev)
                emit_ev(g_uinput_pad, EV_KEY, (uint16_t)kPadButtons[b], (int32_t)cur);
        }
        if (!g_pad_state_inited || ilx != g_last_lx) emit_ev(g_uinput_pad, EV_ABS, ABS_X, ilx);
        if (!g_pad_state_inited || ily != g_last_ly) emit_ev(g_uinput_pad, EV_ABS, ABS_Y, ily);
        if (!g_pad_state_inited || irx != g_last_rx) emit_ev(g_uinput_pad, EV_ABS, ABS_RX, irx);
        if (!g_pad_state_inited || iry != g_last_ry) emit_ev(g_uinput_pad, EV_ABS, ABS_RY, iry);
        if (!g_pad_state_inited || lt != g_last_lt) emit_ev(g_uinput_pad, EV_ABS, ABS_Z, lt);
        if (!g_pad_state_inited || rt != g_last_rt) emit_ev(g_uinput_pad, EV_ABS, ABS_RZ, rt);
        if (!g_pad_state_inited || hat_x != g_last_hat_x) emit_ev(g_uinput_pad, EV_ABS, ABS_HAT0X, hat_x);
        if (!g_pad_state_inited || hat_y != g_last_hat_y) emit_ev(g_uinput_pad, EV_ABS, ABS_HAT0Y, hat_y);
        emit_ev(g_uinput_pad, EV_SYN, SYN_REPORT, 0);

        g_last_btn_mask = btn_mask;
        g_last_lx = ilx; g_last_ly = ily;
        g_last_rx = irx; g_last_ry = iry;
        g_last_lt = lt;  g_last_rt = rt;
        g_last_hat_x = hat_x; g_last_hat_y = hat_y;
        g_pad_state_inited = true;
        g_pad_emit_count++;
    }

    /* Track continuous RT / LT hold in Menu mode for universal Gameplay-Intent auto-switch */
    double now = now_sec();
    if (g_in_menu_mode && g_cfg.auto_menu_layout && layout_supports_menu_switch() && !g_cfg.preview_mode) {
        if (rt > 0) {
            if (g_rt_hold_start <= 0.0) g_rt_hold_start = now;
        } else {
            g_rt_hold_start = 0.0;
        }
        if (lt > 0) {
            if (g_lt_hold_start <= 0.0) g_lt_hold_start = now;
        } else {
            g_lt_hold_start = 0.0;
        }
    } else {
        g_rt_hold_start = 0.0;
        g_lt_hold_start = 0.0;
    }

    if (visual_changed) g_dirty = true;
}

static void switch_menu_to_gameplay_seamless(void) {
    if (!g_in_menu_mode || !layout_supports_menu_switch() || g_cfg.preview_mode) return;
    /* Preserve active RT/LT trigger touches across layout transition so car/weapon never stutters! */
    int keep_slots[MAX_SLOTS];
    for (int s = 0; s < MAX_SLOTS; s++) {
        keep_slots[s] = 0;
        if (g_slots[s].active && g_slots[s].owner_ctrl >= 0 && g_slots[s].owner_ctrl < g_nctrls) {
            ControlKind k = g_ctrls[g_slots[s].owner_ctrl].kind;
            if (k == CTRL_TRIGGER_R) keep_slots[s] = OWNER_LATCH_RT;
            else if (k == CTRL_TRIGGER_L) keep_slots[s] = OWNER_LATCH_LT;
        }
    }
    g_in_menu_mode = false;
    g_manual_mode_override = false;
    g_rt_hold_start = 0.0;
    g_lt_hold_start = 0.0;
    g_pause_to_menu_at = 0.0;

    for (int s = 0; s < MAX_SLOTS; s++) {
        if (keep_slots[s] != 0) {
            g_slots[s].owner_ctrl = keep_slots[s];
        } else if (g_slots[s].active) {
            if (g_slots[s].pass_down && g_uinput_ts >= 0) {
                emit_ev(g_uinput_ts, EV_ABS, ABS_MT_SLOT, s);
                emit_ev(g_uinput_ts, EV_ABS, ABS_MT_TRACKING_ID, -1);
                emit_ev(g_uinput_ts, EV_KEY, BTN_TOUCH, 0);
                emit_ev(g_uinput_ts, EV_SYN, SYN_REPORT, 0);
                g_slots[s].pass_down = false;
            }
            g_slots[s].owner_ctrl = OWNER_PASSTHROUGH;
        }
    }
    rebuild_layout();
    sync_controls_to_gamepad();
    render_frame();
}

static void handle_uinput_ff_events(void) {
    if (g_uinput_pad < 0) return;
    struct input_event ev;
    while (read(g_uinput_pad, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
        if (ev.type == EV_UINPUT) {
            if (ev.code == UI_FF_UPLOAD) {
                struct uinput_ff_upload up;
                memset(&up, 0, sizeof(up));
                up.request_id = (uint32_t)ev.value;
                if (ioctl(g_uinput_pad, UI_BEGIN_FF_UPLOAD, &up) == 0) {
                    if (up.effect.id >= 0 && up.effect.id < 16) {
                        bool nz = false;
                        if (up.effect.type == FF_RUMBLE)
                            nz = (up.effect.u.rumble.strong_magnitude > 0 ||
                                  up.effect.u.rumble.weak_magnitude > 0);
                        else
                            nz = true;
                        g_ff_nonzero[up.effect.id] = nz;
                    }
                    up.retval = 0;
                    ioctl(g_uinput_pad, UI_END_FF_UPLOAD, &up);
                }
            } else if (ev.code == UI_FF_ERASE) {
                struct uinput_ff_erase er;
                memset(&er, 0, sizeof(er));
                er.request_id = (uint32_t)ev.value;
                if (ioctl(g_uinput_pad, UI_BEGIN_FF_ERASE, &er) == 0) {
                    if (er.effect_id < 16) g_ff_nonzero[er.effect_id] = false;
                    er.retval = 0;
                    ioctl(g_uinput_pad, UI_END_FF_ERASE, &er);
                }
            }
        } else if (ev.type == EV_FF && ev.code < 16 && ev.value > 0 && g_ff_nonzero[ev.code]) {
            g_ff_rumble_count++;
            /* Non-zero controller rumble pulse while in Menu mode (cursor hidden) -> instant gameplay switch! */
            if (g_mapped && g_in_menu_mode && g_cfg.auto_menu_layout &&
                layout_supports_menu_switch() && !g_cfg.preview_mode &&
                g_x11_cursor_visible == 0) {
                switch_menu_to_gameplay_seamless();
            }
        }
    }
}

static void sync_passthrough_touches(void) {
    if (g_uinput_ts < 0) return;
    int active_pass = 0;
    int first_x = -1, first_y = -1;
    bool changed = false;

    for (int i = 0; i < MAX_SLOTS; i++) {
        TouchSlot *ts = &g_slots[i];
        bool want = ts->active && ts->owner_ctrl == OWNER_PASSTHROUGH;
        if (want) {
            active_pass++;
            int px = (int)llround(ts->sx);
            int py = (int)llround(ts->sy);
            if (px < 0) px = 0;
            if (px >= g_scr_w) px = g_scr_w - 1;
            if (py < 0) py = 0;
            if (py >= g_scr_h) py = g_scr_h - 1;
            if (first_x < 0) { first_x = px; first_y = py; }

            emit_ev(g_uinput_ts, EV_ABS, ABS_MT_SLOT, i);
            if (!ts->pass_down) {
                emit_ev(g_uinput_ts, EV_ABS, ABS_MT_TRACKING_ID, ts->tracking_id & 0xFFFF);
                ts->pass_down = true;
            }
            emit_ev(g_uinput_ts, EV_ABS, ABS_MT_POSITION_X, px);
            emit_ev(g_uinput_ts, EV_ABS, ABS_MT_POSITION_Y, py);
            changed = true;
        } else if (ts->pass_down) {
            emit_ev(g_uinput_ts, EV_ABS, ABS_MT_SLOT, i);
            emit_ev(g_uinput_ts, EV_ABS, ABS_MT_TRACKING_ID, -1);
            ts->pass_down = false;
            changed = true;
        }
    }
    if (changed) {
        emit_ev(g_uinput_ts, EV_KEY, BTN_TOUCH, active_pass > 0 ? 1 : 0);
        if (first_x >= 0) {
            emit_ev(g_uinput_ts, EV_ABS, ABS_X, first_x);
            emit_ev(g_uinput_ts, EV_ABS, ABS_Y, first_y);
        }
        emit_ev(g_uinput_ts, EV_SYN, SYN_REPORT, 0);
    }
}

static void transform_touch(TouchSlot *ts) {
    double nx = (double)(ts->raw_x - g_ts_min_x) / (double)(g_ts_max_x - g_ts_min_x);
    double ny = (double)(ts->raw_y - g_ts_min_y) / (double)(g_ts_max_y - g_ts_min_y);
    double sx_n = g_mat[0] * nx + g_mat[1] * ny + g_mat[2];
    double sy_n = g_mat[3] * nx + g_mat[4] * ny + g_mat[5];
    if (sx_n < 0.0) sx_n = 0.0;
    if (sx_n > 1.0) sx_n = 1.0;
    if (sy_n < 0.0) sy_n = 0.0;
    if (sy_n > 1.0) sy_n = 1.0;
    ts->sx = sx_n * g_scr_w;
    ts->sy = sy_n * g_scr_h;
}

/* =========================================================================
 * Interactive Full-Screen Layout Editor Touch Handler
 * ========================================================================= */
static void editor_step_bind(Control *c, int delta) {
    int total = EDIT_TRAY_ITEMS * 2;
    int cur = -1;
    bool had_default_label = false;
    for (int i = 0; i < total; i++) {
        const TrayDef *td = (i < EDIT_TRAY_ITEMS) ? &kTrayItems[i] : &kKbdTrayItems[i - EDIT_TRAY_ITEMS];
        if (td->kind == c->kind && td->keycode == c->keycode) {
            cur = i;
            if (strcmp(c->label, td->label) == 0) had_default_label = true;
            break;
        }
    }
    if (cur < 0) { cur = 0; had_default_label = true; }
    int nxt = (cur + delta + total) % total;
    const TrayDef *td = (nxt < EDIT_TRAY_ITEMS) ? &kTrayItems[nxt] : &kKbdTrayItems[nxt - EDIT_TRAY_ITEMS];
    c->kind = td->kind;
    if (had_default_label || !c->label[0]) {
        snprintf(c->label, sizeof(c->label), "%s", td->label);
    }
    c->keycode = td->keycode;
    c->has_accent = td->acc;
    c->accent_r = td->r; c->accent_g = td->g; c->accent_b = td->b;
    double sc = g_cfg.scale;
    if (sc < 0.75) sc = 0.75;
    if (sc > 1.30) sc = 1.30;
    c->rx = td->def_rx * sc;
    c->ry = td->def_ry * sc;
}

static void editor_delete_selected(void) {
    if (g_edit_sel >= 0 && g_edit_sel < g_nctrls && g_nctrls > 1) {
        for (int i = g_edit_sel; i < g_nctrls - 1; i++) g_ctrls[i] = g_ctrls[i + 1];
        g_nctrls--;
        if (g_edit_sel >= g_nctrls) g_edit_sel = g_nctrls - 1;
    }
}

static int editor_spawn_tray_item(int idx, double cx, double cy) {
    if (g_nctrls >= MAX_CONTROLS) return -1;
    double sc = g_cfg.scale;
    if (sc < 0.75) sc = 0.75;
    if (sc > 1.30) sc = 1.30;
    if (g_edit_tray_tab == 2) {
        int s = idx - EDIT_TPL_ITEMS;
        if (s < 0 || s >= EDIT_SHAPE_TPLS) return -1;
        const ShapeTplDef *st = &kShapeTemplates[s];
        int ni = add_ctrl_px(st->kind, st->label, st->keycode, cx, cy,
                             st->def_rx * sc, st->def_ry * sc, true, st->r, st->g, st->b);
        if (ni >= 0) g_ctrls[ni].custom_shape = st->shape;
        return ni;
    }
    if (idx < 0 || idx >= EDIT_TRAY_ITEMS) return -1;
    const TrayDef *td = &active_tray_defs()[idx];
    double rx = td->def_rx * sc;
    double ry = td->def_ry * sc;
    return add_ctrl_px(td->kind, td->label, td->keycode, cx, cy,
                       rx, ry, td->acc, td->r, td->g, td->b);
}

static void editor_load_template_preset(int tpl_idx) {
    if (tpl_idx == 6) {
        g_nctrls = 0;
        g_steer_l_idx = g_steer_r_idx = -1;
        add_top_bar(false);
        g_edit_sel = -1;
    } else {
        static const LayoutPreset kMap[6] = {
            LAYOUT_KBD_FPS, LAYOUT_KBD_RPG, LAYOUT_STEAMDECK,
            LAYOUT_HYBRID_FPS, LAYOUT_FLATOUT, LAYOUT_FULL
        };
        g_cfg.gameplay_layout = (tpl_idx >= 0 && tpl_idx < 6) ? kMap[tpl_idx] : LAYOUT_FULL;
        g_in_menu_mode = false;
        rebuild_layout();
        g_edit_sel = g_nctrls > 0 ? 0 : -1;
    }
    g_edit_sub = EDIT_SUB_CANVAS;
    g_edit_has_prev_rect = false;
    g_dirty = true;
    g_full_redraw = true;
}

static void editor_apply_slider(Control *c, int sl, const EditRect *r, double sx) {
    double v = (r->w > 1.0) ? ((sx - r->x) / r->w) : 0.0;
    if (v < 0.0) v = 0.0;
    if (v > 1.0) v = 1.0;
    if (sl == 0) { c->has_accent = true; c->accent_r = v; }
    else if (sl == 1) { c->has_accent = true; c->accent_g = v; }
    else if (sl == 2) { c->has_accent = true; c->accent_b = v; }
    else if (sl == 3) { c->btn_alpha = 0.20 + v * 0.80; }
    else if (sl == 4) {
        double max_sz = (c->kind == CTRL_AIM_ZONE) ? (g_win_w * 0.44) : 280.0;
        double ratio = (c->rx > 1.0) ? (c->ry / c->rx) : 1.0;
        double nrx = 30.0 + v * (max_sz - 30.0);
        bool lock_circle = is_circular_kind(c->kind) && (c->custom_shape <= 1);
        c->rx = nrx;
        c->ry = lock_circle ? nrx : (nrx * ratio);
        if (c->ry < 22.0) c->ry = 22.0;
        if (c->ry > g_scr_h * 0.45) c->ry = g_scr_h * 0.45;
    }
}

static void editor_run_menu_item(int item) {
    if (item == 0) {
        /* Copy current layout */
        g_edit_clip_count = g_nctrls;
        for (int i = 0; i < g_nctrls; i++) g_edit_clipboard[i] = g_ctrls[i];
    } else if (item == 1 && g_edit_clip_count > 0) {
        /* Paste clipboard layout */
        g_nctrls = g_edit_clip_count;
        for (int i = 0; i < g_nctrls; i++) g_ctrls[i] = g_edit_clipboard[i];
        g_edit_sel = g_nctrls > 0 ? 0 : -1;
    } else if (item >= 2 && item <= 7) {
        static const LayoutPreset kMenuPresets[6] = {
            LAYOUT_FULL, LAYOUT_STEAMDECK, LAYOUT_HYBRID_FPS,
            LAYOUT_FLATOUT, LAYOUT_KBD_FPS, LAYOUT_KBD_RPG
        };
        g_cfg.gameplay_layout = kMenuPresets[item - 2];
        g_in_menu_mode = false;
        rebuild_layout();
        g_edit_sel = g_nctrls > 0 ? 0 : -1;
    } else if (item == 8) {
        /* Clear screen (start blank with only top bar STEAM / ... / HIDE) */
        g_nctrls = 0;
        g_steer_l_idx = g_steer_r_idx = -1;
        add_top_bar(false);
        g_edit_sel = -1;
    }
    g_edit_sub = EDIT_SUB_CANVAS;
    g_edit_has_prev_rect = false;
    g_dirty = true;
    g_full_redraw = true;
}

static void editor_run_toolbar_action(int btn) {
    if (btn == 0) {
        /* + TRAY */
        g_edit_sub = (g_edit_sub == EDIT_SUB_TRAY) ? EDIT_SUB_CANVAS : EDIT_SUB_TRAY;
        g_edit_tray_item = -1;
    } else if (btn == 1) {
        /* INSPECT selected control */
        if (g_edit_sel >= 0 && g_edit_sel < g_nctrls) {
            g_edit_sub = (g_edit_sub == EDIT_SUB_INSPECTOR) ? EDIT_SUB_CANVAS : EDIT_SUB_INSPECTOR;
        }
    } else if (btn == 2) {
        /* CLONE selected control */
        if (g_edit_sel >= 0 && g_edit_sel < g_nctrls && g_nctrls < MAX_CONTROLS) {
            Control dup = g_ctrls[g_edit_sel];
            dup.cx += 75.0; dup.cy -= 55.0;
            if (dup.cx > g_win_w - dup.rx - 16.0) dup.cx = g_ctrls[g_edit_sel].cx - 75.0;
            if (dup.cy < dup.ry + 16.0) dup.cy = g_ctrls[g_edit_sel].cy + 55.0;
            dup.orig_x = dup.cx; dup.orig_y = dup.cy;
            g_ctrls[g_nctrls] = dup;
            g_edit_sel = g_nctrls++;
            g_edit_sub = EDIT_SUB_CANVAS;
        }
    } else if (btn == 3) {
        /* ... Layout Menu */
        g_edit_sub = (g_edit_sub == EDIT_SUB_MENU) ? EDIT_SUB_CANVAS : EDIT_SUB_MENU;
    } else if (btn == 4) {
        /* CANCEL */
        g_cfg.edit_mode = false;
        g_edit_sub = EDIT_SUB_CANVAS;
        g_edit_sel = -1;
        g_edit_drag_slot = -1;
        g_edit_resize_corner = -1;
        g_edit_trash_hover = false;
        g_edit_btn_pressed = -1;
        release_all_touches();
        rebuild_layout();
        apply_visibility();
        return;
    } else if (btn == 5) {
        /* SAVE */
        export_layout_file(g_edited_layout_path);
        export_layout_file(g_custom_layout_path);
        export_layout_file(g_current_layout_path);
        g_edit_saved_seq++;
        g_cfg.gameplay_layout = LAYOUT_CUSTOM;
        inspect_custom_layout_flags(g_custom_layout_path);
        g_in_menu_mode = false;
        g_cfg.edit_mode = false;
        g_edit_sub = EDIT_SUB_CANVAS;
        g_edit_sel = -1;
        g_edit_drag_slot = -1;
        g_edit_resize_corner = -1;
        g_edit_trash_hover = false;
        g_edit_btn_pressed = -1;
        release_all_touches();
        rebuild_layout();
        apply_visibility();
        return;
    }
    g_dirty = true;
    g_full_redraw = true;
}

static void handle_editor_syn_report(void) {
    EditRect btns[EDIT_BTN_COUNT];
    bool at_top = false;
    compute_editor_bar(btns, &at_top);

    /* Count active touches for 2-finger pinch-to-resize on canvas */
    int active_slots[MAX_SLOTS];
    int n_active = 0;
    for (int s = 0; s < MAX_SLOTS; s++) {
        if (g_slots[s].active) active_slots[n_active++] = s;
    }

    if (g_edit_sub == EDIT_SUB_CANVAS && n_active == 2 && g_edit_sel >= 0 && g_edit_sel < g_nctrls) {
        TouchSlot *a = &g_slots[active_slots[0]];
        TouchSlot *b = &g_slots[active_slots[1]];
        double dist = hypot(a->sx - b->sx, a->sy - b->sy);
        if (dist > 40.0) {
            Control *c = &g_ctrls[g_edit_sel];
            if (!g_edit_pinch_active) {
                g_edit_pinch_active = true;
                g_edit_pinch_d0 = dist;
                g_edit_pinch_rx0 = c->rx;
                g_edit_pinch_ry0 = c->ry;
                g_edit_drag_slot = -1;
                g_edit_resize_corner = -1;
                a->owner_ctrl = b->owner_ctrl = OWNER_EDITOR_BAR;
            } else if (g_edit_pinch_d0 > 20.0) {
                double ratio = dist / g_edit_pinch_d0;
                double max_rx = (c->kind == CTRL_AIM_ZONE) ? (g_win_w * 0.48) : (g_scr_h * 0.28);
                double max_ry = (c->kind == CTRL_AIM_ZONE) ? (g_scr_h * 0.46) : (g_scr_h * 0.28);
                double nrx = g_edit_pinch_rx0 * ratio;
                double nry = g_edit_pinch_ry0 * ratio;
                if (nrx < 28.0) nrx = 28.0;
                if (nry < 22.0) nry = 22.0;
                if (nrx > max_rx) nrx = max_rx;
                if (nry > max_ry) nry = max_ry;
                bool lock_circle = is_circular_kind(c->kind) && (c->custom_shape <= 1);
                c->rx = nrx;
                c->ry = lock_circle ? nrx : nry;
                g_dirty = true;
                return;
            }
        }
    } else {
        if (g_edit_pinch_active) {
            g_edit_pinch_active = false;
            g_dirty = true;
            g_full_redraw = true;
        }
    }

    for (int s = 0; s < MAX_SLOTS; s++) {
        TouchSlot *ts = &g_slots[s];
        if (!ts->active) {
            if (s == g_edit_drag_slot) {
                if (g_edit_trash_hover && g_edit_resize_corner < 0) {
                    editor_delete_selected();
                }
                g_edit_drag_slot = -1;
                g_edit_resize_corner = -1;
                g_edit_trash_hover = false;
                g_edit_btn_pressed = -1;
                g_dirty = true;
                g_full_redraw = true;
            }
            if (s == g_edit_tray_slot) {
                /* Quick tap inside tray -> spawn at screen center & close tray */
                if (g_edit_sub == EDIT_SUB_TRAY && g_edit_tray_item >= 0) {
                    int ni = editor_spawn_tray_item(g_edit_tray_item, g_win_w * 0.5, g_scr_h * 0.48);
                    if (ni >= 0) g_edit_sel = ni;
                    g_edit_sub = EDIT_SUB_CANVAS;
                }
                g_edit_tray_slot = -1;
                g_edit_tray_item = -1;
                g_dirty = true;
                g_full_redraw = true;
            }
            if (s == g_edit_insp_slot) {
                g_edit_insp_slot = -1;
                g_edit_insp_slider = -1;
            }
            continue;
        }

        /* --- Submode 1: Steam Link Visual Control Tray (Gamepad / Keyboard / Templates & Shapes) --- */
        if (g_edit_sub == EDIT_SUB_TRAY) {
            EditRect panel, close_btn, tabs[3], cells[EDIT_TRAY_ITEMS];
            compute_tray_geometry(&panel, &close_btn, tabs, cells);
            if (ts->owner_ctrl == OWNER_UNDECIDED) {
                ts->owner_ctrl = OWNER_EDITOR_BAR;
                if (edit_in_rect(ts->sx, ts->sy, &close_btn, 10.0) || !edit_in_rect(ts->sx, ts->sy, &panel, 0.0)) {
                    g_edit_sub = EDIT_SUB_CANVAS;
                    g_dirty = true; g_full_redraw = true;
                    break;
                }
                bool hit_tab = false;
                for (int t = 0; t < 3; t++) {
                    if (edit_in_rect(ts->sx, ts->sy, &tabs[t], 6.0)) {
                        g_edit_tray_tab = t;
                        g_edit_tray_slot = -1;
                        g_edit_tray_item = -1;
                        hit_tab = true;
                        g_dirty = true; g_full_redraw = true;
                        break;
                    }
                }
                if (hit_tab) continue;

                if (g_edit_tray_tab == 2) {
                    /* 1-tap full layout presets (0..6) */
                    bool loaded = false;
                    for (int i = 0; i < EDIT_TPL_ITEMS; i++) {
                        if (edit_in_rect(ts->sx, ts->sy, &cells[i], 4.0)) {
                            editor_load_template_preset(i);
                            loaded = true;
                            break;
                        }
                    }
                    if (loaded) break;
                    /* Drag-out or tap button shape templates (7..11) */
                    for (int i = EDIT_TPL_ITEMS; i < EDIT_TPL_ITEMS + EDIT_SHAPE_TPLS; i++) {
                        if (edit_in_rect(ts->sx, ts->sy, &cells[i], 4.0)) {
                            g_edit_tray_slot = s;
                            g_edit_tray_item = i;
                            g_dirty = true; g_full_redraw = true;
                            break;
                        }
                    }
                } else {
                    for (int i = 0; i < EDIT_TRAY_ITEMS; i++) {
                        if (edit_in_rect(ts->sx, ts->sy, &cells[i], 4.0)) {
                            g_edit_tray_slot = s;
                            g_edit_tray_item = i;
                            g_dirty = true; g_full_redraw = true;
                            break;
                        }
                    }
                }
            } else if (s == g_edit_tray_slot && g_edit_tray_item >= 0) {
                /* Steam Link Drag-Out: dragging >18px immediately minimizes tray and puts new control under finger! */
                if (hypot(ts->sx - ts->down_sx, ts->sy - ts->down_sy) > 18.0) {
                    int ni = editor_spawn_tray_item(g_edit_tray_item, ts->sx, ts->sy);
                    g_edit_tray_slot = -1;
                    g_edit_tray_item = -1;
                    g_edit_sub = EDIT_SUB_CANVAS;
                    if (ni >= 0) {
                        g_edit_sel = ni;
                        g_edit_drag_slot = s;
                        g_edit_resize_corner = -1;
                        g_edit_drag_ox = 0.0;
                        g_edit_drag_oy = 0.0;
                        g_edit_has_prev_rect = false;
                        ts->owner_ctrl = ni;
                    }
                    g_dirty = true; g_full_redraw = true;
                    break;
                }
            }
            continue;
        }

        /* --- Submode 4: Built-in Bilingual EN/RU On-Screen Keyboard (Custom Button Renaming) --- */
        if (g_edit_sub == EDIT_SUB_RENAME && g_edit_sel >= 0 && g_edit_sel < g_nctrls) {
            if (ts->owner_ctrl == OWNER_UNDECIDED) {
                ts->owner_ctrl = OWNER_EDITOR_BAR;
                EditRect panel, keys[4][12], act[5];
                compute_rename_osk(&panel, keys, act);
                Control *c = &g_ctrls[g_edit_sel];
                if (!edit_in_rect(ts->sx, ts->sy, &panel, 0.0) || edit_in_rect(ts->sx, ts->sy, &act[4], 6.0)) {
                    if (g_edit_rename_buf[0]) {
                        snprintf(c->label, sizeof(c->label), "%s", g_edit_rename_buf);
                    }
                    g_edit_sub = EDIT_SUB_INSPECTOR;
                    g_dirty = true; g_full_redraw = true;
                    break;
                }
                if (edit_in_rect(ts->sx, ts->sy, &act[0], 4.0)) {
                    g_edit_rename_ru = !g_edit_rename_ru;
                    g_dirty = true; g_full_redraw = true; continue;
                }
                if (edit_in_rect(ts->sx, ts->sy, &act[1], 4.0)) {
                    osk_append_utf8(g_edit_rename_buf, sizeof(g_edit_rename_buf), " ");
                    g_dirty = true; g_full_redraw = true; continue;
                }
                if (edit_in_rect(ts->sx, ts->sy, &act[2], 4.0)) {
                    osk_backspace_utf8(g_edit_rename_buf);
                    g_dirty = true; g_full_redraw = true; continue;
                }
                if (edit_in_rect(ts->sx, ts->sy, &act[3], 4.0)) {
                    g_edit_rename_buf[0] = '\0';
                    g_dirty = true; g_full_redraw = true; continue;
                }
                const char *(*rows)[12] = g_edit_rename_ru ? kOskRowsRu : kOskRowsEn;
                for (int r = 0; r < 4; r++) {
                    for (int col = 0; col < 12; col++) {
                        if (edit_in_rect(ts->sx, ts->sy, &keys[r][col], 3.0)) {
                            osk_append_utf8(g_edit_rename_buf, sizeof(g_edit_rename_buf), rows[r][col]);
                            g_dirty = true; g_full_redraw = true;
                            r = 4; break;
                        }
                    }
                }
            }
            continue;
        }

        /* --- Submode 2: Steam Link Per-Button Inspector & RGBA Picker --- */
        if (g_edit_sub == EDIT_SUB_INSPECTOR && g_edit_sel >= 0 && g_edit_sel < g_nctrls) {
            InspGeom ig;
            compute_inspector_geometry(&ig);
            Control *c = &g_ctrls[g_edit_sel];
            if (ts->owner_ctrl == OWNER_UNDECIDED) {
                ts->owner_ctrl = OWNER_EDITOR_BAR;
                if (edit_in_rect(ts->sx, ts->sy, &ig.close_btn, 10.0) ||
                    edit_in_rect(ts->sx, ts->sy, &ig.done_btn, 6.0) ||
                    !edit_in_rect(ts->sx, ts->sy, &ig.panel, 0.0)) {
                    g_edit_sub = EDIT_SUB_CANVAS;
                    g_dirty = true; g_full_redraw = true;
                    break;
                }
                if (edit_in_rect(ts->sx, ts->sy, &ig.del_btn, 4.0)) {
                    editor_delete_selected();
                    g_edit_sub = EDIT_SUB_CANVAS;
                    g_dirty = true; g_full_redraw = true;
                    break;
                }
                if (edit_in_rect(ts->sx, ts->sy, &ig.reset_btn, 4.0)) {
                    c->has_accent = false; c->btn_alpha = 0.0; c->custom_shape = 0; c->toggle_mode = false;
                    g_dirty = true; g_full_redraw = true;
                    continue;
                }
                if (edit_in_rect(ts->sx, ts->sy, &ig.rename_btn, 6.0)) {
                    snprintf(g_edit_rename_buf, sizeof(g_edit_rename_buf), "%s", c->label);
                    g_edit_rename_ru = g_cfg.lang_ru;
                    g_edit_sub = EDIT_SUB_RENAME;
                    g_dirty = true; g_full_redraw = true;
                    break;
                }
                if (edit_in_rect(ts->sx, ts->sy, &ig.bind_prev, 6.0)) {
                    editor_step_bind(c, -1); g_dirty = true; g_full_redraw = true; continue;
                }
                if (edit_in_rect(ts->sx, ts->sy, &ig.bind_next, 6.0)) {
                    editor_step_bind(c, +1); g_dirty = true; g_full_redraw = true; continue;
                }
                if (edit_in_rect(ts->sx, ts->sy, &ig.shape_btn, 4.0)) {
                    c->custom_shape = (c->custom_shape + 1) % 6; g_dirty = true; g_full_redraw = true; continue;
                }
                if (edit_in_rect(ts->sx, ts->sy, &ig.toggle_btn, 4.0)) {
                    c->toggle_mode = !c->toggle_mode; g_dirty = true; g_full_redraw = true; continue;
                }
                bool hit_sw = false;
                for (int k = 0; k < 8; k++) {
                    if (edit_in_rect(ts->sx, ts->sy, &ig.swatches[k], 4.0)) {
                        c->has_accent = (kEditSwatches[k][0] > 0.5);
                        c->accent_r = kEditSwatches[k][1];
                        c->accent_g = kEditSwatches[k][2];
                        c->accent_b = kEditSwatches[k][3];
                        hit_sw = true; g_dirty = true; g_full_redraw = true;
                        break;
                    }
                }
                if (hit_sw) continue;
                for (int sl = 0; sl < 5; sl++) {
                    if (edit_in_rect(ts->sx, ts->sy, &ig.sliders[sl], 18.0)) {
                        g_edit_insp_slot = s;
                        g_edit_insp_slider = sl;
                        editor_apply_slider(c, sl, &ig.sliders[sl], ts->sx);
                        g_dirty = true; g_full_redraw = true;
                        break;
                    }
                }
            } else if (s == g_edit_insp_slot && g_edit_insp_slider >= 0 && g_edit_insp_slider < 5) {
                editor_apply_slider(c, g_edit_insp_slider, &ig.sliders[g_edit_insp_slider], ts->sx);
                g_dirty = true; g_full_redraw = true;
            }
            continue;
        }

        /* --- Submode 3: Steam Link '...' Layout Menu --- */
        if (g_edit_sub == EDIT_SUB_MENU) {
            if (ts->owner_ctrl == OWNER_UNDECIDED) {
                ts->owner_ctrl = OWNER_EDITOR_BAR;
                EditRect box, items[EDIT_MENU_ITEMS];
                compute_menu_geometry(at_top, &btns[3], &box, items);
                bool hit = false;
                for (int i = 0; i < EDIT_MENU_ITEMS; i++) {
                    if (edit_in_rect(ts->sx, ts->sy, &items[i], 4.0)) {
                        editor_run_menu_item(i);
                        hit = true;
                        break;
                    }
                }
                if (!hit) {
                    g_edit_sub = EDIT_SUB_CANVAS;
                    g_dirty = true; g_full_redraw = true;
                }
                break;
            }
            continue;
        }

        /* --- Submode 0: Direct Canvas Move, Corner Resize & Drag-to-Trash (60 FPS dirty-rect) --- */
        if (ts->owner_ctrl == OWNER_UNDECIDED) {
            /* 1. Dock toolbar buttons */
            int hit_btn = -1;
            for (int b = 0; b < EDIT_BTN_COUNT; b++) {
                if (edit_in_rect(ts->sx, ts->sy, &btns[b], 6.0)) { hit_btn = b; break; }
            }
            if (hit_btn >= 0) {
                ts->owner_ctrl = OWNER_EDITOR_BAR;
                g_edit_btn_pressed = hit_btn;
                editor_run_toolbar_action(hit_btn);
                return;
            }
            /* 2. Corner resize handles on currently selected control */
            if (g_edit_sel >= 0 && g_edit_sel < g_nctrls) {
                Control *c = &g_ctrls[g_edit_sel];
                double x = c->cx - c->rx - 10.0, y = c->cy - c->ry - 10.0;
                double w = (c->rx + 10.0) * 2.0, h = (c->ry + 10.0) * 2.0;
                double corners[4][2] = {{x, y}, {x + w, y}, {x, y + h}, {x + w, y + h}};
                int hit_c = -1;
                for (int k = 0; k < 4; k++) {
                    if (hypot(ts->sx - corners[k][0], ts->sy - corners[k][1]) <= 36.0) {
                        hit_c = k; break;
                    }
                }
                if (hit_c >= 0) {
                    ts->owner_ctrl = g_edit_sel;
                    g_edit_drag_slot = s;
                    g_edit_resize_corner = hit_c;
                    editor_sel_bbox(c, &g_edit_prev_x, &g_edit_prev_y, &g_edit_prev_w, &g_edit_prev_h);
                    g_edit_has_prev_rect = true;
                    g_dirty = true; g_full_redraw = true;
                    continue;
                }
            }
            /* 3. Select & drag control */
            int ci = hit_test_control(ts->sx, ts->sy);
            if (ci >= 0 && ci < g_nctrls) {
                ts->owner_ctrl = ci;
                g_edit_sel = ci;
                g_edit_drag_slot = s;
                g_edit_resize_corner = -1;
                g_edit_drag_ox = g_ctrls[ci].cx - ts->sx;
                g_edit_drag_oy = g_ctrls[ci].cy - ts->sy;
                editor_sel_bbox(&g_ctrls[ci], &g_edit_prev_x, &g_edit_prev_y, &g_edit_prev_w, &g_edit_prev_h);
                g_edit_has_prev_rect = true;
                g_dirty = true; g_full_redraw = true;
            } else {
                ts->owner_ctrl = OWNER_PASSTHROUGH;
                g_edit_sel = -1;
                g_edit_has_prev_rect = false;
                g_dirty = true; g_full_redraw = true;
            }
        } else if (s == g_edit_drag_slot && g_edit_sel >= 0 && g_edit_sel < g_nctrls) {
            Control *c = &g_ctrls[g_edit_sel];
            if (g_edit_resize_corner >= 0) {
                /* Direct corner-handle drag resize (fast dirty-rect path!) */
                double max_rx = (c->kind == CTRL_AIM_ZONE) ? (g_win_w * 0.48) : (g_scr_h * 0.28);
                double max_ry = (c->kind == CTRL_AIM_ZONE) ? (g_scr_h * 0.46) : (g_scr_h * 0.28);
                double nrx = fabs(ts->sx - c->cx) - 8.0;
                double nry = fabs(ts->sy - c->cy) - 8.0;
                bool lock_circle = is_circular_kind(c->kind) && (c->custom_shape <= 1);
                if (lock_circle) {
                    double r = hypot(ts->sx - c->cx, ts->sy - c->cy) * 0.7071 - 8.0;
                    if (r < 28.0) r = 28.0;
                    if (r > max_rx) r = max_rx;
                    c->rx = c->ry = r;
                } else {
                    if (nrx < 28.0) nrx = 28.0;
                    if (nry < 22.0) nry = 22.0;
                    if (nrx > max_rx) nrx = max_rx;
                    if (nry > max_ry) nry = max_ry;
                    c->rx = nrx; c->ry = nry;
                }
                g_dirty = true;
            } else {
                /* Smooth 1:1 finger tracking + gentle magnetic snap (6px) + Drag-to-Trash check */
                double nx = round(ts->sx + g_edit_drag_ox);
                double ny = round(ts->sy + g_edit_drag_oy);
                if (fabs(nx - (double)g_win_w * 0.5) < 6.0) nx = round((double)g_win_w * 0.5);
                if (fabs(ny - (double)g_scr_h * 0.5) < 6.0) ny = round((double)g_scr_h * 0.5);
                for (int j = 0; j < g_nctrls; j++) {
                    if (j == g_edit_sel) continue;
                    if (fabs(nx - g_ctrls[j].cx) < 6.0) nx = g_ctrls[j].cx;
                    if (fabs(ny - g_ctrls[j].cy) < 6.0) ny = g_ctrls[j].cy;
                }
                double min_x = c->rx * 0.5 + 8.0, max_x = g_win_w - c->rx * 0.5 - 8.0;
                double min_y = c->ry * 0.5 + 8.0, max_y = g_scr_h - c->ry * 0.5 - 8.0;
                if (nx < min_x) nx = min_x;
                if (nx > max_x) nx = max_x;
                if (ny < min_y) ny = min_y;
                if (ny > max_y) ny = max_y;

                bool prev_top = (c->cy > (double)g_scr_h * 0.66);
                bool next_top = (ny > (double)g_scr_h * 0.66);
                EditRect tr = compute_trash_rect(next_top);
                bool th = (g_nctrls > 1) && edit_in_rect(ts->sx, ts->sy, &tr, 14.0);
                if (fabs(nx - c->cx) >= 1.0 || fabs(ny - c->cy) >= 1.0 || th != g_edit_trash_hover) {
                    c->cx = c->orig_x = nx;
                    c->cy = c->orig_y = ny;
                    bool chrome_changed = (th != g_edit_trash_hover) || (prev_top != next_top);
                    g_edit_trash_hover = th;
                    g_dirty = true;
                    if (chrome_changed) g_full_redraw = true;
                }
            }
        }
    }
    if (n_active == 0 && g_edit_btn_pressed >= 0) {
        g_edit_btn_pressed = -1;
        g_dirty = true; g_full_redraw = true;
    }
    /* NOTE: Intentionally NO synchronous render_frame() here!
     * Main loop renders smoothly at 60 Hz via fast dirty-rect blitting after draining all EV_SYN. */
}

static void handle_touchscreen_events(void) {
    if (g_ts_fd < 0) return;
    struct input_event evs[64];

    for (;;) {
        ssize_t n = read(g_ts_fd, evs, sizeof(evs));
        if (n <= 0) {
            if (n < 0 && (errno == EAGAIN || errno == EINTR)) break;
            close_touchscreen();
            break;
        }
        /* CRITICAL: When overlay is hidden (e.g. Steam Menu / Decky QAM open) or not grabbing
         * (preview mode), drain evdev silently and NEVER synthesize gamepad/mouse/kbd presses! */
        if (!g_mapped || !g_ts_grabbed) continue;
        int count = (int)(n / (ssize_t)sizeof(struct input_event));
        double now = now_sec();
        for (int i = 0; i < count; i++) {
            struct input_event *e = &evs[i];
            if (e->type == EV_ABS) {
                if (e->code == ABS_MT_SLOT) {
                    if (e->value >= 0 && e->value < MAX_SLOTS) g_cur_slot = e->value;
                } else if (e->code == ABS_MT_TRACKING_ID) {
                    TouchSlot *ts = &g_slots[g_cur_slot];
                    if (e->value >= 0) {
                        ts->active = true;
                        ts->tracking_id = e->value;
                        ts->owner_ctrl = OWNER_UNDECIDED;
                        ts->down_ts = now;
                        ts->prev_ts = now;
                        ts->move_dist = 0.0;
                        ts->scroll_acc = 0.0;
                    } else {
                        /* Check for short tap-to-click on Steam Deck Trackpads before clearing */
                        if (!g_cfg.edit_mode && ts->owner_ctrl >= 0 && ts->owner_ctrl < g_nctrls) {
                            ControlKind ck = g_ctrls[ts->owner_ctrl].kind;
                            if (ck == CTRL_TRACKPAD_L || ck == CTRL_TRACKPAD_R) {
                                double held = now - ts->down_ts;
                                if (held > 0.01 && held < 0.22 && ts->move_dist < 22.0) {
                                    TrackpadMode tm = (ck == CTRL_TRACKPAD_L) ? g_cfg.trackpad_l_mode : g_cfg.trackpad_r_mode;
                                    g_tap_click_btn = (tm == TP_MOUSE) ? BTN_LEFT :
                                                      (ck == CTRL_TRACKPAD_L ? BTN_THUMBL : BTN_THUMBR);
                                    g_tap_click_until = now + 0.065;
                                }
                                if ((ck == CTRL_TRACKPAD_R && g_cfg.trackpad_r_mode == TP_STICK_R) ||
                                    (ck == CTRL_TRACKPAD_L && g_cfg.trackpad_l_mode == TP_STICK_R)) {
                                    g_aim_rx = 0.0; g_aim_ry = 0.0;
                                }
                            } else if (ck == CTRL_AIM_ZONE) {
                                g_aim_rx = 0.0;
                                g_aim_ry = 0.0;
                            }
                        }
                        ts->active = false;
                        ts->owner_ctrl = OWNER_PASSTHROUGH;
                    }
                } else if (e->code == ABS_MT_POSITION_X) {
                    g_slots[g_cur_slot].raw_x = e->value;
                } else if (e->code == ABS_MT_POSITION_Y) {
                    g_slots[g_cur_slot].raw_y = e->value;
                }
            } else if (e->type == EV_SYN && e->code == SYN_DROPPED) {
                sync_kernel_mt_slots();
            } else if (e->type == EV_SYN && e->code == SYN_REPORT) {
                for (int s = 0; s < MAX_SLOTS; s++) {
                    TouchSlot *ts = &g_slots[s];
                    if (!ts->active) continue;
                    bool fresh = (ts->owner_ctrl == OWNER_UNDECIDED);
                    transform_touch(ts);
                    if (fresh) {
                        ts->down_sx = ts->prev_sx = ts->sx;
                        ts->down_sy = ts->prev_sy = ts->sy;
                        ts->prev_ts = now;
                        if (!g_cfg.edit_mode) {
                            ts->owner_ctrl = hit_test_control(ts->sx, ts->sy);
                            if (ts->owner_ctrl >= 0 || ts->owner_ctrl == OWNER_STEER_BAR)
                                g_touch_hit_count++;
                        }
                    } else if (!g_cfg.edit_mode) {
                        double dx = ts->sx - ts->prev_sx;
                        double dy = ts->sy - ts->prev_sy;
                        double dt = now - ts->prev_ts;
                        if (dt < 0.002) dt = 0.002;
                        if (dt > 0.08) dt = 0.08;
                        ts->move_dist += hypot(dx, dy);
                        ts->prev_sx = ts->sx;
                        ts->prev_sy = ts->sy;
                        ts->prev_ts = now;

                        /* Relative motion for Trackpads & Mobile FPS Touch Aim Zone */
                        if (ts->owner_ctrl >= 0 && ts->owner_ctrl < g_nctrls && (fabs(dx) > 0.05 || fabs(dy) > 0.05)) {
                            ControlKind ck = g_ctrls[ts->owner_ctrl].kind;
                            double sens = g_cfg.aim_sensitivity;
                            if (sens < 0.25) sens = 0.25;
                            if (sens > 3.0) sens = 3.0;

                            bool want_mouse = false;
                            bool want_rstick = false;
                            bool want_scroll = false;

                            if (ck == CTRL_AIM_ZONE) {
                                want_mouse = (g_cfg.aim_mode == AIM_MOUSE);
                                want_rstick = (g_cfg.aim_mode == AIM_STICK);
                            } else if (ck == CTRL_TRACKPAD_L || ck == CTRL_TRACKPAD_R) {
                                TrackpadMode tm = (ck == CTRL_TRACKPAD_L) ? g_cfg.trackpad_l_mode : g_cfg.trackpad_r_mode;
                                want_mouse = (tm == TP_MOUSE);
                                want_rstick = (tm == TP_STICK_R);
                                want_scroll = (tm == TP_SCROLL);
                            }

                            if (want_mouse) {
                                emit_mouse_rel(dx * 1.15 * sens, dy * 1.15 * sens, 0);
                            } else if (want_rstick) {
                                /* Velocity-mapped smooth right-stick camera look */
                                double vx = (dx / dt) * sens / ((double)g_scr_h * 0.95);
                                double vy = (dy / dt) * sens / ((double)g_scr_h * 0.95);
                                double mag = hypot(vx, vy);
                                if (mag > 0.001) {
                                    double shaped = pow(mag > 1.0 ? 1.0 : mag, 0.82);
                                    double tx = (vx / mag) * shaped;
                                    double ty = (vy / mag) * shaped;
                                    g_aim_rx = g_aim_rx * 0.35 + tx * 0.65;
                                    g_aim_ry = g_aim_ry * 0.35 + ty * 0.65;
                                    g_aim_last_ts = now;
                                }
                            } else if (want_scroll) {
                                ts->scroll_acc += dy;
                                int ticks = (int)(ts->scroll_acc / 36.0);
                                if (ticks != 0) {
                                    ts->scroll_acc -= (double)ticks * 36.0;
                                    emit_mouse_rel(0, 0, -ticks);
                                }
                            }
                        }
                    }
                }
                if (g_cfg.edit_mode) {
                    handle_editor_syn_report();
                } else if (g_mapped) {
                    sync_controls_to_gamepad();
                    sync_passthrough_touches();
                    if (g_pending_quick_hide_toggle) {
                        g_pending_quick_hide_toggle = false;
                        g_quick_hidden = !g_quick_hidden;
                        swallow_active_touches_and_reset_pad();
                        g_dirty = true;
                        g_full_redraw = true;
                        render_frame();
                    }
                    if (g_pending_mode_toggle) {
                        g_pending_mode_toggle = false;
                        g_in_menu_mode = !g_in_menu_mode;
                        g_manual_mode_override = true;
                        release_all_touches();
                        rebuild_layout();
                        render_frame();
                    }
                }
            }
        }
    }
}

static bool step_stick_springs(double dt) {
    bool animating = false;
    /* Exact closed-form critically damped spring: unconditionally stable for ANY dt! */
    const double omega = 22.0;
    double e = exp(-omega * dt);
    double orig_e = exp(-24.0 * dt);

    for (int i = 0; i < g_nctrls; i++) {
        Control *c = &g_ctrls[i];
        if ((c->kind != CTRL_STICK_L && c->kind != CTRL_STICK_R) || c->pressed)
            continue;

        if (!isfinite(c->vis_x) || !isfinite(c->vis_y) ||
            !isfinite(c->vis_vx) || !isfinite(c->vis_vy)) {
            c->vis_x = c->vis_y = c->vis_vx = c->vis_vy = 0.0;
            c->orig_x = c->cx;
            c->orig_y = c->cy;
            c->dirty = true;
            g_dirty = true;
            continue;
        }

        double odx = c->orig_x - c->cx;
        double ody = c->orig_y - c->cy;
        bool moving_knob = (fabs(c->vis_x) > 0.005 || fabs(c->vis_y) > 0.005 ||
                            fabs(c->vis_vx) > 0.02 || fabs(c->vis_vy) > 0.02);
        bool moving_orig = (fabs(odx) > 0.5 || fabs(ody) > 0.5);

        if (moving_knob || moving_orig) {
            double jx = c->vis_vx + omega * c->vis_x;
            double jy = c->vis_vy + omega * c->vis_y;
            c->vis_x = (c->vis_x + jx * dt) * e;
            c->vis_y = (c->vis_y + jy * dt) * e;
            c->vis_vx = (c->vis_vx - omega * jx * dt) * e;
            c->vis_vy = (c->vis_vy - omega * jy * dt) * e;

            if (c->vis_x > 1.0) c->vis_x = 1.0;
            if (c->vis_x < -1.0) c->vis_x = -1.0;
            if (c->vis_y > 1.0) c->vis_y = 1.0;
            if (c->vis_y < -1.0) c->vis_y = -1.0;

            c->orig_x = c->cx + odx * orig_e;
            c->orig_y = c->cy + ody * orig_e;

            if (fabs(c->vis_x) <= 0.005 && fabs(c->vis_y) <= 0.005 &&
                fabs(c->vis_vx) <= 0.02 && fabs(c->vis_vy) <= 0.02) {
                c->vis_x = c->vis_y = c->vis_vx = c->vis_vy = 0.0;
            }
            if (fabs(c->orig_x - c->cx) <= 0.5 && fabs(c->orig_y - c->cy) <= 0.5) {
                c->orig_x = c->cx;
                c->orig_y = c->cy;
            }

            c->dirty = true;
            g_dirty = true;
            if (c->vis_x != 0.0 || c->vis_y != 0.0 || c->orig_x != c->cx || c->orig_y != c->cy)
                animating = true;
        }
    }
    return animating;
}

/* =========================================================================
 * Control Socket IPC (Line-based KEY=VALUE commands from Decky main.py)
 * ========================================================================= */
static const char *layout_to_str(LayoutPreset l) {
    switch (l) {
        case LAYOUT_FLATOUT:    return "flatout";
        case LAYOUT_RACING:     return "racing";
        case LAYOUT_COMPACT:    return "compact";
        case LAYOUT_SHOOTER:    return "shooter";
        case LAYOUT_STEAMDECK:  return "steamdeck";
        case LAYOUT_HYBRID_FPS: return "hybrid_fps";
        case LAYOUT_KBD_FPS:    return "kbd_fps";
        case LAYOUT_KBD_RPG:    return "kbd_rpg";
        case LAYOUT_CUSTOM:     return "custom";
        default:                return "full";
    }
}

static const char *tp_mode_to_str(TrackpadMode m) {
    switch (m) {
        case TP_MOUSE:   return "mouse";
        case TP_STICK_R: return "stick_r";
        case TP_STICK_L: return "stick_l";
        case TP_SCROLL:  return "scroll";
        default:         return "dpad";
    }
}

static TrackpadMode str_to_tp_mode(const char *s, TrackpadMode def) {
    if (strcmp(s, "mouse") == 0)   return TP_MOUSE;
    if (strcmp(s, "stick_r") == 0) return TP_STICK_R;
    if (strcmp(s, "stick_l") == 0) return TP_STICK_L;
    if (strcmp(s, "scroll") == 0)  return TP_SCROLL;
    if (strcmp(s, "dpad") == 0)    return TP_DPAD;
    return def;
}

static void send_status(int cfd) {
    bool want_show = false, want_pad = false;
    const char *reason = compute_visibility(&want_show, &want_pad);

    char resp[1408];
    int len = snprintf(resp, sizeof(resp),
        "{\"visible\":%s,\"reason\":\"%s\",\"enabled\":%s,\"auto_hide_gamepad\":%s,"
        "\"floating_stick\":%s,\"auto_menu_layout\":%s,\"in_menu_mode\":%s,\"quick_hidden\":%s,"
        "\"preview\":%s,\"edit_mode\":%s,\"edit_saved_seq\":%u,\"game_hidden\":%s,"
        "\"layout\":\"%s\",\"gameplay_layout\":\"%s\",\"opacity\":%.2f,\"scale\":%.2f,"
        "\"aim_mode\":\"%s\",\"aim_sensitivity\":%.2f,"
        "\"trackpad_l_mode\":\"%s\",\"trackpad_r_mode\":\"%s\","
        "\"physical_gamepads\":%d,\"gamepad_name\":\"%s\","
        "\"x11_focused_app\":%u,\"cursor_visible\":%u,\"screen_w\":%d,\"screen_h\":%d,"
        "\"pad_connected\":%s,\"touch_hits\":%llu,\"pad_emits\":%llu,\"ff_rumbles\":%llu}\n",
        g_mapped ? "true" : "false", reason,
        g_cfg.enabled ? "true" : "false",
        g_cfg.auto_hide_gamepad ? "true" : "false",
        g_cfg.floating_stick ? "true" : "false",
        g_cfg.auto_menu_layout ? "true" : "false",
        g_in_menu_mode ? "true" : "false",
        g_quick_hidden ? "true" : "false",
        g_cfg.preview_mode ? "true" : "false",
        g_cfg.edit_mode ? "true" : "false",
        g_edit_saved_seq,
        g_cfg.game_hidden ? "true" : "false",
        layout_to_str(g_cfg.active_layout), layout_to_str(g_cfg.gameplay_layout),
        g_cfg.opacity, g_cfg.scale,
        g_cfg.aim_mode == AIM_MOUSE ? "mouse" : "stick", g_cfg.aim_sensitivity,
        tp_mode_to_str(g_cfg.trackpad_l_mode), tp_mode_to_str(g_cfg.trackpad_r_mode),
        g_phys_gamepad_count, g_phys_gamepad_name,
        g_x11_focused_app, g_x11_cursor_visible, g_scr_w, g_scr_h,
        g_uinput_pad >= 0 ? "true" : "false",
        (unsigned long long)g_touch_hit_count,
        (unsigned long long)g_pad_emit_count,
        (unsigned long long)g_ff_rumble_count);
    ssize_t r = write(cfd, resp, (size_t)len);
    (void)r;
}

static void handle_ipc_client(int cfd) {
    struct timeval tv = { .tv_sec = 0, .tv_usec = 500000 };
    setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    char buf[1024];
    ssize_t n = read(cfd, buf, sizeof(buf) - 1);
    if (n <= 0) { close(cfd); return; }
    buf[n] = '\0';

    bool layout_changed = false;
    bool full_redraw = false;
    bool appid_changed = false;
    char *saveptr = NULL;
    for (char *line = strtok_r(buf, "\r\n", &saveptr); line;
         line = strtok_r(NULL, "\r\n", &saveptr)) {
        if (strcmp(line, "STATUS") == 0) continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *k = line;
        const char *v = eq + 1;
        if (strcmp(k, "enabled") == 0) g_cfg.enabled = (atoi(v) != 0);
        else if (strcmp(k, "auto_hide_gamepad") == 0) g_cfg.auto_hide_gamepad = (atoi(v) != 0);
        else if (strcmp(k, "floating_stick") == 0) g_cfg.floating_stick = (atoi(v) != 0);
        else if (strcmp(k, "auto_menu_layout") == 0) {
            bool nm = (atoi(v) != 0);
            if (nm != g_cfg.auto_menu_layout) {
                g_cfg.auto_menu_layout = nm;
                if (!nm && g_in_menu_mode) {
                    g_in_menu_mode = false;
                    layout_changed = true;
                }
            }
        } else if (strcmp(k, "menu_mode") == 0) {
            bool want_menu = (atoi(v) != 0);
            if (want_menu != g_in_menu_mode) {
                g_in_menu_mode = want_menu;
                g_manual_mode_override = true;
                layout_changed = true;
            }
        } else if (strcmp(k, "preview") == 0) g_cfg.preview_mode = (atoi(v) != 0);
        else if (strcmp(k, "edit_mode") == 0) {
            bool ne = (atoi(v) != 0);
            if (ne != g_cfg.edit_mode) {
                g_cfg.edit_mode = ne;
                g_edit_sub = EDIT_SUB_CANVAS;
                g_edit_sel = ne && g_nctrls > 0 ? 0 : -1;
                g_edit_drag_slot = -1;
                g_edit_resize_corner = -1;
                g_edit_trash_hover = false;
                g_edit_pinch_active = false;
                g_edit_tray_slot = -1;
                g_edit_tray_item = -1;
                g_edit_insp_slider = -1;
                g_edit_insp_slot = -1;
                g_edit_btn_pressed = -1;
                if (ne) {
                    g_in_menu_mode = false;
                    layout_changed = true;
                }
                full_redraw = true;
            }
        } else if (strcmp(k, "aim_mode") == 0) {
            AimMode na = (strcmp(v, "mouse") == 0) ? AIM_MOUSE : AIM_STICK;
            if (na != g_cfg.aim_mode) { g_cfg.aim_mode = na; full_redraw = true; }
        } else if (strcmp(k, "aim_sensitivity") == 0) {
            double s = atof(v);
            if (s >= 0.25 && s <= 3.0) g_cfg.aim_sensitivity = s;
        } else if (strcmp(k, "trackpad_l_mode") == 0) {
            TrackpadMode m = str_to_tp_mode(v, g_cfg.trackpad_l_mode);
            if (m != g_cfg.trackpad_l_mode) { g_cfg.trackpad_l_mode = m; full_redraw = true; }
        } else if (strcmp(k, "trackpad_r_mode") == 0) {
            TrackpadMode m = str_to_tp_mode(v, g_cfg.trackpad_r_mode);
            if (m != g_cfg.trackpad_r_mode) { g_cfg.trackpad_r_mode = m; full_redraw = true; }
        } else if (strcmp(k, "reload_custom") == 0) {
            if (atoi(v) != 0) {
                inspect_custom_layout_flags(g_custom_layout_path);
                layout_changed = true;
            }
        } else if (strcmp(k, "export_current") == 0) {
            if (atoi(v) != 0) export_layout_file(g_current_layout_path);
        } else if (strcmp(k, "game_hidden") == 0) g_cfg.game_hidden = (atoi(v) != 0);
        else if (strcmp(k, "steam_menu_open") == 0) g_cfg.steam_menu_open = (atoi(v) != 0);
        else if (strcmp(k, "quick_hide") == 0) {
            bool nq = (atoi(v) != 0);
            if (nq != g_quick_hidden) {
                g_quick_hidden = nq;
                swallow_active_touches_and_reset_pad();
                full_redraw = true;
            }
        }
        else if (strcmp(k, "has_game") == 0) g_cfg.decky_has_game = (atoi(v) != 0);
        else if (strcmp(k, "appid") == 0) {
            if (strcmp(g_cfg.active_appid, v) != 0) {
                snprintf(g_cfg.active_appid, sizeof(g_cfg.active_appid), "%s", v);
                appid_changed = true;
            }
        } else if (strcmp(k, "lang_ru") == 0) {
            bool nr = (atoi(v) != 0);
            if (nr != g_cfg.lang_ru) { g_cfg.lang_ru = nr; layout_changed = true; }
        } else if (strcmp(k, "opacity") == 0) {
            double o = atof(v);
            if (o >= 0.20 && o <= 0.92 && fabs(o - g_cfg.opacity) > 0.005) {
                g_cfg.opacity = o;
                g_dirty = true;
                full_redraw = true;
            }
        } else if (strcmp(k, "scale") == 0) {
            double s = atof(v);
            if (s >= 0.75 && s <= 1.30 && fabs(s - g_cfg.scale) > 0.005) {
                g_cfg.scale = s;
                layout_changed = true;
            }
        } else if (strcmp(k, "layout") == 0) {
            LayoutPreset nl = LAYOUT_FULL;
            if (strcmp(v, "flatout") == 0) nl = LAYOUT_FLATOUT;
            else if (strcmp(v, "racing") == 0) nl = LAYOUT_RACING;
            else if (strcmp(v, "compact") == 0) nl = LAYOUT_COMPACT;
            else if (strcmp(v, "shooter") == 0) nl = LAYOUT_SHOOTER;
            else if (strcmp(v, "steamdeck") == 0) nl = LAYOUT_STEAMDECK;
            else if (strcmp(v, "hybrid_fps") == 0) nl = LAYOUT_HYBRID_FPS;
            else if (strcmp(v, "kbd_fps") == 0) nl = LAYOUT_KBD_FPS;
            else if (strcmp(v, "kbd_rpg") == 0) nl = LAYOUT_KBD_RPG;
            else if (strcmp(v, "custom") == 0) nl = LAYOUT_CUSTOM;
            if (nl != g_cfg.gameplay_layout) {
                g_cfg.gameplay_layout = nl;
                if (nl == LAYOUT_CUSTOM) inspect_custom_layout_flags(g_custom_layout_path);
                if (!layout_supports_menu_switch())
                    g_in_menu_mode = false;
                layout_changed = true;
            }
        }
    }

    if (g_cfg.gameplay_layout == LAYOUT_CUSTOM) {
        inspect_custom_layout_flags(g_custom_layout_path);
    }

    if (appid_changed && !g_cfg.edit_mode) {
        g_manual_mode_override = false;
        g_quick_hidden = false;
        /* When a game with a specialized gameplay layout launches, start in standard Menu gamepad */
        if (g_cfg.auto_menu_layout &&
            layout_supports_menu_switch() &&
            g_cfg.active_appid[0] != '\0')
            g_in_menu_mode = true;
        else
            g_in_menu_mode = false;
        layout_changed = true;
    }

    if (layout_changed) {
        release_all_touches();
        rebuild_layout();
    } else if (full_redraw) {
        g_full_redraw = true;
    }
    scan_physical_gamepads();
    apply_visibility();
    if (g_mapped && g_dirty) render_frame();
    send_status(cfd);
    close(cfd);
}

static bool init_ipc_socket(void) {
    unlink(g_sock_path);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", g_sock_path);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(fd, 8) < 0) {
        close(fd);
        return false;
    }
    chmod(g_sock_path, 0666);
    struct stat st;
    if (stat(g_sock_path, &st) == 0) g_sock_ino = st.st_ino;
    g_sock_fd = fd;
    return true;
}

/* =========================================================================
 * Main Loop
 * ========================================================================= */
int main(int argc, char **argv) {
    if (argc >= 2 && argv[1][0] == '/')
        g_sock_path = argv[1];

    /* Do NOT use PR_SET_PDEATHSIG: Python asyncio.to_thread spawns from a
     * short-lived worker thread whose exit would falsely SIGTERM this daemon. */

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);

    if (!load_graphics_libs()) return 1;
    if (!init_ipc_socket()) {
        fprintf(stderr, "armada-touch-overlay: failed to bind %s\n", g_sock_path);
        return 1;
    }

    int inot_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (inot_fd >= 0)
        inotify_add_watch(inot_fd, "/dev/input", IN_CREATE | IN_DELETE | IN_ATTRIB);

    scan_physical_gamepads();
    init_x11();
    open_touchscreen();
    apply_visibility();

    double last_scan = now_sec();
    double last_frame = now_sec();
    bool animating = false;

    while (!g_quit) {
        struct pollfd pfds[5];
        int npfds = 0;
        int idx_sock = -1, idx_x11 = -1, idx_ts = -1, idx_inot = -1, idx_uinput = -1;

        idx_sock = npfds;
        pfds[npfds].fd = g_sock_fd;
        pfds[npfds].events = POLLIN;
        npfds++;

        if (g_dpy && !g_x11_lost) {
            idx_x11 = npfds;
            pfds[npfds].fd = G.XConnectionNumber(g_dpy);
            pfds[npfds].events = POLLIN;
            npfds++;
        }
        if (g_ts_fd >= 0) {
            idx_ts = npfds;
            pfds[npfds].fd = g_ts_fd;
            pfds[npfds].events = POLLIN;
            npfds++;
        }
        if (inot_fd >= 0) {
            idx_inot = npfds;
            pfds[npfds].fd = inot_fd;
            pfds[npfds].events = POLLIN;
            npfds++;
        }
        if (g_uinput_pad >= 0) {
            idx_uinput = npfds;
            pfds[npfds].fd = g_uinput_pad;
            pfds[npfds].events = POLLIN;
            npfds++;
        }

        bool aim_active = (fabs(g_aim_rx) > 0.01 || fabs(g_aim_ry) > 0.01);
        bool tap_active = (g_tap_click_until > 0.0);
        bool fast_timer = animating || g_dirty || g_chord_mode || aim_active || tap_active ||
                          g_rt_hold_start > 0.0 || g_lt_hold_start > 0.0 || g_pause_to_menu_at > 0.0;
        int dirty_ms = 16;
        if (animating || g_dirty) {
            int rem = 16 - (int)((now_sec() - last_frame) * 1000.0);
            dirty_ms = (rem < 1) ? 1 : (rem > 16 ? 16 : rem);
        }
        int timeout_ms = (animating || g_dirty || aim_active) ? dirty_ms : (fast_timer ? 30 : (g_cursor_change_pending ? 80 : 250));
        int pr = poll(pfds, (nfds_t)npfds, timeout_ms);
        double t = now_sec();

        if (pr > 0) {
            if (idx_sock >= 0 && (pfds[idx_sock].revents & POLLIN)) {
                int cfd;
                while ((cfd = accept4(g_sock_fd, NULL, NULL, SOCK_CLOEXEC)) >= 0)
                    handle_ipc_client(cfd);
            }
            if (idx_ts >= 0 && (pfds[idx_ts].revents & POLLIN)) {
                handle_touchscreen_events();
            }
            if (idx_uinput >= 0 && (pfds[idx_uinput].revents & POLLIN)) {
                handle_uinput_ff_events();
            }
            if (idx_x11 >= 0 && (pfds[idx_x11].revents & (POLLIN | POLLHUP | POLLERR))) {
                if (pfds[idx_x11].revents & (POLLHUP | POLLERR)) {
                    g_x11_lost = 1;
                } else {
                    bool focus_dirty = false;
                    while (g_dpy && !g_x11_lost && G.XPending(g_dpy) > 0) {
                        XEventAny ev;
                        G.XNextEvent(g_dpy, &ev);
                        if (ev.type == X_PropertyNotify &&
                            ((ev.window == g_root &&
                              (ev.atom == g_atom_focused_app ||
                               ev.atom == g_atom_input_focus ||
                               ev.atom == g_atom_games_running ||
                               ev.atom == g_atom_cursor_visible ||
                               ev.atom == g_atom_focusable_windows ||
                               ev.atom == g_atom_blur_mode)) ||
                             (g_steam_win != 0 && ev.window == g_steam_win &&
                              (ev.atom == g_atom_input_focus ||
                               ev.atom == g_atom_steam_overlay)))) {
                            focus_dirty = true;
                        }
                    }
                    if (focus_dirty) {
                        refresh_x11_focus();
                        apply_visibility();
                    }
                }
            }
            if (idx_inot >= 0 && (pfds[idx_inot].revents & POLLIN)) {
                char ibuf[1024];
                while (read(inot_fd, ibuf, sizeof(ibuf)) > 0) {}
                scan_physical_gamepads();
                if (g_ts_fd < 0) open_touchscreen();
                apply_visibility();
            }
        }

        /* Debounced universal Menu <-> Gameplay auto-switch driven by Gamescope cursor state */
        if (g_cursor_change_pending && (t - g_cursor_change_ts) >= 0.35) {
            g_cursor_change_pending = false;
            g_x11_cursor_visible = g_pending_cursor_vis;
            if (g_cfg.auto_menu_layout && layout_supports_menu_switch() &&
                !g_cfg.preview_mode && g_mapped) {
                bool want_menu = (g_x11_cursor_visible != 0);
                g_manual_mode_override = false;
                if (want_menu != g_in_menu_mode) {
                    g_in_menu_mode = want_menu;
                    release_all_touches();
                    rebuild_layout();
                    render_frame();
                }
            }
        }

        if (g_x11_lost) {
            release_all_touches();
            if (g_ts_fd >= 0 && g_ts_grabbed) {
                ioctl(g_ts_fd, EVIOCGRAB, 0);
                g_ts_grabbed = false;
            }
            teardown_x11();
        }

        if (g_tap_click_until > 0.0 && t >= g_tap_click_until) {
            g_tap_click_until = 0.0;
            g_tap_click_btn = 0;
            sync_controls_to_gamepad();
        }

        /* Exponential velocity decay for Touch-Look / Trackpad Right-Stick aim when thumb pauses */
        if (!g_cfg.edit_mode && (fabs(g_aim_rx) > 0.005 || fabs(g_aim_ry) > 0.005) && (t - g_aim_last_ts) >= 0.018) {
            double decay = exp(-(t - g_aim_last_ts) / 0.042);
            g_aim_rx *= decay;
            g_aim_ry *= decay;
            g_aim_last_ts = t;
            if (fabs(g_aim_rx) < 0.015) g_aim_rx = 0.0;
            if (fabs(g_aim_ry) < 0.015) g_aim_ry = 0.0;
            sync_controls_to_gamepad();
        }

        if (g_chord_mode && t >= g_chord_until) {
            if (g_chord_mode == 2) {
                g_chord_mode = 3;
                g_chord_until = t + 0.09;
                sync_controls_to_gamepad();
            } else {
                g_chord_mode = 0;
                sync_controls_to_gamepad();
            }
        }

        if (t - last_scan >= 1.0) {
            last_scan = t;
            if (!g_dpy) init_x11();
            if (g_dpy && !g_x11_lost) refresh_x11_focus();
            if (g_ts_fd < 0) open_touchscreen();
            scan_physical_gamepads();
            apply_visibility();
        }

        /* Gameplay-Intent auto-switch: holding RT (>=0.35s, or >=0.20s while steering) or LT (>=0.45s) in Menu */
        if (g_mapped && g_in_menu_mode && g_cfg.auto_menu_layout &&
            layout_supports_menu_switch() && !g_cfg.preview_mode) {
            bool steering = (abs(g_last_lx) > 6500);
            double rt_thresh = steering ? 0.20 : 0.35;
            if ((g_rt_hold_start > 0.0 && (t - g_rt_hold_start) >= rt_thresh) ||
                (g_lt_hold_start > 0.0 && (t - g_lt_hold_start) >= 0.45)) {
                switch_menu_to_gameplay_seamless();
            }
        }

        /* Pause-Menu auto-switch: tapping START in gameplay opens Full Gamepad for Pause navigation */
        if (g_pause_to_menu_at > 0.0 && t >= g_pause_to_menu_at) {
            g_pause_to_menu_at = 0.0;
            if (g_mapped && !g_in_menu_mode && g_cfg.auto_menu_layout &&
                layout_supports_menu_switch() && !g_cfg.preview_mode) {
                g_in_menu_mode = true;
                g_manual_mode_override = false;
                release_all_touches();
                rebuild_layout();
                render_frame();
            }
        }

        /* 60 Hz during active touch/spring animation (tiny dirty rect), 0 Hz when idle */
        double dt = t - last_frame;
        if (dt > 0.05) dt = 0.05;
        if (dt >= 0.015) {
            last_frame = t;
            animating = step_stick_springs(dt);
            if (g_mapped && g_dirty) render_frame();
        }
    }

    release_all_touches();
    close_touchscreen();
    destroy_virtual_gamepad();
    destroy_virtual_mouse();
    destroy_passthrough_ts();
    teardown_x11();
    if (inot_fd >= 0) close(inot_fd);
    if (g_sock_fd >= 0) close(g_sock_fd);
    if (g_sock_ino != 0) {
        struct stat st;
        if (stat(g_sock_path, &st) == 0 && st.st_ino == g_sock_ino) {
            unlink(g_sock_path);
        }
    }
    return 0;
}
