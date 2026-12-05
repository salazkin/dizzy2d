#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#ifdef _WIN32
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

#include "glad/gl.h"
#include "internal.h"
#include <stdio.h>
#include <string.h>

#define MAX_DROPPED_FILES 32
#define MAX_DROP_PATH 1024
#define STANDARD_CURSORS 9
#define MAX_CURSORS (STANDARD_CURSORS + 16)

static struct {
    GLFWwindow *window;
    GLFWcursor *cursors[MAX_CURSORS];  // standard ones first, then dz_cursor_create's
    int custom_cursors;
    void (*frame)(float dt, void *user);
    void *user;
    double time;
    float width, height;    // of the stage, in points
    float scale;            // pixels per point
    int normal_x, normal_y; // last non-maximized, non-iconified window position
    int normal_w, normal_h; // last non-maximized, non-iconified window size
    bool has_normal_pos;
    bool has_normal_size;
    bool start_maximized;
    char dropped[MAX_DROPPED_FILES][MAX_DROP_PATH];
    unsigned drop_read, drop_written;
} app;

static bool supports_window_pos(void) {
    return glfwGetPlatform() != GLFW_PLATFORM_WAYLAND;
}

static void record_normal_bounds(void) {
    if (!app.window) return;
    if (glfwGetWindowAttrib(app.window, GLFW_ICONIFIED) ||
        glfwGetWindowAttrib(app.window, GLFW_MAXIMIZED)) {
        return;
    }
    int w = 0, h = 0;
    glfwGetWindowSize(app.window, &w, &h);
    if (w > 0 && h > 0) {
        app.normal_w = w;
        app.normal_h = h;
        app.has_normal_size = true;
    }
    if (supports_window_pos()) {
        int x = 0, y = 0;
        glfwGetWindowPos(app.window, &x, &y);
        app.normal_x = x;
        app.normal_y = y;
        app.has_normal_pos = true;
    }
}

static void on_window_pos(GLFWwindow *window, int x, int y) {
    if (!glfwGetWindowAttrib(window, GLFW_ICONIFIED) &&
        !glfwGetWindowAttrib(window, GLFW_MAXIMIZED)) {
        app.normal_x = x;
        app.normal_y = y;
        app.has_normal_pos = true;
    }
}

static void on_window_size(GLFWwindow *window, int w, int h) {
    if (w > 0 && h > 0 &&
        !glfwGetWindowAttrib(window, GLFW_ICONIFIED) &&
        !glfwGetWindowAttrib(window, GLFW_MAXIMIZED)) {
        app.normal_w = w;
        app.normal_h = h;
        app.has_normal_size = true;
    }
}

// One frame: the app moves things, the renderer draws them. Everything that wants a frame
// calls this, the main loop and the system alike, so the window is never left stale.
static void frame(void) {
    double now = glfwGetTime();
    float dt = (float)(now - app.time);
    app.time = now;

    if (app.frame) app.frame(dt, app.user);
    renderer_draw();
    interaction_refresh();
    glfwSwapBuffers(app.window);
}

static void measure(void) {
    int width, height;
    glfwGetFramebufferSize(app.window, &width, &height);
    glfwGetWindowContentScale(app.window, &app.scale, NULL);
    if (app.scale <= 0.0f) app.scale = 1.0f;
    app.width = width / app.scale;
    app.height = height / app.scale;
}

// While a window is being resized the system holds the event loop and asks for frames here,
// so the content follows the window edge instead of stretching.
static void on_refresh(GLFWwindow *window) {
    frame();
}

static void on_resize(GLFWwindow *window, int width, int height) {
    if (!width || !height) return;      // minimized: the stage keeps its size
    measure();
    interaction_emit((dz_event){DZ_RESIZE});
}

// moved to a screen with another pixel density: glyphs are drawn again at the new size
static void on_scale(GLFWwindow *window, float x, float y) {
    measure();
    font_reset();
}

// the modifier keys held now (GLFW gives them with keys and buttons, not with moves)
static int held_mods(GLFWwindow *window) {
    static const int keys[][3] = {
        {GLFW_KEY_LEFT_SHIFT, GLFW_KEY_RIGHT_SHIFT, GLFW_MOD_SHIFT},
        {GLFW_KEY_LEFT_CONTROL, GLFW_KEY_RIGHT_CONTROL, GLFW_MOD_CONTROL},
        {GLFW_KEY_LEFT_ALT, GLFW_KEY_RIGHT_ALT, GLFW_MOD_ALT},
        {GLFW_KEY_LEFT_SUPER, GLFW_KEY_RIGHT_SUPER, GLFW_MOD_SUPER},
    };
    int mods = 0;
    for (int i = 0; i < 4; i++) {
        if (glfwGetKey(window, keys[i][0]) == GLFW_PRESS || glfwGetKey(window, keys[i][1]) == GLFW_PRESS) mods |= keys[i][2];
    }
    return mods;
}

static void on_cursor(GLFWwindow *window, double x, double y) {
    int width, height;
    glfwGetWindowSize(window, &width, &height);
    interaction_move((float)x * app.width / width, (float)y * app.height / height, held_mods(window));
}

static void on_cursor_enter(GLFWwindow *window, int entered) {
    if (!entered) interaction_leave();
}

static void on_button(GLFWwindow *window, int button, int action, int mods) {
    interaction_button(button, action == GLFW_PRESS, mods);
}

static void on_scroll(GLFWwindow *window, double x, double y) {
    interaction_emit((dz_event){DZ_SCROLL, .dx = (float)x, .dy = (float)y});
}

static void on_key(GLFWwindow *window, int key, int scancode, int action, int mods) {
    interaction_emit((dz_event){action == GLFW_RELEASE ? DZ_KEY_UP : DZ_KEY_DOWN, .code = key, .mods = mods});
}

static void on_character(GLFWwindow *window, unsigned character) {
    interaction_emit((dz_event){DZ_TEXT, .code = (int)character});
}

static void on_drop(GLFWwindow *window, int count, const char **paths) {
    for (int i = 0; i < count; i++) {
        char *dst = app.dropped[app.drop_written++ % MAX_DROPPED_FILES];
        strncpy(dst, paths[i], MAX_DROP_PATH - 1);
        dst[MAX_DROP_PATH - 1] = '\0';
        if (app.drop_written - app.drop_read > MAX_DROPPED_FILES)
            app.drop_read = app.drop_written - MAX_DROPPED_FILES;
        interaction_emit((dz_event){DZ_DROP_FILE});
    }
}

static void on_error(int code, const char *message) {
    fprintf(stderr, "dizzy2d: %s\n", message);
}

#ifdef _WIN32
// Windows also holds the event loop while a window is dragged, or resized with the mouse
// standing still, and then asks for nothing. A timer keeps the frames coming.
static WNDPROC glfw_window_proc;

static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_ENTERSIZEMOVE) SetTimer(window, 1, USER_TIMER_MINIMUM, NULL);
    if (message == WM_EXITSIZEMOVE) KillTimer(window, 1);
    if (message == WM_TIMER) frame();
    return CallWindowProcW(glfw_window_proc, window, message, wparam, lparam);
}
#endif

bool dz_init(int width, int height, const char *title) {
    glfwSetErrorCallback(on_error);
    if (!glfwInit()) return false;

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);   // width and height are points
    glfwWindowHint(GLFW_SAMPLES, 0);                    // vector AA is analytic in software; skip 4x backbuffer MSAA
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);           // shown once there is a frame to show

    app.window = glfwCreateWindow(width, height, title, NULL, NULL);
    if (!app.window) {
        glfwTerminate();
        return false;
    }
    glfwMakeContextCurrent(app.window);
    gladLoadGL(glfwGetProcAddress);
    glfwSwapInterval(1);

    glfwSetWindowRefreshCallback(app.window, on_refresh);
    glfwSetFramebufferSizeCallback(app.window, on_resize);
    glfwSetWindowPosCallback(app.window, on_window_pos);
    glfwSetWindowSizeCallback(app.window, on_window_size);
    glfwSetWindowContentScaleCallback(app.window, on_scale);
    glfwSetCursorPosCallback(app.window, on_cursor);
    glfwSetCursorEnterCallback(app.window, on_cursor_enter);
    glfwSetMouseButtonCallback(app.window, on_button);
    glfwSetScrollCallback(app.window, on_scroll);
    glfwSetKeyCallback(app.window, on_key);
    glfwSetCharCallback(app.window, on_character);
    glfwSetDropCallback(app.window, on_drop);
#ifdef _WIN32
    glfw_window_proc = (WNDPROC)SetWindowLongPtrW(glfwGetWin32Window(app.window), GWLP_WNDPROC, (LONG_PTR)window_proc);
#endif

    record_normal_bounds();
    measure();
    parallel_start();
    renderer_init();
    return true;
}

static int clamp_int(int v, int lo, int hi) {
    if (hi < lo) return lo;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

bool dz_window_get_state(dz_window_state *out) {
    if (!app.window || !out) return false;
    record_normal_bounds();
    if (!app.has_normal_size || app.normal_w <= 0 || app.normal_h <= 0) return false;
    out->x = app.normal_x;
    out->y = app.normal_y;
    out->width = app.normal_w;
    out->height = app.normal_h;
    out->has_pos = app.has_normal_pos;
    out->maximized = glfwGetWindowAttrib(app.window, GLFW_MAXIMIZED) != 0;
    return true;
}

void dz_window_restore_state(const dz_window_state *state) {
    if (!app.window || !state) return;
    if (state->width < 320 || state->height < 200) return;

    int fl = 0, ft = 0, fr = 0, fb = 0;
    glfwGetWindowFrameSize(app.window, &fl, &ft, &fr, &fb);

    int w = state->width;
    int h = state->height;
    bool placed = false;

    if (state->has_pos && supports_window_pos()) {
        int count = 0;
        GLFWmonitor **monitors = glfwGetMonitors(&count);
        int best_area = 0;
        int bmx = 0, bmy = 0, bmw = 0, bmh = 0;

        int win_l = state->x - fl;
        int win_t = state->y - ft;
        int win_r = state->x + w + fr;
        int win_b = state->y + h + fb;

        for (int i = 0; i < count; i++) {
            int mx = 0, my = 0, mw = 0, mh = 0;
            glfwGetMonitorWorkarea(monitors[i], &mx, &my, &mw, &mh);
            int ol = win_l > mx ? win_l : mx;
            int ot = win_t > my ? win_t : my;
            int or_ = win_r < (mx + mw) ? win_r : (mx + mw);
            int ob = win_b < (my + mh) ? win_b : (my + mh);
            if (or_ > ol && ob > ot) {
                int area = (or_ - ol) * (ob - ot);
                if (area > best_area) {
                    best_area = area;
                    bmx = mx; bmy = my; bmw = mw; bmh = mh;
                }
            }
        }

        if (best_area > 0) {
            int max_w = bmw - fl - fr;
            int max_h = bmh - ft - fb;
            if (max_w >= 320 && w > max_w) w = max_w;
            if (max_h >= 200 && h > max_h) h = max_h;

            int min_visible = w < 120 ? w : 120;
            int x = clamp_int(state->x, bmx - w + min_visible, bmx + bmw - min_visible);
            int min_y = bmy + ft;
            int max_y = bmy + bmh - 48;
            if (max_y < min_y) max_y = min_y;
            int y = clamp_int(state->y, min_y, max_y);

            // Move first so per-monitor DPI scaling uses the destination monitor before sizing.
            glfwSetWindowPos(app.window, x, y);
            glfwSetWindowSize(app.window, w, h);
            app.normal_x = x;
            app.normal_y = y;
            app.has_normal_pos = true;
            app.normal_w = w;
            app.normal_h = h;
            app.has_normal_size = true;
            placed = true;
        }
    }

    if (!placed) {
        GLFWmonitor *primary = glfwGetPrimaryMonitor();
        int pmx = 0, pmy = 0, pmw = 0, pmh = 0;
        if (primary) {
            glfwGetMonitorWorkarea(primary, &pmx, &pmy, &pmw, &pmh);
            int max_w = pmw - fl - fr;
            int max_h = pmh - ft - fb;
            if (max_w >= 320 && w > max_w) w = max_w;
            if (max_h >= 200 && h > max_h) h = max_h;
        }
        glfwSetWindowSize(app.window, w, h);
        app.normal_w = w;
        app.normal_h = h;
        app.has_normal_size = true;
        if (primary && supports_window_pos()) {
            int cx = pmx + (pmw - w) / 2;
            int cy = pmy + (pmh - h) / 2;
            if (cy < pmy + ft) cy = pmy + ft;
            glfwSetWindowPos(app.window, cx, cy);
            app.normal_x = cx;
            app.normal_y = cy;
            app.has_normal_pos = true;
        }
    }

    app.start_maximized = state->maximized;
    measure();
}

void dz_run(void (*on_frame)(float dt, void *user), void *user) {
    app.frame = on_frame;
    app.user = user;
    app.time = glfwGetTime();

    frame();
#ifdef _WIN32
    if (app.start_maximized) {
        ShowWindow(glfwGetWin32Window(app.window), SW_SHOWMAXIMIZED);
        measure();
        frame();
    } else {
        glfwShowWindow(app.window);
    }
#elif defined(__APPLE__)
    glfwShowWindow(app.window);
    if (app.start_maximized) {
        glfwMaximizeWindow(app.window);
        measure();
        frame();
    }
#else
    if (app.start_maximized) {
        glfwMaximizeWindow(app.window);
    }
    glfwShowWindow(app.window);
#endif

    while (!glfwWindowShouldClose(app.window)) {
        // a minimized window has nothing to draw: idle instead of spinning
        if (glfwGetWindowAttrib(app.window, GLFW_ICONIFIED)) glfwWaitEventsTimeout(0.1);
        else glfwPollEvents();
        frame();
    }
}

void dz_quit(void) {
    glfwSetWindowShouldClose(app.window, GLFW_TRUE);
}

void dz_shutdown(void) {
    renderer_shutdown();
    font_shutdown();
    parallel_stop();
    for (int i = 0; i < MAX_CURSORS; i++) {
        if (app.cursors[i]) glfwDestroyCursor(app.cursors[i]);
    }
    glfwDestroyWindow(app.window);
    glfwTerminate();
    memset(&app, 0, sizeof(app));
}

void dz_set_title(const char *title) {
    if (app.window && title) glfwSetWindowTitle(app.window, title);
}

void dz_set_cursor(int cursor) {
    if (!app.window) return;
    if (cursor >= STANDARD_CURSORS && cursor < STANDARD_CURSORS + app.custom_cursors && app.cursors[cursor]) {
        glfwSetCursor(app.window, app.cursors[cursor]);
        return;
    }
    if (cursor < 0 || cursor >= STANDARD_CURSORS) cursor = DZ_CURSOR_ARROW;
    static const int shapes[STANDARD_CURSORS] = {
        GLFW_ARROW_CURSOR,
        GLFW_CROSSHAIR_CURSOR,
        GLFW_HAND_CURSOR,
        GLFW_IBEAM_CURSOR,
        GLFW_HRESIZE_CURSOR,
        GLFW_VRESIZE_CURSOR,
        GLFW_RESIZE_NWSE_CURSOR,
        GLFW_RESIZE_NESW_CURSOR,
        GLFW_RESIZE_ALL_CURSOR,
    };
    if (!app.cursors[cursor]) {
        app.cursors[cursor] = glfwCreateStandardCursor(shapes[cursor]);
        if (!app.cursors[cursor]) app.cursors[cursor] = glfwCreateStandardCursor(GLFW_ARROW_CURSOR);
    }
    glfwSetCursor(app.window, app.cursors[cursor]);
}

int dz_cursor_create(const unsigned char *rgba, int width, int height, int hot_x, int hot_y) {
    if (!app.window || !rgba || width <= 0 || height <= 0) return -1;
    if (STANDARD_CURSORS + app.custom_cursors >= MAX_CURSORS) return -1;
    GLFWimage image = { width, height, (unsigned char *)rgba };
    GLFWcursor *cursor = glfwCreateCursor(&image, hot_x, hot_y);
    if (!cursor) return -1;
    int id = STANDARD_CURSORS + app.custom_cursors++;
    app.cursors[id] = cursor;
    return id;
}

bool dz_poll_dropped_file(char *buf, int buf_size) {
    if (app.drop_read == app.drop_written || !buf || buf_size <= 0) return false;
    const char *src = app.dropped[app.drop_read++ % MAX_DROPPED_FILES];
    strncpy(buf, src, (size_t)buf_size - 1);
    buf[buf_size - 1] = '\0';
    return true;
}

const char *dz_clipboard_text(void) {
    return app.window ? glfwGetClipboardString(app.window) : NULL;
}

void dz_set_clipboard_text(const char *text) {
    if (app.window && text) glfwSetClipboardString(app.window, text);
}

float dz_width(void) {
    return app.width;
}

float dz_height(void) {
    return app.height;
}

float dz_scale(void) {
    return app.scale;
}
