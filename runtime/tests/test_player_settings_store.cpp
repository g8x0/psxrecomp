/* The saved player settings over the title's own values, in a build without
 * RECOMP_LAUNCHER (the in-game menu of such a build shows and saves them). */
#ifdef RECOMP_LAUNCHER
#error "this test covers the build without the launcher"
#endif
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "config_loader.h"
#include "player_settings.h"
#include "psx_path_utf8.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>
#include "../src/player_settings_store.inc"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>
#include <sys/resource.h>
#endif

/* Writing to this file fails while this object lives, like on a full disk. */
struct FailingWrites {
#ifdef _WIN32
    HANDLE file;
    explicit FailingWrites(const std::filesystem::path& path) {
        file = CreateFileW(path.c_str(), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        assert(file != INVALID_HANDLE_VALUE && LockFile(file, 0, 0, 1u << 20, 0));
    }
    ~FailingWrites() { CloseHandle(file); }
#else
    rlimit before{};
    explicit FailingWrites(const std::filesystem::path&) {
        std::signal(SIGXFSZ, SIG_IGN);
        assert(getrlimit(RLIMIT_FSIZE, &before) == 0);
        rlimit none = before;
        none.rlim_cur = 0;
        assert(setrlimit(RLIMIT_FSIZE, &none) == 0);
    }
    ~FailingWrites() { (void)setrlimit(RLIMIT_FSIZE, &before); }
#endif
};

int main() {
    const auto path = std::filesystem::temp_directory_path() /
        ("player-settings-store-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".toml");
    struct Cleanup { std::filesystem::path p; ~Cleanup() { std::error_code ec; std::filesystem::remove(p, ec); } } cleanup{path};
    const std::map<std::string, std::string> title = {
        {"video.internal_resolution", "4x"}, {"video.scanlines", "false"},
        {"video.texture_filtering", "bilinear"}, {"video.fov_scale", "1"}};

    /* No settings.toml: the title's values. */
    player_settings_configure(path, title);
    assert(s_player_setting_values == title);

    /* Saved values win, invalid ones do not. */
    { std::ofstream f(path); f << "settings_format = 2\n[video]\nscanlines = true\nfov_scale = 1.5\ntexture_filtering = \"wrong\"\n"; }
    player_settings_configure(path, title);
    assert(s_player_setting_values.at("video.scanlines") == "true");
    assert(s_player_setting_values.at("video.fov_scale") == "1.5");
    assert(s_player_setting_values.at("video.texture_filtering") == "bilinear");
    assert(s_player_setting_values.at("video.internal_resolution") == "4x");

    /* The in-game menu's settings: every one can be read, saved, reloaded and
     * removed again without touching the others. */
    player_settings_offer_devices(PSXRecompV4::kSpecialDevicesAll);
    int count = 0;
    const auto round_trip = [&](const PlayerSpec& spec) {
        const std::string id = PSXRecompV4::player_setting_id(spec);
        assert(player_menu_setting(id.c_str()));
        std::string value = "1";
        if (spec.kind == PlayerKind::Boolean) value = "true";
        else if (spec.kind == PlayerKind::Text) value = "cards";
        else if (spec.kind == PlayerKind::ResolutionFloor) value = "2x";
        else if (spec.kind == PlayerKind::Choice) value = std::string(spec.choices).substr(0, std::string(spec.choices).find(','));
        else if (spec.minimum > 1) value = player_setting_text((long long)spec.minimum);
        for (const char* other : {"50", "480"})  /* settings that take only some numbers */
            if (!player_menu_setting_accepts(spec, value)) value = other;
        assert(player_menu_setting_accepts(spec, value));
        PlayerPreferences prefs;
        prefs.auto_skip_fmv = prefs.has_auto_skip_fmv = true;
        player_setting_typed_set(prefs, id, value);
        assert(PSXRecompV4::save_user_settings(path, prefs));
        prefs = PSXRecompV4::load_user_settings(path);
        std::string back;
        if (!player_setting_typed_get(prefs, id, back) || back != value) {
            std::fprintf(stderr, "%s: saved '%s', read '%s'\n", id.c_str(), value.c_str(), back.c_str());
            assert(false);
        }
        player_setting_typed_erase(prefs, id);
        assert(PSXRecompV4::save_user_settings(path, prefs));
        prefs = PSXRecompV4::load_user_settings(path);
        assert(!player_setting_typed_get(prefs, id, back) && prefs.has_auto_skip_fmv);
        ++count;
    };
    for (const auto& spec : kMenuPlayerSettings) round_trip(spec);
    each_player_setting(round_trip);
    assert(count > 50);

    /* Quotation marks and backslashes in a text setting (a folder pasted with
     * its quotes, a player name) leave the file readable, or the next start
     * would ignore every setting in it. */
    PlayerPreferences quoted;
    quoted.volume = 40;
    quoted.has_volume = true;
    quoted.netplay_player_name = "The \"Duke\" \\o/";
    quoted.has_netplay_player_name = true;
    assert(player_menu_setting_accepts(*player_menu_setting("memcard.dir"), "\"D:/Saves\""));
    player_setting_typed_set(quoted, "memcard.dir", "\"D:/Saves\"");
    assert(quoted.memcard_dir == std::filesystem::u8path("D:/Saves"));
    quoted.memcard1_path = std::filesystem::u8path("D:/Saves/\"best\" card.mcd");
    quoted.has_memcard1_path = true;
    assert(PSXRecompV4::save_user_settings(path, quoted));
    quoted = PSXRecompV4::load_user_settings(path);
    assert(!quoted.parse_error && quoted.volume == 40);
    assert(quoted.netplay_player_name == "The \"Duke\" \\o/");

    /* A whole number written another way keeps its value. */
    PlayerPreferences volume;
    assert(player_menu_setting_accepts(*player_menu_setting("audio.volume"), "1e2"));
    player_setting_typed_set(volume, "audio.volume", "1e2");
    assert(volume.volume == 100);

    /* Fast-forward speed is kept in tenths, without binary rounding. */
    PlayerPreferences speed;
    std::string tenths;
    player_setting_typed_set(speed, "hotkeys.fast_forward_speed", "1.12");
    assert(player_setting_typed_get(speed, "hotkeys.fast_forward_speed", tenths) && tenths == "1.1");

    /* Refused: unknown ids, values out of range, a renderer or a device the
     * title does not offer. */
    assert(!player_menu_setting(nullptr) && !player_menu_setting("video.nope"));
    assert(!player_menu_setting_accepts(*player_menu_setting("audio.volume"), "101"));
    assert(!player_menu_setting_accepts(*player_menu_setting("hotkeys.fast_forward_speed"), "5.5"));
    assert(!player_menu_setting_accepts(*player_menu_setting("hotkeys.fast_forward_mode"), "off"));
    assert(!player_menu_setting_accepts(*player_menu_setting("video.window_width"), "100"));
    assert(!player_menu_setting_accepts(*player_menu_setting("video.renderer"), "vulkan"));
    s_player_settings_vulkan = true;
    assert(player_menu_setting_accepts(*player_menu_setting("video.renderer"), "vulkan"));
    player_settings_offer_devices(PSXRecompV4::kSpecialDevicesNone);
    assert(!player_menu_setting("controller.mouse_capture") && player_menu_setting("controller.anti_deadzone"));

    /* A save that cannot be written keeps the settings the player had, and
     * only a save that reached the file is reported as one. */
    PlayerPreferences kept;
    kept.volume = 40;
    kept.has_volume = true;
    assert(PSXRecompV4::save_user_settings(path, kept));
    bool saved;
    {
        FailingWrites failing(path);
        kept.volume = 70;
        saved = PSXRecompV4::save_user_settings(path, kept);
    }
    kept = PSXRecompV4::load_user_settings(path);
    std::fprintf(stderr, "failed save: reported %s, volume in the file %d\n",
                 saved ? "saved" : "not saved", kept.has_volume ? kept.volume : -1);
    assert(kept.has_volume && kept.volume == (saved ? 70 : 40));
    std::puts("player settings store: title values and saved choices without the launcher PASS");
}
