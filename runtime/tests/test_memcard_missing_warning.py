"""A memory card that cannot be opened or created is reported when the game
starts: without a word the game only finds an empty slot and cannot save.

Runs main.cpp's own card setup with the real memcard.c."""
import argparse, subprocess, tempfile
from pathlib import Path
from test_netplay_load_apply_flow import function_body

ap = argparse.ArgumentParser()
ap.add_argument('--cc', required=True)
ap.add_argument('--cxx', required=True)
args = ap.parse_args()
runtime = Path(__file__).resolve().parents[1]
source = (runtime / 'src/main.cpp').read_text(encoding='utf-8')
setup = function_body(source, '{\n        std::string mc1 = memcard1_path.string();')

fixture = r'''
#include "memcard.h"
#include <cstdio>
#include <filesystem>
#include <string>
#define PSX_MEMCARD_SLOTS 2
#define PSX_BOARD_EXTERNAL 0
static int warnings;
static std::string text;
static bool s_start_interactive = true;
static void launcher_warning(const char *, const std::string &msg) { ++warnings; text = msg; }
static void start(const std::filesystem::path &memcard_dir, bool memcard1_enabled, bool memcard2_enabled) {
    const std::filesystem::path memcard1_path, memcard2_path;
    const std::string memcard_dir_str = memcard_dir.string();
    const bool rematch_session = false;
    (void)rematch_session;
    warnings = 0;
    text.clear();
''' + setup + r'''}
static int failed;
static void expect(const char *what, int cards, int warned, bool names1, bool names2) {
    const int have = memcard_is_present(0) + memcard_is_present(1);
    const bool n1 = text.find("card1.mcd") != std::string::npos, n2 = text.find("card2.mcd") != std::string::npos;
    std::printf("%s: %d cards, %d warnings, expected %d and %d\n", what, have, warnings, cards, warned);
    failed |= have != cards || warnings != warned || n1 != names1 || n2 != names2;
}
int main(int, char **argv) {
    const std::filesystem::path root = argv[1];
    start(root / "saves", true, true);
    expect("usable folder", 2, 0, false, false);
    std::fclose(std::fopen((root / "file").string().c_str(), "wb"));
    start(root / "file" / "saves", true, true);
    expect("folder that cannot be made", 0, 1, true, true);
    start(root / "file" / "saves", true, false);
    expect("the same with slot 2 off", 0, 1, true, false);
    start(root / "file" / "saves", false, false);
    expect("the same with both slots off", 0, 0, false, false);
    s_start_interactive = false;
    start(root / "file" / "saves", true, true);
    expect("a scripted start: only the log", 0, 0, false, false);
    if (!failed) std::puts("missing memory card: reported at the start PASS");
    return failed;
}
'''
with tempfile.TemporaryDirectory(prefix='psx-card-warning-') as d:
    d = Path(d)
    (d / 'cards.cpp').write_text(fixture, encoding='utf-8')
    persistence = runtime.parent / 'external/shared-cores/recomp-persistence-core'
    include = ['-I' + str(runtime / 'include'), '-I' + str(persistence / 'include')]
    objects = []
    for c in (runtime / 'src/memcard.c', persistence / 'src/atomic_file.c'):
        objects.append(str(d / (c.stem + '.o')))
        subprocess.run([args.cc, '-O2', *include, '-c', str(c), '-o', objects[-1]], check=True)
    subprocess.run([args.cxx, '-std=c++17', '-O2', *include, str(d / 'cards.cpp'), *objects,
                    '-o', str(d / 'cards.exe')], check=True)
    subprocess.run([str(d / 'cards.exe'), str(d)], check=True)
