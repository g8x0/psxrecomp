"""Alt+Enter goes back to the fullscreen mode picked in the in-game menu.

Runs the production menu code and the production hotkey code of main.cpp
against a window that only remembers its mode."""
import argparse, subprocess, tempfile
from pathlib import Path
from test_netplay_load_apply_flow import function_body

ap = argparse.ArgumentParser()
ap.add_argument('--cxx', required=True)
args = ap.parse_args()
runtime = Path(__file__).resolve().parents[1]
source = (runtime / 'src/main.cpp').read_text(encoding='utf-8')
menu = (runtime / 'src/menu_player_settings.inc').read_text(encoding='utf-8')
setting = function_body(menu, '} else if (id == "video.fullscreen") {')
hotkey = function_body(source, 'host_keymap_match_event(HOST_KEYMAP_FULLSCREEN,')
at = source.index('    if ((m & PSX_VIDEO_LIVE_FULLSCREEN) &&')
video = source[at:source.index('{', at)] + '{' + function_body(source[at:], 'if ((m &') + '}\n'

fixture = r'''
#include "host_overlay.h"
#include <cstdio>
#include <initializer_list>
struct Window { int mode; };
static Window s_window_fullscreen;
static void *sdl_window;
static int g_fullscreen, g_fullscreen_run;
static int psx_window_fullscreen_set(void *, Window *w, int mode) { w->mode = mode; return 0; }
static void apply_present_cadence() {}
static void log_present_cadence() {}
static void host_osd_push(const char *, int) {}
static void setting_set(int number) {''' + setting + r'''}
static void video_apply(int mode) {
    PsxHostVideoSettings cur{}, value{}, *next = &value;
    cur.fullscreen = s_window_fullscreen.mode;
    next->fullscreen = mode;
    const unsigned m = cur.fullscreen != mode ? PSX_VIDEO_LIVE_FULLSCREEN : 0u;
''' + video + r'''}
static void alt_enter() {''' + hotkey + r'''}
static int failed;
static void expect(const char *what, int want) {
    std::printf("%s: mode %d, expected %d\n", what, s_window_fullscreen.mode, want);
    failed |= s_window_fullscreen.mode != want;
}
int main() {
    for (auto pick : {setting_set, video_apply}) {
        const char *how = pick == setting_set ? "setting_set" : "video_apply";
        std::printf("%s\n", how);
        s_window_fullscreen.mode = g_fullscreen = 0;   /* starts in a window */
        pick(2);
        alt_enter();
        expect("  exclusive picked, Alt+Enter", 0);
        alt_enter();
        expect("  Alt+Enter again", 2);
        pick(1);
        alt_enter();
        alt_enter();
        expect("  borderless picked, Alt+Enter twice", 1);
    }
    if (!failed) std::puts("menu fullscreen choice: Alt+Enter returns to the picked mode PASS");
    return failed;
}
'''
with tempfile.TemporaryDirectory(prefix='psx-menu-fullscreen-') as d:
    cpp, exe = Path(d) / 'choice.cpp', Path(d) / 'choice.exe'
    cpp.write_text(fixture, encoding='utf-8')
    subprocess.run([args.cxx, '-std=c++17', '-O2', '-I' + str(runtime / 'include'), str(cpp), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
