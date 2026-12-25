/* A GL context the driver took away (Android, while the app is off the screen)
 * and its replacement, on a real, hidden OpenGL context: the guest's VRAM is
 * the same right after, and the same scene gives the same pixels as before,
 * at 1x / 4x / native-wide, with the render thread off and on, whether the old
 * context is healthy or gone. Original source-owned scene; no retail payload. */
#define PSX_TEST_SCENE_ONLY
#include "test_gl_dithering.c"

int main(void) {
    if (SDL_Init(SDL_INIT_VIDEO) != 0) { fprintf(stderr, "SKIP no video\n"); return 77; }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
#if defined(__APPLE__)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
#endif
    SDL_Window *win = SDL_CreateWindow("Context restart hidden test", 0, 0, 320, 240,
                                       SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    if (!win) { fprintf(stderr, "SKIP no window\n"); return 77; }
    gr_set_backend(GR_BACKEND_OPENGL);
    gr_init(vram);
    gr_set_scale(k_test_scale);
    gl_renderer_set_swap_interval(0);
    if (!gl_renderer_init_context(win)) { fprintf(stderr, "SKIP no GL context\n"); return 77; }
    textures();
    gr_wide_configure(426, 53);
    static uint16_t before[1024 * 512];

    for (int pass = 0; pass < 4; pass++) {
        const int lost = pass & 1, threaded = pass >> 1;
        char what[64];
        snprintf(what, sizeof what, "%s context, render thread %s", lost ? "lost" : "healthy", threaded ? "on" : "off");
        if (threaded) check(gl_renderer_render_thread_start(2) == 1, "render thread started");
        scene(1, 0);
        gl_renderer_sync_cpu();          /* what leaving the app does */
        const Shot a = shot();
        memcpy(before, nat, sizeof before);
        if (lost) {
            /* SDL makes a new context and leaves it current. */
            SDL_GLContext fresh = SDL_GL_CreateContext(win);
            check(fresh && SDL_GL_MakeCurrent(win, fresh) == 0, "replacement context");
        }
        check(gl_renderer_restart_context() == 1, what);
        gl_renderer_restage_vram_after_savestate();
        gl_renderer_invalidate_present();
        gr_vram_transfer_out(0, 0, 1024, 512, nat);
        int diff = 0;
        for (int i = 0; i < 1024 * 512; i++) diff += nat[i] != before[i];
        check(diff == 0, "guest VRAM survives");
        check(gr_scale() == k_test_scale, "scale survives");
        check(a.wide != 0, "there is a native-wide picture to compare");
        if (threaded) check(gl_renderer_render_thread_start(2) == 1, "render thread starts again");
        scene(1, 0);
        if (threaded) gl_renderer_render_thread_sync("restart");
        const Shot b = shot();
        if (threaded) gl_renderer_render_thread_stop();
        printf("%s: vram words changed=%d, scene native %d hires %d wide %d\n", what, diff,
               a.native == b.native, a.hires == b.hires, a.wide == b.wide);
        check(same(a, b), "the scene draws the same");
    }
    gl_renderer_shutdown();
    SDL_DestroyWindow(win);
    SDL_Quit();
    return failures ? 1 : 0;
}
