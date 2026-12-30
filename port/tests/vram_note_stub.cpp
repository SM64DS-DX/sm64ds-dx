// The smoke tests that link the heap's HAL (hal/heap_globals.cpp: MIi_CpuClear32 notes each fill for
// NTR_VRAM_LOG) without hal/model_host.cpp, which defines the note: here it notes nothing.
extern "C" void ntr_vram_note(const char *, const void *, const void *, int) {}
