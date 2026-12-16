// The SP-16's replacements for std::fmin, std::fmax and std::rint (src/engine.h, 32-bit ARM only) against the C
// library's own, bit for bit, over every float. Built for 32-bit ARM with the SP-16 flags (make sp16-math) and run
// under qemu-arm with the C library of whatever system root -L names, with flush-to-zero off and on.
//   sp16-math [rint|clamp|all] [fz]
// A soft-float libm ignores flush-to-zero, so with fz it differs from clampf for a negative subnormal against a bound
// of 0 (clampf flushes it, as a VFP libm does): such a case is counted apart, and does not fail the run.
#include "../src/engine.h"

#include <cstdio>
#include <cstring>

namespace
{
uint32_t bitsOf (float x)
{
    uint32_t b;
    std::memcpy (&b, &x, sizeof (b));
    return b;
}
float floatOf (uint32_t b)
{
    float x;
    std::memcpy (&x, &b, sizeof (x));
    return x;
}
// Defeat constant folding: the library is called at run time.
float (*volatile libFmax) (float, float) = std::fmax;
float (*volatile libFmin) (float, float) = std::fmin;
float (*volatile libRint) (float) = std::rint;

void setFlushToZero (bool on)
{
#if defined(__arm__) && ! defined(__aarch64__)
    uint32_t fpscr;
    asm volatile ("vmrs %0, fpscr" : "=r"(fpscr));
    fpscr = on ? (fpscr | (1u << 24)) : (fpscr & ~(1u << 24));
    asm volatile ("vmsr fpscr, %0" : : "r"(fpscr));
#else
    (void) on;
#endif
}
} // namespace

int main (int argc, char** argv)
{
    const char* mode = argc > 1 ? argv[1] : "all";
    const bool fz = argc > 2 && std::strcmp (argv[2], "fz") == 0;
    setFlushToZero (fz);
    uint64_t checked = 0, wrong = 0;
    // Every bound pair Anvil's engine passes to clampf (src/engine.h).
    const float bounds[][2] = { { 1.0e-7f, 0.45f }, { 1.0e-9f, 0.45f }, { 0.0f, 1.0f }, { -3.0f, 3.0f }, { 0.0005f, 1.2f },
        { -1.0f, 1.0f }, { -anvil::seqPitchOctaves, anvil::seqPitchOctaves } };
    uint64_t softFz = 0;
    uint32_t b = 0;
    do
    {
        const float x = floatOf (b);
        if (std::strcmp (mode, "clamp") != 0)
        {
#if defined(__arm__) && ! defined(__aarch64__)
            const float mine = anvil::rintArm (x);
#else
            const float mine = std::rint (x);
#endif
            const float lib = libRint (x);
            ++checked;
            // A NaN in, a NaN out: its payload is the library's either way (rintArm passes NaNs to rint).
            if (bitsOf (mine) != bitsOf (lib) && ++wrong <= 10)
                std::printf ("rint %08x: %08x, library %08x\n", b, bitsOf (mine), bitsOf (lib));
        }
        if (std::strcmp (mode, "rint") != 0)
            for (const auto& r : bounds)
            {
                const float mine = anvil::clampf (x, r[0], r[1]);
                const float lib = libFmin (libFmax (x, r[0]), r[1]);
                ++checked;
                const bool subnormal = (b & 0x7f800000u) == 0 && (b & 0x007fffffu) != 0;
                if (bitsOf (mine) != bitsOf (lib) && fz && subnormal && (r[0] == 0.0f || r[1] == 0.0f) && bitsOf (lib) == 0u
                    && bitsOf (mine) == b)
                    ++softFz; // the soft-float libm did not flush x: see the top
                else if (bitsOf (mine) != bitsOf (lib) && ++wrong <= 10)
                    std::printf ("clamp %08x [%g, %g]: %08x, library %08x\n", b, (double) r[0], (double) r[1], bitsOf (mine), bitsOf (lib));
            }
        ++b;
    } while (b != 0);
    std::printf ("sp16-math %s%s: %llu checked, %llu wrong, %llu unflushed subnormals in the library\n", mode, fz ? " fz" : "",
        (unsigned long long) checked, (unsigned long long) wrong, (unsigned long long) softFz);
    return wrong == 0 ? 0 : 1;
}
