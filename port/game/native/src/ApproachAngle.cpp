//cpp
/* Step an angle toward a target, and the linear approaches beside it.
 * Definitions run high address first so reverse emission is ROM order.
 *
 * leftovers:
 * - ApproachLinear2(int &) reads and writes the reference through an
 *   unsigned char *. A full-word store widens the byte the ROM keeps.
 * - ApproachAngle and UpdateAngle call __aeabi_idiv. The declaration is
 *   local; the host build has no divider.
 */

/* NATIVE (port only; port/game/game_rt.cpp): in a process converted to sub-steps (N to a DS step:
   60, 90, 120 fps) each of these does its share of a DS step -- a fixed step split into shares that
   add up exactly, a fraction of the gap taken over N times the divisor (the N come to within a hair
   of one DS step), the caps split likewise. */
extern "C" int sm64ds_half_step(void);
extern "C" int sm64ds_native_part(int);
extern "C" int sm64ds_native_n(void);
static inline int native_step(int v) { return sm64ds_native_part(v); }
static inline int native_div(int d) { return d * sm64ds_native_n(); }

#ifndef SM64DS_HOST
/* The host smoke build has no divider. These two call __aeabi_idiv. */
extern "C" int __aeabi_idiv(int a, int b);

extern "C" int ApproachAngle(short *cur, short target, int divisor, int band, int maxStep)
{
    divisor = native_div(divisor); band = native_step(band); maxStep = native_step(maxStep);
    int diff;
    short c;
    c = *cur;
    diff = (int)(((long long)(short)(target - c)));
    if (c != target) {
        int step = (short)__aeabi_idiv(diff, divisor);
        if (step > maxStep || step < -maxStep) {
            if (step > band) step = band;
            else if (step < -band) step = (short)-band;
            *cur = *cur + step;
        } else if (diff >= 0) {
            *cur = *cur + maxStep;
            if ((short)(target - *cur) <= 0) *cur = target;
        } else {
            *cur = *cur - maxStep;
            if ((short)(target - *cur) >= 0) *cur = target;
        }
    }
    return target - *cur;
}

void UpdateAngle(short &angle, short target, int divisor, short maxStep) {
    divisor = native_div(divisor); maxStep = (short)native_step(maxStep);
    short step = (short)(__aeabi_idiv((short)(target - angle), divisor));
    if (step > maxStep) {
        angle = angle + maxStep;
        return;
    }
    if (step < -maxStep) {
        angle = angle - maxStep;
    } else {
        angle = angle + step;
    }
}
#endif

int ApproachLinear2(int &ref, int target, int step)
{
    step = native_step(step);
    unsigned char *p = (unsigned char *)&ref;
    int cur;
    int ip;
    if (step != 0) {
        cur = *p;
        if (cur > target)
            step = (short)(-step);
        ip = (short)(cur + step);
        if (step * (ip - target) >= 0) {
            *p = (unsigned char)target;
            return 1;
        }
        *p = (unsigned char)ip;
    } else if (*p == target) {
        return 1;
    }
    return 0;
}

int ApproachLinear2(short &x, short target, short step)
{
    step = (short)native_step(step);
    if (step != 0) {
        if (x > target) step = -step;
        x += step;
        if (step * (x - target) >= 0) {
            x = target;
            return 1;
        }
    } else if (x == target) {
        return 1;
    }
    return 0;
}

int ApproachLinear(int &ref, int target, int step)
{
    step = native_step(step);
    if (step != 0) {
        if (ref > target)
            step = -step;
        ref = ref + step;
        if ((long long)step * (ref - target) >= 0) {
            ref = target;
            return 1;
        }
    } else if (ref == target) {
        return 1;
    }
    return 0;
}

bool ApproachLinear(short &x, short target, short step)
{
    step = (short)native_step(step);
    if (step != 0) {
        short d = (short)(x - target);
        if (d > 0) step = -step;
        x += step;
        d = (short)(x - target);
        if (step * d >= 0) {
            x = target;
            return true;
        }
    } else if (x == target) {
        return true;
    }
    return false;
}
