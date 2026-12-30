// The command line (options.h).
#include "core/app/options.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "core/input/replay.h"
#include "core/settings/settings.h"
#include "core/app/pacing.h"

Options g_opt;

void parse_args(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        const std::string k = argv[i];
        if (k == "--swap") { g_opt.swap = true; g_set.swap = 1; continue; }
        if (k == "--follow-3d") { g_opt.follow_3d = true; continue; }
        if (k == "--windowed") { g_opt.windowed = true; continue; }
        // -Key value: not ours -- on the Mac, Cocoa's per-run defaults (-AppleLanguages "(fr)" pretends the system's language)
        if (k.size() > 1 && k[0] == '-' && k[1] != '-') { ++i; continue; }
        if (i + 1 >= argc) { std::fprintf(stderr, "sm64ds: %s needs a value\n", k.c_str()); std::exit(64); }
        const char *v = argv[++i];
        if (k == "--frames") g_opt.frames = std::atoi(v);
        else if (k == "--shot") g_opt.shot = v;
        else if (k == "--shot-every") g_opt.shot_every = std::atoi(v);
        else if (k == "--level") g_opt.level = std::atoi(v);
        else if (k == "--layout") g_set.layout = g_opt.layout = (Layout)std::clamp(std::atoi(v), 1, 5);
        else if (k == "--size") std::sscanf(v, "%dx%d", &g_opt.width, &g_opt.height);
        else if (k == "--pointer") std::sscanf(v, "%f,%f", &g_opt.pointer_x, &g_opt.pointer_y);
        else if (k == "--replay") g_opt.replay = v;
        else if (k == "--hires") g_set.resolution = std::atoi(v) != 0 ? 5 : 0;
        else if (k == "--filter") g_set.texfilter = std::atoi(v) != 0;
        else if (k == "--pack") g_set.texpack = std::atoi(v) != 0;
        else if (k == "--materials") g_set.materials = std::atoi(v) != 0;
        else if (k == "--set") {   // --set key=value: any row of the in-game menu (settings.h)
            const std::string kv = v;
            const size_t eq = kv.find('=');
            bool found = false;
            // (the rows Resolution and Upscaling replaced: still taken -- tests/golden.py's sets)
            if (eq != std::string::npos && (kv.substr(0, eq) == "hires" || kv.substr(0, eq) == "upscale")) {
                static int old_h = 1, old_u = 0;
                (kv.substr(0, eq) == "hires" ? old_h : old_u) = std::atoi(kv.c_str() + eq + 1);
                resolution_from_old(old_h, old_u);
                g_cli_set.insert("resolution");
                g_cli_set.insert("upscaler");
                found = true;
            }
            for (SettingTab &t : settings_tabs())
                for (SettingRow &r : t.rows)
                    if (eq != std::string::npos && kv.substr(0, eq) == r.key) {
                        const char *val = kv.c_str() + eq + 1;
                        // (language takes its code too: --set language=fr, as SM64DS_LANG)
                        *r.value = kv.substr(0, eq) == "language" && language_row(val) >= 0 ? language_row(val) : setting_fix(r, std::atoi(val));
                        found = true;
                        g_cli_set.insert(r.key);
                    }
            if (found && kv.substr(0, eq) == "preset") settings_preset_apply(g_set.preset, false);   // (its rows, this run)
            else if (found && kv.substr(0, eq) == "raytrace") settings_raytrace_apply(g_set.raytrace, false);
            else if (found && kv.substr(0, eq) == "ds_original") settings_ds_apply(g_set.ds_original, false);
            else if (found) settings_preset_sync();
            if (!found) { std::fprintf(stderr, "sm64ds: no setting %s\n", v); std::exit(64); }
        }
        else if (k == "--wav") g_opt.wav = v;
        else if (k == "--vs-host") { g_opt.vs_host = true; g_opt.vs_port = static_cast<uint16_t>(std::atoi(v)); }
        else if (k == "--vs-join") g_opt.vs_join = v;
        else if (k == "--vs-player") g_opt.vs_player = std::atoi(v);
        else if (k == "--split") {   // split screen VS for N: straight to the VS lobby, N players chosen on its board (as SM64DS_VS_CHOICE)
            setenv("SM64DS_VS_CHOICE", std::to_string(std::clamp(std::atoi(v), 2, 4) - 1).c_str(), 0);
            setenv("SM64DS_SCENE", "6@200", 0);
        }
        else if (k == "--vs-lobby") { if (std::atoi(v)) setenv("SM64DS_SCENE", "6@200", 1); }   // straight to the VS lobby once the game is up
        else if (k == "--audio") g_opt.audio = std::atoi(v) != 0;
        else if (k == "--spatial") g_set.spatial = std::atoi(v) != 0 ? 1 : 2;
        else if (k == "--native-effects") g_set.native_effects = std::atoi(v) != 0;
        else if (k == "--audio-quality") g_set.audio_quality = std::clamp(std::atoi(v), 0, 2);
        else if (k == "--reverb") g_set.reverb = std::atoi(v) != 0;
        else if (k == "--press") {   // --press MASK@F[+D], MASK in DS button bits (hex ok)
            Press pr{0, 0, 6};
            char *end = nullptr;
            pr.keys = (uint32_t)std::strtoul(v, &end, 0);
            if (end && *end == '@') std::sscanf(end + 1, "%d+%d", &pr.frame, &pr.frames);
            g_opt.presses.push_back(pr);
        }
        else if (k == "--camera") {
            StickHold h{0, 0, 0, 6};   // --camera X@F+D, or X,Y@F+D (Y: up and down)
            if (std::sscanf(v, "%d,%d@%d+%d", &h.x, &h.y, &h.frame, &h.frames) < 3) {
                h.y = 0;
                std::sscanf(v, "%d@%d+%d", &h.x, &h.frame, &h.frames);
            }
            g_opt.cams.push_back(h);
        }
        else if (k == "--pstick") {
            StickHold h{0, 0, 0, 6};
            std::sscanf(v, "%d,%d@%d+%d", &h.x, &h.y, &h.frame, &h.frames);
            g_opt.psticks.push_back(h);
        }
        else if (k == "--stick") {
            StickHold h{0, 0, 0, 6};
            std::sscanf(v, "%d,%d@%d+%d", &h.x, &h.y, &h.frame, &h.frames);
            g_opt.sticks.push_back(h);
        }
        else if (k == "--tap") {
            Tap t{0, 0, 0, 6};
            std::sscanf(v, "%d,%d@%d+%d", &t.x, &t.y, &t.frame, &t.frames);
            g_opt.taps.push_back(t);
        } else { std::fprintf(stderr, "sm64ds: unknown option %s\n", k.c_str()); std::exit(64); }
    }
    if (std::getenv("SM64DS_AUTO_PRESET")) preset_probe_start();   // (testing: picked from SM64DS_BENCH's measurements)
}
