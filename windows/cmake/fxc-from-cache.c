/* Stands in for fxc while qsb -c runs (qsb-fxc.cmake): qsb gives fxc 30 s,
 * so the kernel was compiled beforehand by the real fxc, without a limit.
 * Called as fxc /nologo /E main /T cs_5_0 /Fo OUT IN. If IN is the HLSL that
 * was compiled (FLX_FXC_HLSL), the DXBC made from it (FLX_FXC_DXBC) is copied
 * to OUT; anything else fails, and qsb then keeps the source, which
 * qsb-fxc.cmake turns into a failed build. The two are compared without
 * carriage returns (qsb -x and qsb's own file for fxc can differ in line
 * ends on Windows; fxc compiles both alike). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *slurp(const char *path, long *size)
{
    FILE *f = path ? fopen(path, "rb") : NULL;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    *size = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *bytes = malloc(*size > 0 ? (size_t)*size : 1);
    if (bytes && fread(bytes, 1, (size_t)*size, f) != (size_t)*size) {
        free(bytes);
        bytes = NULL;
    }
    fclose(f);
    return bytes;
}

/* the bytes without '\r', in place; their new count */
static long withoutReturns(char *bytes, long size)
{
    long kept = 0;
    for (long i = 0; i < size; ++i)
        if (bytes[i] != '\r')
            bytes[kept++] = bytes[i];
    return kept;
}

int main(int argc, char **argv)
{
    const char *out = NULL;
    for (int i = 1; i + 1 < argc; ++i)
        if (strcmp(argv[i], "/Fo") == 0)
            out = argv[i + 1];
    if (!out || argc < 2)
        return 2;
    long asked = 0, compiled = 0, size = 0;
    char *in = slurp(argv[argc - 1], &asked);
    char *hlsl = slurp(getenv("FLX_FXC_HLSL"), &compiled);
    char *dxbc = slurp(getenv("FLX_FXC_DXBC"), &size);
    if (in)
        asked = withoutReturns(in, asked);
    if (hlsl)
        compiled = withoutReturns(hlsl, compiled);
    if (!in || !hlsl || !dxbc || asked != compiled || memcmp(in, hlsl, (size_t)asked) != 0) {
        fprintf(stderr, "fxc-from-cache: %s (%ld bytes) is not the HLSL compiled beforehand (%ld bytes)\n",
                argv[argc - 1], asked, compiled);
        return 1;
    }
    FILE *f = fopen(out, "wb");
    if (!f || fwrite(dxbc, 1, (size_t)size, f) != (size_t)size)
        return 1;
    fclose(f);
    return 0;
}
