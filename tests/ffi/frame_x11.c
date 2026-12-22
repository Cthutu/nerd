/* A deterministic Xlib peer for frame lifecycle and keyboard regressions. */
#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <assert.h>

static unsigned   width, height;
static XSizeHints hints;
long              mock_hints_flags(void) { return hints.flags; }
Display*          XOpenDisplay(const char* name) { return (Display*)&width; }
int               XCloseDisplay(Display* d) { return 0; }
int               XDefaultScreen(Display* d) { return 0; }
Window            XRootWindow(Display* d, int screen) { return 1; }
unsigned long     XBlackPixel(Display* d, int screen) { return 0; }
Window            XCreateSimpleWindow(Display*      d,
                                      Window        parent,
                                      int           x,
                                      int           y,
                                      unsigned      w,
                                      unsigned      h,
                                      unsigned      border,
                                      unsigned long colour,
                                      unsigned long background)
{
    width  = w;
    height = h;
    return 2;
}
int XStoreName(Display* d, Window w, const char* name) { return 0; }
int XSelectInput(Display* d, Window w, long mask)
{
    long mouse = ButtonPressMask | ButtonReleaseMask | PointerMotionMask |
                 EnterWindowMask | LeaveWindowMask | FocusChangeMask;
    assert((mask & mouse) == mouse);
    return 0;
}
Atom   XInternAtom(Display* d, const char* name, Bool only) { return 1; }
Status XSetWMProtocols(Display* d, Window w, Atom* atoms, int count)
{
    return 1;
}
int  XMapWindow(Display* d, Window w) { return 0; }
void XSetWMNormalHints(Display* d, Window w, XSizeHints* value)
{
    hints = *value;
}
int XResizeWindow(Display* d, Window window, unsigned w, unsigned h)
{
    if (hints.flags) {
        assert(w == hints.min_width && w == hints.max_width);
        assert(h == hints.min_height && h == hints.max_height);
    }
    width  = w;
    height = h;
    return 0;
}
int XMoveResizeWindow(
    Display* d, Window window, int x, int y, unsigned w, unsigned h)
{
    assert(w == hints.min_width && w == hints.max_width);
    assert(h == hints.min_height && h == hints.max_height);
    width  = w;
    height = h;
    return 0;
}
Status
XSendEvent(Display* d, Window w, Bool propagate, long mask, XEvent* event)
{
    if (event->xclient.data.l[0] == 1) {
        assert(hints.flags == 0);
        width  = 1920;
        height = 1080;
    }
    return 1;
}
Status XGetGeometry(Display*  d,
                    Drawable  w,
                    Window*   root,
                    int*      x,
                    int*      y,
                    unsigned* out_width,
                    unsigned* out_height,
                    unsigned* border,
                    unsigned* depth)
{
    *root       = 1;
    *x          = 0;
    *y          = 0;
    *border     = 0;
    *depth      = 24;
    *out_width  = width;
    *out_height = height;
    return 1;
}
int XGetWindowProperty(Display* d,
                       Window   w,
                       Atom     property,
                       long     offset,
                       long     length,
                       Bool delete,
                       Atom            type,
                       Atom*           actual,
                       int*            format,
                       unsigned long*  count,
                       unsigned long*  after,
                       unsigned char** data)
{
    *data = NULL;
    return 1;
}
Bool XTranslateCoordinates(Display* d,
                           Window   source,
                           Window   dest,
                           int      x,
                           int      y,
                           int*     out_x,
                           int*     out_y,
                           Window*  child)
{
    return False;
}
int XDestroyWindow(Display* d, Window w) { return 0; }
int XFlush(Display* d) { return 0; }
int XSync(Display* d, Bool discard) { return 0; }

static Bool   detectable_repeat;
static XEvent queue[16];
static int    queue_count, queue_read;

void mock_set_detectable_repeat(Bool enabled) { detectable_repeat = enabled; }

Bool XkbSetDetectableAutoRepeat(Display* d, Bool enabled, Bool* supported)
{
    assert(enabled);
    *supported = detectable_repeat;
    return detectable_repeat;
}

static void queue_key(int type, Time time)
{
    queue[queue_count++] = (XEvent){
        .xkey = {.type    = type,
                 .display = (Display*)&width,
                 .window  = 2,
                 .keycode = 38,
                 .time    = time},
    };
}

void mock_queue_mouse(void)
{
    assert(queue_read == queue_count);
    queue_read = queue_count = 0;
    queue[queue_count++] =
        (XEvent){.xcrossing = {.type = EnterNotify, .x = 4, .y = 5}};
    queue[queue_count++] = (XEvent){
        .xbutton = {.type = ButtonPress, .button = Button1, .x = 6, .y = 7}};
    queue[queue_count++] =
        (XEvent){.xmotion = {.type = MotionNotify, .x = 8, .y = 9}};
    queue[queue_count++] =
        (XEvent){.xcrossing = {.type = LeaveNotify, .x = -1, .y = 9}};
    queue[queue_count++] = (XEvent){
        .xbutton = {.type = ButtonRelease, .button = Button1, .x = -2, .y = 9}};
}

void mock_queue_keyboard(void)
{
    assert(queue_read == queue_count);
    queue_read = queue_count = 0;
    queue_key(KeyPress, 100);
    if (!detectable_repeat) {
        queue_key(KeyRelease, 500);
    }
    queue_key(KeyPress, 500);
    queue_key(KeyRelease, 600);
    queue_key(KeyPress, 620);
    queue_key(KeyRelease, 650);

    // Focus returns while A is already held. Repeats still type characters.
    queue[queue_count++] = (XEvent){
        .xkeymap = {.type       = KeymapNotify,
                    .key_vector = {[38 / 8] = 1 << (38 % 8)}},
    };
    if (!detectable_repeat) {
        queue_key(KeyRelease, 1100);
    }
    queue_key(KeyPress, 1100);
    queue_key(KeyRelease, 1200);
}

int XPending(Display* d) { return queue_count - queue_read; }

int XNextEvent(Display* d, XEvent* event)
{
    assert(queue_read < queue_count);
    *event = queue[queue_read++];
    return 0;
}

int XPeekEvent(Display* d, XEvent* event)
{
    assert(queue_read < queue_count);
    *event = queue[queue_read];
    return 0;
}

KeySym XLookupKeysym(XKeyEvent* event, int index)
{
    assert(event->keycode == 38);
    return XK_a;
}

int XLookupString(XKeyEvent*      event,
                  char*           buffer,
                  int             length,
                  KeySym*         symbol,
                  XComposeStatus* status)
{
    assert(event->keycode == 38 && length > 0);
    buffer[0] = 'a';
    *symbol   = XK_a;
    return 1;
}
