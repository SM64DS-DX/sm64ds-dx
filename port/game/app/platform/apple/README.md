# platform/apple/: the Mac

The implementations of `platform/platform.h`'s interfaces on Apple's frameworks: the app and window
(AppKit, MTKView), input (GameController, IOKit HID), haptics (CoreHaptics), motion (CoreMotion),
audio out (AVAudioEngine), files and preferences (NSUserDefaults, NSOpenPanel, ditto), images and
sound files (ImageIO, AVAudioFile), the clock, tasks (libdispatch), FFT (vDSP), 2D drawing
(CoreGraphics).

The sources are listed in `SM64DS_PLATFORM_SOURCES` in `../../CMakeLists.txt`. What another system would need:
[ADDING_A_PLATFORM.md](../../../../docs/ADDING_A_PLATFORM.md).
