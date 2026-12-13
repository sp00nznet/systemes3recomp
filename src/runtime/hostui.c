/*
 * hostui.c - a Win32 shell around a recompiled arcade game.
 *
 * The game creates its own window and this puts a menu bar on it. That is
 * the whole trick: the recompiled executable is a native Win32 program, so
 * it can have what a native program has, and none of this touches lifted
 * code.
 *
 *     File      Save State / Load State / Quit
 *     Settings  Video / Sound / Controls / Multiplayer
 *     Debug     Settings
 *
 * Why a menu and not more environment variables: there are now around forty
 * ES3_* switches, every one of them has to be known before launch, and none
 * of them can be changed while the game is running. A cabinet's own operator
 * menu is not reachable either - it wants a TEST switch whose keyboard
 * binding needs window focus.
 *
 * Title-agnostic, like the rest of this runtime. The Debug menu is built
 * from a registry: a game project calls es3_ui_toggle() for each thing it
 * has learned how to turn on and off, and they appear as checkboxes here.
 * Nothing in this file knows what game it is hosting.
 *
 * ES3_NO_HOST_UI leaves the window bare.
 */
#include "es3_rt.h"

#ifdef _WIN32
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define ID_FILE_SAVE      40001
#define ID_FILE_LOAD      40002
#define ID_FILE_QUIT      40003
#define ID_SET_VIDEO      40010   /* .. 40029 reserved for the size list */
#define ID_SET_SOUND      40030
#define ID_SET_CONTROLS   40031
#define ID_SET_MULTI      40032
#define ID_DEBUG_FIRST    40100   /* .. one per registered toggle */

#define UI_MAX_TOGGLES    48

static struct { const char *label; int *state; } g_toggle[UI_MAX_TOGGLES];
static unsigned g_toggles;

static HWND     g_wnd;
static WNDPROC  g_prev_proc;
static HMENU    g_debug_menu;

/*
 * The picture's own size, learned from the window the game asked for, and
 * the multiples of it offered in the Video menu.
 *
 * Scaling here is scaling the WINDOW, not the render target: the game draws
 * at its native size and Present stretches that to the client area, so a
 * bigger window is a bigger picture without the game knowing. That also
 * means the small sizes are the useful ones on a slow machine - they cost
 * the compositor less, though they do not cost the lifted CPU less, which
 * is where this port's frame rate actually goes.
 */
static int g_native_w = 1360, g_native_h = 768;

static const struct { const char *label; int mul_num, mul_den; } g_sizes[] = {
    { "50%  (680 x 384)",        1, 2 },
    { "75%  (1020 x 576)",       3, 4 },
    { "100%  native (1360 x 768)", 1, 1 },
    { "150%  (2040 x 1152)",     3, 2 },
    { "200%  (2720 x 1536)",     2, 1 },
    { "300%  (4080 x 2304)",     3, 1 },
};
#define UI_SIZES ((int)(sizeof g_sizes / sizeof g_sizes[0]))

void es3_ui_toggle(const char *label, int *state)
{
    if (g_toggles >= UI_MAX_TOGGLES || !label || !state) return;
    g_toggle[g_toggles].label = label;
    g_toggle[g_toggles].state = state;
    g_toggles++;
}

/* Resize the window so its CLIENT area is the wanted picture size.
 *
 * The client area is what the swap chain presents into, and it is not the
 * window size: the frame, the title bar and - now - the menu bar all sit
 * outside it. AdjustWindowRectEx is told there is a menu, which is the
 * difference between a correct picture and one with its bottom rows hidden
 * behind the status of the window. That exact mistake is recorded in
 * hle_create_window, where the window was once sized without its frame. */
static void ui_resize(HWND h, int w, int ht)
{
    RECT r;
    DWORD style = (DWORD)GetWindowLongPtrW(h, GWL_STYLE);
    DWORD ex    = (DWORD)GetWindowLongPtrW(h, GWL_EXSTYLE);
    r.left = 0; r.top = 0; r.right = w; r.bottom = ht;
    if (AdjustWindowRectEx(&r, style, GetMenu(h) != NULL, ex))
        SetWindowPos(h, NULL, 0, 0, r.right - r.left, r.bottom - r.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static void ui_not_yet(HWND h, const char *what, const char *why)
{
    char msg[512];
    sprintf(msg, "%s is not implemented yet.\n\n%s", what, why);
    MessageBoxA(h, msg, "Not yet", MB_OK | MB_ICONINFORMATION);
}

static LRESULT CALLBACK ui_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_COMMAND && HIWORD(w) == 0) {
        int id = LOWORD(w);

        if (id == ID_FILE_QUIT) {
            /* The game's own exit path, not TerminateProcess: it has a card
             * to write back and a network session to close. */
            PostMessageW(h, WM_CLOSE, 0, 0);
            return 0;
        }
        if (id == ID_FILE_SAVE || id == ID_FILE_LOAD) {
            ui_not_yet(h, "Save and load state",
                "Guest memory and the CPU state are straightforward. The rest "
                "is not: around thirty lifted threads, Direct3D objects that "
                "cannot be serialised, open serial ports and DirectInput "
                "devices, and the card reader's own state machine.\n\n"
                "See docs/roadmap.md for the shape of it - a safe-point "
                "snapshot at the top of the task tick.");
            return 0;
        }
        if (id >= ID_SET_VIDEO && id < ID_SET_VIDEO + UI_SIZES) {
            int i = id - ID_SET_VIDEO;
            ui_resize(h, g_native_w * g_sizes[i].mul_num / g_sizes[i].mul_den,
                         g_native_h * g_sizes[i].mul_num / g_sizes[i].mul_den);
            return 0;
        }
        if (id == ID_SET_SOUND) {
            ui_not_yet(h, "Sound settings",
                "The game's audio works and is not routed through this "
                "runtime, so there is nothing here to turn yet.");
            return 0;
        }
        if (id == ID_SET_CONTROLS) {
            ui_not_yet(h, "Controls",
                "The binding map is currently compiled in - see the table at "
                "the top of jvs.c. This is where it becomes editable, with "
                "per-axis calibration and dead zones.");
            return 0;
        }
        if (id == ID_SET_MULTI) {
            ui_not_yet(h, "Multiplayer",
                "This game banks up to four cabinets on a LAN and the "
                "mechanism is understood - the runtime already answers the "
                "peer count. Linking real peers needs a lobby to find them "
                "with. See docs/roadmap.md.");
            return 0;
        }
        if (id >= ID_DEBUG_FIRST && id < ID_DEBUG_FIRST + (int)g_toggles) {
            unsigned i = (unsigned)(id - ID_DEBUG_FIRST);
            *g_toggle[i].state = !*g_toggle[i].state;
            CheckMenuItem(g_debug_menu, (UINT)id,
                          MF_BYCOMMAND | (*g_toggle[i].state ? MF_CHECKED
                                                            : MF_UNCHECKED));
            return 0;
        }
    }
    return CallWindowProcW(g_prev_proc, h, m, w, l);
}

void es3_hostui_attach(void *hwnd, int picture_w, int picture_h)
{
    HWND h = (HWND)hwnd;
    HMENU bar, file, settings, video;
    unsigned i;

    if (!h || g_wnd || getenv("ES3_NO_HOST_UI")) return;
    if (picture_w > 0 && picture_h > 0) {
        g_native_w = picture_w;
        g_native_h = picture_h;
    }

    bar      = CreateMenu();
    file     = CreatePopupMenu();
    settings = CreatePopupMenu();
    video    = CreatePopupMenu();
    g_debug_menu = CreatePopupMenu();
    if (!bar || !file || !settings || !video || !g_debug_menu) return;

    AppendMenuA(file, MF_STRING, ID_FILE_SAVE, "&Save State\tF5");
    AppendMenuA(file, MF_STRING, ID_FILE_LOAD, "&Load State\tF8");
    AppendMenuA(file, MF_SEPARATOR, 0, NULL);
    AppendMenuA(file, MF_STRING, ID_FILE_QUIT, "&Quit");

    for (i = 0; i < (unsigned)UI_SIZES; i++) {
        AppendMenuA(video, MF_STRING, (UINT)(ID_SET_VIDEO + i),
                    g_sizes[i].label);
        if (g_sizes[i].mul_num == 1 && g_sizes[i].mul_den == 1)
            CheckMenuItem(video, (UINT)(ID_SET_VIDEO + i),
                          MF_BYCOMMAND | MF_CHECKED);
    }

    AppendMenuA(settings, MF_POPUP, (UINT_PTR)video, "&Video");
    AppendMenuA(settings, MF_STRING, ID_SET_SOUND,    "&Sound");
    AppendMenuA(settings, MF_STRING, ID_SET_CONTROLS, "&Controls");
    AppendMenuA(settings, MF_STRING, ID_SET_MULTI,    "&Multiplayer");

    /* The Debug menu is whatever the game registered, in the order it
     * registered it. An empty one says so rather than being an empty box. */
    if (g_toggles == 0) {
        AppendMenuA(g_debug_menu, MF_STRING | MF_GRAYED, 0,
                    "(this game registered no toggles)");
    } else {
        for (i = 0; i < g_toggles; i++) {
            AppendMenuA(g_debug_menu, MF_STRING, (UINT)(ID_DEBUG_FIRST + i),
                        g_toggle[i].label);
            CheckMenuItem(g_debug_menu, (UINT)(ID_DEBUG_FIRST + i),
                          MF_BYCOMMAND | (*g_toggle[i].state ? MF_CHECKED
                                                            : MF_UNCHECKED));
        }
    }

    AppendMenuA(bar, MF_POPUP, (UINT_PTR)file,         "&File");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)settings,     "&Settings");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)g_debug_menu, "&Debug");

    if (!SetMenu(h, bar)) return;
    g_wnd = h;

    /* The menu bar has just eaten a row of the client area, and the swap
     * chain was sized before it existed. Give the picture its height back. */
    ui_resize(h, g_native_w, g_native_h);

    g_prev_proc = (WNDPROC)SetWindowLongPtrW(h, GWLP_WNDPROC,
                                             (LONG_PTR)ui_proc);

    fprintf(stderr, "[ui] menu bar on the game's window: File, Settings, "
                    "Debug (%u toggle%s) - ES3_NO_HOST_UI to leave it bare\n",
            g_toggles, g_toggles == 1 ? "" : "s");
    fflush(stderr);
}

#else  /* not _WIN32 */
void es3_ui_toggle(const char *label, int *state) { (void)label; (void)state; }
void es3_hostui_attach(void *h, int w, int ht) { (void)h; (void)w; (void)ht; }
#endif
