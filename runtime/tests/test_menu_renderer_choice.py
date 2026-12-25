"""A renderer picked in the in-game menu waits for the next start: another
video change made before that start must not save the running renderer over it.

Runs the production psx_video_apply_live() against settings kept in memory."""
import argparse, subprocess, tempfile
from pathlib import Path
from test_netplay_load_apply_flow import function_body

ap = argparse.ArgumentParser()
ap.add_argument('--cxx', required=True)
args = ap.parse_args()
runtime = Path(__file__).resolve().parents[1]
source = (runtime / 'src/main.cpp').read_text(encoding='utf-8')
overlay = (runtime / 'src/host_overlay.c').read_text(encoding='utf-8')
changes = 'unsigned psx_host_video_live_changes(const PsxHostVideoSettings *a,'
apply = 'extern "C" unsigned psx_video_apply_live(const PsxHostVideoSettings *next)'

fixture = r'''
#include "host_overlay.h"
#include "host_enhancements.h"
#include <cstdio>
#include <map>
#include <string>
namespace PSXRecompV4 {
struct UserSettings {
    bool parse_error = false;
    int fullscreen = 0, vsync = 1, renderer = 0;
    bool frame_generation = false, render_thread = false, present_thread = false;
    bool has_fullscreen = false, has_vsync = false, has_renderer = false;
    bool has_frame_generation = false, has_render_thread = false, has_present_thread = false;
    std::map<std::string, std::string> extra_player_settings;
};
static UserSettings file;
static UserSettings load_user_settings(const std::string &) { return file; }
static bool save_user_settings(const std::string &, const UserSettings &s) { file = s; return true; }
}
static std::string g_overlay_settings_path = "settings.toml";
static PsxHostVideoSettings running, g_video_boot;
static struct { struct { int video_vsync; } values; } g_mod_owned_baseline;
static int s_window_fullscreen, g_fullscreen, g_fullscreen_run, g_video_vsync, g_frame_generation;
static int g_video_internal_res, g_video_dynres;
static bool g_gl_active = true;
static void *sdl_window;
extern "C" void psx_video_current(PsxHostVideoSettings *v) { *v = running; }
static int psx_netplay_active() { return 0; }
static int psx_window_fullscreen_set(void *, int *, int) { return 0; }
static void apply_present_cadence() {}
static void log_present_cadence() {}
static int video_resolution_apply_live(int, int, int) { return 1; }
static void gl_renderer_set_frame_generation(int) {}
static void menu_settings_refresh(const PSXRecompV4::UserSettings &) {}
static unsigned video_restart_bits(const PsxHostVideoSettings *, const PsxHostVideoSettings *) { return 0; }
''' + changes + ' const PsxHostVideoSettings *b) {' + function_body(overlay, changes) + '}\n' \
    + apply + ' {' + function_body(source, apply) + r'''}
enum { OPENGL = 1, VULKAN = 2 };
static int failed;
static void expect(const char *what, int want) {
    const int got = PSXRecompV4::file.renderer;
    std::printf("%s: renderer %d saved, expected %d\n", what, got, want);
    failed |= got != want;
}
int main() {
    running.renderer = OPENGL;
    running.vsync = 1;
    running.internal_resolution = PSX_IR_NATIVE;
    PSXRecompV4::file.renderer = VULKAN;   /* setting_set("video.renderer", "vulkan") */
    PSXRecompV4::file.has_renderer = true;

    PsxHostVideoSettings next = running;   /* video_get, one change, video_apply */
    next.vsync = 0;
    psx_video_apply_live(&next);
    expect("vulkan picked, then VSync changed", VULKAN);
    if (PSXRecompV4::file.vsync != 0) failed = 1;
    running.vsync = 0;

    /* A menu that changes the renderer itself, and back again. */
    next = running;
    PSXRecompV4::file.renderer = OPENGL;
    next.renderer = VULKAN;
    psx_video_apply_live(&next);
    expect("video_apply with vulkan", VULKAN);
    next.renderer = OPENGL;
    psx_video_apply_live(&next);
    expect("video_apply back to opengl", OPENGL);
    if (!failed) std::puts("menu renderer choice: kept until the next start PASS");
    return failed;
}
'''
with tempfile.TemporaryDirectory(prefix='psx-menu-renderer-') as d:
    cpp, exe = Path(d) / 'choice.cpp', Path(d) / 'choice.exe'
    cpp.write_text(fixture, encoding='utf-8')
    subprocess.run([args.cxx, '-std=c++17', '-O2', '-I' + str(runtime / 'include'), str(cpp), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
