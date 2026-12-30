// The platform interfaces: what the core asks of the machine it runs on (port/docs/ARCHITECTURE.md,
// section 4). Each platform implements them (platform/apple/ for the Mac); the core names nothing else of the
// OS. They arrive one refactor step at a time: so far the clock (step 5), tasks (step 6), sound out, sound files,
// folders and the FFT (step 7), images, file times, the app's folders, preferences and file operations (step 8),
// saved numbers, what the machine can do, and a canvas for the menu (step 9), game controllers (step 11).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace plat {

// ---- the clock ----------------------------------------------------------------------------------------------
// Seconds, from a fixed start, never going back: for animation, pacing, timeouts and timing. The platform's
// (platform/apple/clock.mm: CACurrentMediaTime) unless a test run sets its own.
struct Clock {
    virtual double now() = 0;
    virtual ~Clock() = default;
};
Clock &platform_clock();      // the platform's own (each platform defines it)
Clock &clock();               // the one in use (platform/clock.cpp)
void set_clock(Clock *c);     // a test run's; nullptr: the platform's again. Set it before the threads start.
inline double now() { return clock().now(); }

// ---- tasks: work on other threads --------------------------------------------------------------------------
// The Mac's are libdispatch's (platform/apple/tasks.mm). Priority: inherit runs at the caller's (libdispatch's
// DISPATCH_APPLY_AUTO), interactive at the highest (QOS_CLASS_USER_INTERACTIVE: the picture waits on it), utility
// in the background (QOS_CLASS_UTILITY).
enum class Priority { inherit, interactive, utility };
struct Join {                 // one piece of work started on another thread (Tasks::start)
    virtual void wait() = 0;  // until it is done (at once if it is)
    virtual ~Join() = default;
};
struct Queue {                // a serial queue: what is posted runs in order, one at a time, on another thread
    virtual void post(std::function<void()> f) = 0;
    virtual void wait() = 0;  // until everything posted so far is done
    virtual ~Queue() = default;
};
struct Tasks {
    // f(0) .. f(n - 1), spread over the cores; returns when all are done
    virtual void parallel_for(size_t n, const std::function<void(size_t)> &f, Priority p) = 0;
    virtual std::unique_ptr<Join> start(std::function<void()> f, Priority p) = 0;
    virtual std::unique_ptr<Queue> serial(const char *name, Priority p) = 0;
    virtual void post_main(std::function<void()> f) = 0;   // on the main (window) thread, later
    virtual ~Tasks() = default;
};
Tasks &platform_tasks();      // the platform's own (each platform defines it)
Tasks &tasks();               // the one in use (platform/tasks.cpp)
void set_tasks(Tasks *t);     // a test run's; nullptr: the platform's again. Set it before the threads start.

// ---- sound out ----------------------------------------------------------------------------------------------
// The Mac's: AVAudioEngine (platform/apple/audio_out.mm). The game's mix (stereo) and the placed sounds (mono each,
// positioned in 3D) come from the core through an AudioFeed, read on the audio thread; then a stage reverb, an EQ,
// a peak limiter, the volume. Spatial: the mix as two virtual speakers in front (headphones: Apple's HRTF; on
// headphones that report head motion, the listener turns with the head).
enum class ReverbPreset { small_room, medium_room, large_hall, medium_hall, large_chamber, cathedral, plate };
struct AudioFeed {            // the core's side (called on the audio thread)
    // one render cycle's n frames, read by every source in that cycle (has_time: the device gave a time stamp;
    // time_valid: its sample time is valid)
    virtual void fill(bool has_time, bool time_valid, double sample_time, uint32_t n) = 0;
    virtual const float *channel(int c) = 0;   // the cycle's: 0, 1 the mix; 2 + i placed sound i
    virtual void meter(double rms, bool spatial) = 0;   // SM64DS_AUDIO_METER: the output's level, every ~2 s
    virtual ~AudioFeed() = default;
};
struct AudioOut {
    static constexpr int kPlaced = 22;   // placed sounds (the positioned effects, then the ambient bed's)
    virtual void set_spatial(bool on, bool headphones) = 0;   // headphones: the game's Headphones option
    virtual void set_quality(int q) = 0;                      // the EQ: 0 flat (Original), 1 Enhanced, 2 Cinematic
    virtual void set_volume(float v) = 0;                     // 0..1
    virtual void place(int i, float x, float y, float z) = 0; // listener space: x right, y up, -z ahead
    virtual void occlude(int i, float db) = 0;                // <= 0
    // the stage's reverb: load the preset (else keep the last), wet % (0 none), bypass
    virtual void set_reverb(ReverbPreset p, bool load, float wet, bool bypass) = 0;
    virtual void render_offline(uint32_t frames, std::vector<int16_t> &out) = 0;   // offline: frames of 48 kHz stereo
    virtual ~AudioOut() = default;
};
// nullptr: no sound out (printed). offline: no device, render_offline makes the output (SM64DS_AUDIO_RENDER)
std::unique_ptr<AudioOut> start_audio_out(AudioFeed &feed, bool offline, bool spatial, bool headphones, int quality);

// ---- sound files and folders -----------------------------------------------------------------------------------
// any sound file the platform reads (MP3, WAV, AIFF, CAF...) -> stereo at `rate` (mono to both), band-limited
bool decode_sound(const std::string &path, double rate, std::vector<float> out[2]);
// a folder's entries (names, hidden ones too), sorted by name (the Mac: NSString compare:); none if unreadable
std::vector<std::string> list_dir(const std::string &dir);

// ---- the app's folders, preferences, file operations ---------------------------------------------------------
// The Mac's: NSFileManager, NSUserDefaults, NSBundle, /usr/bin/ditto (platform/apple/files.mm).
std::string app_data_dir();     // the app's own data (the Mac: ~/Library/Application Support/SM64DS)
std::string resources_dir();    // the app's bundled resources ("" none)
std::string pref(const std::string &key);                          // a saved preference ("" if none)
void set_pref(const std::string &key, const std::string &value);
bool pref_int(const std::string &key, int &value);                 // a saved number (false: none saved)
void set_pref_int(const std::string &key, int value);
// The user's first preferred language, as the system gives it ("" if none): read at run time, on the machine the app
// runs on. Any form whose first two letters are the ISO 639-1 code will do -- "fr-FR" (the Mac, iOS: NSLocale
// preferredLanguages), "fr-FR" (Windows: GetUserDefaultLocaleName), "fr_FR.UTF-8" (Linux: LANGUAGE / LC_ALL /
// LC_MESSAGES / LANG), "fr" (Android: Locale.getDefault) -- core/settings language_row reads them all.
std::string system_language();
// Sets a variable in this process's environment (the Mac: setenv; Windows: _putenv_s). The game reads its
// SM64DS_* variables through the host's WASI environment (core/game/wasi_shim.cpp), built once as the game starts.
void set_env(const std::string &name, const std::string &value);
// This process's environment, "NAME=value" strings ending in a null (the Mac: _NSGetEnviron; POSIX: environ; Windows:
// _environ): core/game/wasi_shim.cpp picks the game's variables from it.
char **env_vars();
bool is_dir(const std::string &path);
bool make_dirs(const std::string &path);                           // with the folders above it
bool remove_path(const std::string &path);                         // a file, or a folder and all in it
bool copy_path(const std::string &from, const std::string &to);    // (to must not exist)
bool move_path(const std::string &from, const std::string &to);    // (to must not exist)
bool trash_path(const std::string &path);                          // to the Trash (recoverable), where there is one
enum class Unzip { ok, cannot_run, failed };
Unzip unzip(const std::string &zip, const std::string &dir);       // a .zip unpacked into dir
int process_id();

// ---- images and file times ------------------------------------------------------------------------------------
// The Mac's: ImageIO and CoreGraphics (platform/apple/images.mm). Pixels are 32-bit words 0xAARRGGBB (BGRA in memory).
// an image file (PNG...) as premultiplied 0xAARRGGBB, its colours through the platform's device RGB (what tri_fs expects)
bool load_image_premultiplied(const std::string &path, std::vector<uint32_t> &px, uint32_t &w, uint32_t &h);
// a PNG's own bytes as RGBA8 (R first), straight alpha, no colour management (data, not colour: indices, material
// maps); false unless 8-bit RGB or RGBA with straight alpha (said on stderr)
bool load_png_raw(const std::string &path, std::vector<uint8_t> &px, uint32_t &w, uint32_t &h);
void write_png_rgb(const std::string &path, const uint32_t *argb, uint32_t w, uint32_t h);    // alpha ignored: hidden colours show
void write_png_rgba(const std::string &path, const uint32_t *argb, uint32_t w, uint32_t h);   // with its alpha (straight)
double file_mtime(const std::string &path);   // seconds since 1970 (fractions too); 0: no such file

// ---- what the machine can do ----------------------------------------------------------------------------------
// The Mac's: Metal, MetalFX, NSScreen (platform/apple/caps.mm), found when asked.
struct MachineCaps {
    bool gpu = false;      // a GPU (its name in gpu_name)
    std::string gpu_name;
    int rt = 0;            // ray tracing: 0 none, 1 on the GPU's general cores, 2 in hardware
    bool upscaler = false; // the platform's spatial upscaler (MetalFX)
    bool hdr = false;      // a display with extended dynamic range
};
MachineCaps machine_caps();

// ---- a canvas: 2D drawing into pixels, for the menu ---------------------------------------------------------
// The Mac's: AppKit and CoreGraphics (platform/apple/canvas.mm). Coordinates in pixels, the origin at the bottom
// left, y up (AppKit's); text in the system font. end() gives premultiplied 0xAARRGGBB, top row first.
// a colour, and the space it is given in (the Mac's are AppKit's: calibrated RGB, calibrated white, generic gamma 2.2
// grey (colorWithWhite:), and the named white)
struct Rgba { enum Space { rgb, gray, gray22, white }; double r, g, b, a; Space space; };
inline Rgba rgb(double r, double g, double b, double a = 1) { return {r, g, b, a, Rgba::rgb}; }
inline Rgba gray(double w, double a = 1) { return {w, w, w, a, Rgba::gray}; }
inline Rgba gray22(double w, double a = 1) { return {w, w, w, a, Rgba::gray22}; }
inline Rgba white() { return {1, 1, 1, 1, Rgba::white}; }
struct Canvas {
    virtual void begin(int w, int h) = 0;   // all clear
    virtual void fill_round_rect(double x, double y, double w, double h, double radius, Rgba c) = 0;   // blended
    virtual void fill_rect_copy(double x, double y, double w, double h, Rgba c) = 0;   // replacing what is there
    virtual void text_size(const std::string &s, double size, bool bold, double &w, double &h) = 0;
    virtual void text(const std::string &s, double x, double y, double size, Rgba c, bool bold) = 0;   // (x, y) its bottom left
    virtual void text_box(const std::string &s, double x, double y, double w, double h, double size, Rgba c) = 0;   // wrapped
    virtual const std::vector<uint32_t> &end() = 0;
    virtual ~Canvas() = default;
};
std::unique_ptr<Canvas> make_canvas();

// ---- FFT --------------------------------------------------------------------------------------------------------
// A real FFT of n = 2^log2n points in the packed layout (vDSP's): n/2 complex bins, re[0] the DC term and im[0] the
// Nyquist term; unscaled (forward 2x, inverse n x the textbook's).
struct Fft {
    virtual void forward(const float *time, float *re, float *im) = 0;   // n real -> the packed half spectrum
    virtual void inverse(float *re, float *im, float *time) = 0;         // (re, im are overwritten)
    virtual void mul_add(const float *ar, const float *ai, const float *br, const float *bi, float *yr, float *yi,
                         size_t n) = 0;   // y += a * b, complex, n bins (bin 0 as complex: the caller fixes it)
    virtual ~Fft() = default;
};
std::unique_ptr<Fft> make_fft(int log2n);

// ---- game controllers -------------------------------------------------------------------------------------------
// The controllers with a gamepad's controls (platform/apple/input_gc.mm: GameController, and the Nintendo pads'
// Home and Capture from their own HID reports). A controller is a handle, 0 none; it keeps its number while the
// platform still knows the controller and is never reused -- held as a weak reference was: pad_live() turns
// false once the platform has let it go (after it is unplugged), pad_listed() as soon as it is no longer connected.
// What the app makes of the controls (DS buttons, the sticks) is core/input/mapper.
using Pad = uint32_t;
enum PadButton { pb_a, pb_b, pb_x, pb_y, pb_l, pb_r, pb_menu, pb_options, pb_home, pb_up, pb_down, pb_left, pb_right,
                 pb_zl, pb_zr, pb_lstick, pb_rstick,   // the triggers as buttons, the sticks' clicks (free for remapping)
                 pb_count };
struct PadState {
    bool pressed[pb_count] = {};   // by the platform's names: a Nintendo pad's by their labels (A the right-hand
                                   // button), the others' by position (A the bottom one)
    float lx = 0, ly = 0, rx = 0, ry = 0;   // the sticks, -1..1, y up
    float lt = 0, rt = 0;                   // the triggers, 0..1
    bool any = false;          // any of its buttons held (every button it has)
    bool named_home = false;   // a button named for home (home, guide, logo) held
    bool named_star = false;   // a button named for screenshots (share, capture, screenshot, star, create) held
    bool has_home = false;     // it has a Home button (the platform's own)
};
std::vector<Pad> pads();                  // the connected ones, in the platform's order
// test runs' scripted controllers (platform/test_pads.cpp, SM64DS_TEST_PADS): every backend's pad calls ask here first
bool test_pads_on();                      // scripted controllers in place of the real ones
bool test_pad(Pad p);                     // one of them
void test_pads_tick(unsigned long long frame);   // the game step their scripts go by
void test_pads_hold();                    // ... a DS frame with the game held (a board up): their scripts go on
std::vector<Pad> test_pads_list();
bool test_pad_listed(Pad p);
bool test_pad_state(Pad p, PadState &s);
std::string test_pad_vendor(Pad p);
std::string test_pad_id(Pad p);
Pad current_pad();                        // the platform's own "current" one, if it is a gamepad (0 none)
bool pad_live(Pad p);                     // the platform still knows it (as a weak reference not yet cleared)
bool pad_gamepad(Pad p);                  // ... and it has a gamepad's controls
bool pad_listed(Pad p);                   // connected: among pads()
bool pad_state(Pad p, PadState &s);       // its controls now; false (and s all clear): no gamepad
std::string pad_vendor(Pad p, const char *none);   // its name ("Pro Controller", "DualSense Wireless Controller"...)
std::string pad_kind(Pad p);              // its name and category, as "vendor category" (either "" if unknown)
std::string pad_id(Pad p);                // the system's id for this very controller ("" none): remap::individual_id says if it can be relied on
void pad_set_light(Pad p, int player);    // its player light (0..3), if it differs
std::string pad_symbol(Pad p, PadButton b);   // a button's symbol as the controller names it (SF Symbols: "a.circle", "circle.circle"...; "" none)
std::vector<std::string> pad_button_names(Pad p, bool held_only);   // its buttons by name (for traces)
bool pad_has_gyro(Pad p);
bool pad_rotation(Pad p, double &wx, double &wy);   // the gyro (radians / second; sensors started when asked); false: none
void pad_claim_home(Pad p);               // ask the system for its Home button's presses (SM64DS_HOME=always: alongside the system)
void pad_rumble(Pad p, int kind, float strength);   // one of the rumble patterns (platform/apple/rumble.mm's kinds) on its haptics
// The Nintendo pads' own reports (Home and Capture, which the platform's controller layer hands on late or never)
void hid_start();                         // once: listen
// live: go by these for this controller, not PadState's Home and named_star (a Nintendo pad, reports arriving). Pad 0:
// presses from pads that can't be told apart yet (nintendo_reports.h)
struct HidButtons { bool live = false, home = false, capture = false; };
HidButtons hid_buttons(Pad p);
void pads_window_seen(bool seen);         // the game's window can be seen: its controllers work with another app in front too

}  // namespace plat
