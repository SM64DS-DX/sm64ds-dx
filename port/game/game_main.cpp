// The whole game as a wasm32 reactor module. The host instantiates it and
// calls game_frame() (port/game/game_rt.cpp) once per displayed frame; the
// first call boots NitroMain.
