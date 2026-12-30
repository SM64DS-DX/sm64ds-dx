// --wav: the run's sound as a WAV file; and reading one (the voice pack).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

extern std::vector<int16_t> g_wav;    // --wav: everything, for the file
void write_wav(const std::string &path, uint32_t rate = 32768);
// A WAV file's samples as they are (16-bit or 32-bit float PCM; channels averaged to one), no resampling:
// false if it is not one of those
bool read_wav(const std::string &path, std::vector<float> &mono, uint32_t &rate);
