// Input recording and replay (replay.h).
#include "core/input/replay.h"

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <cstring>

#include "core/settings/settings.h"

bool g_pad_connected;
std::set<std::string> g_cli_set;
Recorder g_rec;
Replay g_replay;

void Recorder::open() {
    const char *env = std::getenv("SM64DS_RECORD");
    const std::string path = env ? env : std::string(SM64DS_REPO_ROOT) + "/build/last_run.inputs";
    // The last three sessions kept (.1 the one before this, then .2, .3), each with the save it
    // started from (.sav beside it): a session that went wrong -- the Mac froze -- replays frame-exact
    // even after the game was opened again
    const std::string base = path.substr(0, path.rfind('.'));
    for (int i = 3; i >= 1; --i) {
        const std::string from = i == 1 ? path : base + "." + std::to_string(i - 1) + ".inputs";
        std::rename(from.c_str(), (base + "." + std::to_string(i) + ".inputs").c_str());
        const std::string sfrom = i == 1 ? base + ".sav" : base + "." + std::to_string(i - 1) + ".sav";
        std::rename(sfrom.c_str(), (base + "." + std::to_string(i) + ".sav").c_str());
    }
    {   // the save as this session starts
        const char *sv = std::getenv("SM64DS_SAVE");
        const std::string save = sv ? sv : std::string(SM64DS_REPO_ROOT) + "/build/sm64ds.sav";
        if (FILE *in = std::fopen(save.c_str(), "rb")) {
            if (FILE *out = std::fopen((base + ".sav").c_str(), "wb")) {
                char buf[8192];
                size_t n;
                while ((n = std::fread(buf, 1, sizeof buf, in)) > 0) std::fwrite(buf, 1, n, out);
                std::fclose(out);
            }
            std::fclose(in);
        }
    }
    f = std::fopen(path.c_str(), "w");
    if (f) std::fprintf(f, "# frame keys touch_x touch_y touch [stick_x stick_y [camera [camera_tilt]]] -- sm64ds --replay\n");
    // (recorded with the file select's cursor awake on arrival: a replay without this line was made before it,
    //  when the first press there only woke the cursor -- it is replayed so, load below)
    if (f) std::fprintf(f, "# file-wake\n");
    // (every player's part recorded too, as "# do" and "# held" lines: core/session/team.h)
    if (f) std::fprintf(f, "# team\n");
}

void Recorder::note_state(unsigned frame, int players_now) {
    if (!f) return;
    bool any = false;
    if ((g_pad_connected ? 1 : 0) != pad_last) { pad_last = g_pad_connected; std::fprintf(f, "# pad %u %d\n", frame, pad_last); any = true; }
    const int players = players_now;
    if (players != players_last) { players_last = players; std::fprintf(f, "# players %u %d\n", frame, players); any = true; }
    size_t i = 0;
    for (SettingTab &t : settings_tabs())
        for (SettingRow &r : t.rows) {
            if (i == set_last.size()) set_last.push_back(INT_MIN);
            if (set_last[i] != *r.value) { set_last[i] = *r.value; std::fprintf(f, "# set %u %s=%d\n", frame, r.key, *r.value); any = true; }
            ++i;
        }
    if (any) std::fflush(f);
}

void Recorder::act(const char *name, std::initializer_list<int> v) {
    if (!f) return;
    std::fprintf(f, "# do %u %u %s", frame, held, name);
    for (int x : v) std::fprintf(f, " %d", x);
    std::fputc('\n', f);
    std::fflush(f);
}

void Recorder::stepped() {
    if (f && held) { std::fprintf(f, "# held %u %u\n", frame, held); std::fflush(f); }
    ++frame;
    held = 0;
}

void Recorder::note(unsigned frame, const InputState &s, int players_now) {
    note_state(frame, players_now);
    if (!f || (s.keys == last.keys && s.touch == last.touch && (!s.touch || (s.tx == last.tx && s.ty == last.ty)) &&
               s.sx == last.sx && s.sy == last.sy && s.cx == last.cx && s.cy == last.cy))
        return;
    if (s.cy || last.cy)
        std::fprintf(f, "%u %x %d %d %d %d %d %d %d\n", frame, s.keys, s.tx, s.ty, s.touch ? 1 : 0, s.sx, s.sy, s.cx, s.cy);
    else if (s.cx || last.cx)
        std::fprintf(f, "%u %x %d %d %d %d %d %d\n", frame, s.keys, s.tx, s.ty, s.touch ? 1 : 0, s.sx, s.sy, s.cx);
    else if (s.sx || s.sy || last.sx || last.sy)
        std::fprintf(f, "%u %x %d %d %d %d %d\n", frame, s.keys, s.tx, s.ty, s.touch ? 1 : 0, s.sx, s.sy);
    else
        std::fprintf(f, "%u %x %d %d %d\n", frame, s.keys, s.tx, s.ty, s.touch ? 1 : 0);
    std::fflush(f);
    last = s;
}

bool Replay::load(const std::string &path) {
    FILE *f = std::fopen(path.c_str(), "r");
    if (!f) return false;
    char line[128];
    bool file_wake = false;
    while (std::fgets(line, sizeof line, f)) {
        if (std::strncmp(line, "# file-wake", 11) == 0) file_wake = true;
        if (std::strncmp(line, "# team", 6) == 0) team = true;
        if (Act a{}; std::sscanf(line, "# do %u %u %15s %d %d %d %d %d %d", &a.frame, &a.held, a.name, &a.v[0], &a.v[1], &a.v[2], &a.v[3], &a.v[4], &a.v[5]) >= 3) {
            if (!std::strcmp(a.name, "pass")) passes.push_back({a.frame, a.v[0] & 3, a.v[1] != 0, (uint32_t)a.v[2]});
            else acts.push_back(a);
        }
        if (unsigned hf, hn; std::sscanf(line, "# held %u %u", &hf, &hn) == 2) holds.push_back({hf, hn});
        {
            unsigned sf;
            int v;
            char key[64];
            if (std::sscanf(line, "# pad %u %d", &sf, &v) == 2) states.push_back({sf, 0, "", v});
            else if (std::sscanf(line, "# players %u %d", &sf, &v) == 2) states.push_back({sf, 2, "", v});
            else if (std::sscanf(line, "# set %u %63[^=]=%d", &sf, key, &v) == 3) states.push_back({sf, 1, key, v});
        }
        unsigned frame, keys;
        int x, y, t, sx = 0, sy = 0, cx = 0, cy = 0;
        if (line[0] == '#' || std::sscanf(line, "%u %x %d %d %d %d %d %d %d", &frame, &keys, &x, &y, &t, &sx, &sy, &cx, &cy) < 5) continue;
        events.push_back({frame, InputState{keys, x, y, t != 0, sx, sy, cx, cy}});
    }
    std::fclose(f);
    // (an older recording: the file select's cursor woken by its own first press, as then -- else every frame
    //  after it shifts, the trailer's captures and the test routes with them; game_rt.cpp touchless_title)
    if (!file_wake && !std::getenv("SM64DS_FILE_WAKE")) setenv("SM64DS_FILE_WAKE", "-1", 1);
    return true;
}

void Replay::passes_before(unsigned frame) {
    for (; next_pass < passes.size() && passes[next_pass].frame <= frame; ++next_pass) pass_now[passes[next_pass].who] = passes[next_pass];
}
const Replay::Act *Replay::act_due(unsigned frame, unsigned held) {
    if (next_act >= acts.size()) return nullptr;
    const Act &a = acts[next_act];
    if (a.frame > frame || (a.frame == frame && a.held > held)) return nullptr;
    ++next_act;
    return &a;
}

unsigned Replay::held_before(unsigned frame) {
    while (next_hold < holds.size() && holds[next_hold].first < frame) ++next_hold;
    return next_hold < holds.size() && holds[next_hold].first == frame ? holds[next_hold].second : 0;
}

void Replay::apply_states(unsigned frame) {
    for (; next_state < states.size() && states[next_state].frame <= frame; ++next_state) {
        const State &st = states[next_state];
        if (st.kind == 0) g_pad_connected = st.value != 0;
        else if (st.kind == 2 && st.value > 1 && !warned_players && !team) {
            warned_players = true;
            std::fprintf(stderr, "sm64ds: replay: %d players from frame %u -- only player 1's input was recorded, "
                                 "the replay goes its own way from there\n", st.value, st.frame);
        } else if (st.kind == 1 && !g_cli_set.count(st.key))
            for (SettingTab &t : settings_tabs())
                for (SettingRow &r : t.rows)
                    if (st.key == r.key) *r.value = setting_usable(r, st.value);
    }
}

const InputState &Replay::at(unsigned frame) {
    apply_states(frame);
    while (next < events.size() && events[next].first <= frame) cur = events[next++].second;
    return cur;
}
