// The actor framework on an Itanium-ABI host (clang: wasm32).
//
// MSVC needs actor_vtables.cpp / actor_ctor_bridge.cpp / cxxname_bridge.cpp:
// synthetic vtables in MSVC slot order and C-spelled forwarders. An Itanium
// host gets the real vtables from src/ and links the C spellings straight to
// the members, so it needs only what no src/ TU defines yet:
//
//  - the five process-list callbacks, ROM .data pointer-to-member constants
//    (data_02099f48..f70). Their bytes are ARM-EABI member pointers, so the
//    host takes the members' addresses instead. Decoded from the ROM:
//      f70 createPack  f48 executePack  f68 drawPack  f50 deletePack
//      f60 connectProc (the process tree's callback)
//  - per-actor file-holder constructors that the ROM aliases onto the shared
//    SharedFilePtr entry points (daKrb_c's model and animation handles).
#include <stdint.h>

#include "fBase_c.h"
#include "SharedFilePtr.h"
#include "daKrb_c.h"

// ---- process-list callbacks (src/fListNode.cpp declares them extern) ------
typedef int (fBase_c::*ProcessCallback)();
ProcessCallback data_02099f70 = &fBase_c::createPack;
ProcessCallback data_02099f48 = &fBase_c::executePack;
ProcessCallback data_02099f68 = &fBase_c::drawPack;
ProcessCallback data_02099f50 = &fBase_c::deletePack;

namespace ProcessTree {   // fListNode.cpp's private spelling of the tree callback
class Obj {
public:
    int dummy;
    void connect_thunk();
};
typedef void (Obj::*PMF)();
}
// The tree calls its callback as void(); connectProc returns int. ARM does
// not care; wasm checks call signatures exactly, so a void thunk sits between.
// The tree node's obj IS the fBase_c (fListNode.cpp: Node::obj at +0x10).
void ProcessTree::Obj::connect_thunk() { ((fBase_c *)this)->connectProc(); }
ProcessTree::PMF data_02099f60 = &ProcessTree::Obj::connect_thunk;

// ---- fBase_c::Process slot triples (src/runtime/actor/ActorBase.cpp) -------
// ROM .data again: twelve ARM-EABI virtual member pointers (adj bit 0 set,
// ptr = vtable offset), i.e. fBase_c virtual slots 0..11. Decoded:
//   create  ebc InitResources     ec4 BeforeInitResources     e94 AfterInitResources
//   delete  e8c CleanupResources  e7c BeforeCleanupResources  e84 AfterCleanupResources
//   execute ea4 Behavior          eac BeforeBehavior          eb4 AfterBehavior
//   draw    ecc Render            e74 BeforeRender            e9c AfterRender
// A few "before" hooks return int where the typedef says bool; the ROM calls
// them through the same slot either way, hence the casts.
typedef fBase_c::ProcessFunction PF;
typedef fBase_c::BeforeProcessFunction BF;
typedef fBase_c::AfterProcessFunction AF;
extern "C" {
PF data_02099ebc = (PF)&fBase_c::InitResources;
BF data_02099ec4 = (BF)&fBase_c::BeforeInitResources;
AF data_02099e94 = (AF)&fBase_c::AfterInitResources;
PF data_02099e8c = (PF)&fBase_c::CleanupResources;
BF data_02099e7c = (BF)&fBase_c::BeforeCleanupResources;
AF data_02099e84 = (AF)&fBase_c::AfterCleanupResources;
PF data_02099ea4 = (PF)&fBase_c::Behavior;
BF data_02099eac = (BF)&fBase_c::BeforeBehavior;
AF data_02099eb4 = (AF)&fBase_c::AfterBehavior;
PF data_02099ecc = (PF)&fBase_c::Render;
BF data_02099e74 = (BF)&fBase_c::BeforeRender;
AF data_02099e9c = (AF)&fBase_c::AfterRender;

void (*data_020a4b5c)(int actorID);   // a scene's create hook: none installed
}

// ---- SharedFilePtr entry points the file holders alias onto ------------------
// d_a_krb.cpp: "dExtSimpleModel_c handles construct through func_02017acc and
// destroy through func_02017ab4. Animation handles construct through
// SharedFilePtr::Construct and destroy through SharedFilePtr_Destruct_Anim."
// src/SharedFilePtr.cpp keeps these three behind #ifndef SM64DS_HOST (their
// bodies call the card-side func_02017e48/e34); the host forwards to the
// portable Construct/Release the HAL's file seam implements.
extern "C" {
// The whole game links src/SharedFilePtr.cpp's own entry points (all of them:
// it also builds the blocks these stand in for), so this family is slices-only.
#ifndef SM64DS_WHOLE_GAME
void *func_02017acc(void *self, unsigned int fileID) {
    ((SharedFilePtr *)self)->Construct(fileID);
    return self;
}
int func_02017ab4(int self) {
    ((SharedFilePtr *)(uintptr_t)self)->Release();
    return self;
}
int SharedFilePtr_Destruct_Anim(int self) {
    ((SharedFilePtr *)(uintptr_t)self)->Release();
    return self;
}
// the collision-file (KCL) and second model-file pairs, same seam
void *func_02017b4c(void *self, unsigned int fileID) {
    ((SharedFilePtr *)self)->Construct(fileID);
    return self;
}
int SharedFilePtr_Destruct_Clsn(int self) {
    ((SharedFilePtr *)(uintptr_t)self)->Release();
    return self;
}
void *func_02017ae4(void *self, unsigned int fileID) {
    ((SharedFilePtr *)self)->Construct(fileID);
    return self;
}
int func_02017a9c(int self) {
    ((SharedFilePtr *)(uintptr_t)self)->Release();
    return self;
}
#endif
// texture-sequence (BTP) handles, same seam. The whole game links
// src/SharedFilePtr.cpp's own pair instead.
#ifndef SM64DS_WHOLE_GAME
void *SharedFilePtr_Construct_TexSeq(void *self, unsigned int fileID) {
    ((SharedFilePtr *)self)->Construct(fileID);
    return self;
}
int SharedFilePtr_Destruct_TexSeq(int self) {
    ((SharedFilePtr *)(uintptr_t)self)->Release();
    return self;
}
#endif
}

// Per-actor file-holder members (KrbModelFilePtr, BmbAnimFile, ...) are
// generated from the manifests' undefined_symbol_aliases by
// port/tools/host_aliases.py and forward to the entry points above.

