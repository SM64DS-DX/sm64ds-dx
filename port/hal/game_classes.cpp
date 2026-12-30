// Members the decomp declares but the ROM never had as separate functions:
// their vtable slots point at a base class's implementation. On the host the
// vtable needs a definition under the declared name, so each forwards to the
// function the ROM's slot holds.
#include "daDonketu_c.h"

// The Bully family (ov064): slots 3 and 9 of daDonketu_c's vtable are
// daOts_c::CleanupResources (0x02116ca0) and daOts_c::Render (0x02116cf0).
int daDonketu_c::CleanupResources() { return daOts_c::CleanupResources(); }
int daDonketu_c::Render() { return daOts_c::Render(); }
