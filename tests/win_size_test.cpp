#include <cmath>
#include <cstdio>
#include <cstdlib>
#include "host/win_size.h"

int main() {
    struct Case {
        int dw, dh;
        float scale;
        int ew, eh;
    };
    const Case cases[] = {
        {3840, 2160, 1.0f, 1280, 720},
        {3840, 2160, 1.5f, 1920, 1080},
        {3840, 2160, 2.0f, 2560, 1440},
        {3840, 2160, 2.5f, 3200, 1800},
        {1920, 1080, 1.0f, 1280, 720},
        {1920, 1080, 1.25f, 1600, 900},
        {1920, 1080, 1.5f, 1613, 907},
        {1920, 1080, 2.0f, 1574, 886},
        {1920, 1080, 2.5f, 1536, 864},
        {1366, 768, 1.0f, 1152, 648},
        {1366, 768, 1.5f, 1114, 626},
        {1366, 768, 2.0f, 1075, 605},
        {1366, 768, 2.5f, 1037, 583},
        {3840, 2160, 0.5f, 1280, 720},
        {3840, 2160, std::nanf(""), 1280, 720},
    };
    int bad = 0;
    for (const Case& c : cases) {
        const int taskbar = int(std::lround(48 * (c.scale > 1.0f ? c.scale : 1.0f)));
        const int uw = c.dw, uh = c.dh - taskbar;
        const winsize::Size s = winsize::first_window(1280, 720, c.scale, uw, uh);
        bool ok = s.w == c.ew && s.h == c.eh && s.w <= uw && s.h <= uh;
        ok &= std::abs(s.w * 9 - s.h * 16) <= 16;
        printf("%4dx%-4d at %3.0f%% (usable %dx%d): %dx%d%s\n", c.dw, c.dh, double(c.scale) * 100, uw, uh, s.w, s.h,
               ok ? "" : "  <-- not as expected");
        bad += !ok;
    }
    const winsize::Size u = winsize::first_window(1280, 720, 2.0f, 0, 0);
    printf("usable area unknown at 200%%: %dx%d\n", u.w, u.h);
    bad += u.w != 2560 || u.h != 1440;
    printf("%s\n", bad ? "FAILED" : "all as expected");
    return bad ? 1 : 0;
}
