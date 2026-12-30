// The Mac's tasks: libdispatch (platform/platform.h).
#include <dispatch/dispatch.h>

#include "platform/platform.h"

namespace plat {

namespace {
dispatch_queue_t global(Priority p) {
    return dispatch_get_global_queue(p == Priority::utility ? QOS_CLASS_UTILITY : QOS_CLASS_USER_INTERACTIVE, 0);
}

struct AppleJoin final : Join {
    dispatch_group_t g = dispatch_group_create();
    void wait() override { dispatch_group_wait(g, DISPATCH_TIME_FOREVER); }
};

struct AppleQueue final : Queue {
    dispatch_queue_t q;
    AppleQueue(const char *name, Priority p)
        : q(dispatch_queue_create(name, dispatch_queue_attr_make_with_qos_class(
                                            DISPATCH_QUEUE_SERIAL, p == Priority::utility ? QOS_CLASS_UTILITY : QOS_CLASS_USER_INTERACTIVE, 0))) {}
    void post(std::function<void()> f) override { dispatch_async(q, ^{ f(); }); }
    void wait() override { dispatch_sync(q, ^{}); }
};

struct AppleTasks final : Tasks {
    void parallel_for(size_t n, const std::function<void(size_t)> &f, Priority p) override {
        const std::function<void(size_t)> *fp = &f;
        dispatch_apply(n, p == Priority::inherit ? DISPATCH_APPLY_AUTO : global(p), ^(size_t i) { (*fp)(i); });
    }
    std::unique_ptr<Join> start(std::function<void()> f, Priority p) override {
        auto j = std::make_unique<AppleJoin>();
        dispatch_group_async(j->g, global(p), ^{ f(); });
        return j;
    }
    std::unique_ptr<Queue> serial(const char *name, Priority p) override { return std::make_unique<AppleQueue>(name, p); }
    void post_main(std::function<void()> f) override { dispatch_async(dispatch_get_main_queue(), ^{ f(); }); }
};
}  // namespace

Tasks &platform_tasks() {
    static AppleTasks t;
    return t;
}

}  // namespace plat
