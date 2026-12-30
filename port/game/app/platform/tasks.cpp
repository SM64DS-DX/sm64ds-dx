// The tasks in use: the platform's, or ones a test run set (platform/platform.h).
#include "platform/platform.h"

namespace plat {

static Tasks *g_tasks = nullptr;   // (nullptr: the platform's)

Tasks &tasks() { return g_tasks ? *g_tasks : platform_tasks(); }
void set_tasks(Tasks *t) { g_tasks = t; }

}  // namespace plat
