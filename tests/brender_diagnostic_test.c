/* Core diagnostics: no GUI or application replacement symbols. */
#include "brender.h"
#include "renderer_runtime.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* These are the documented host diagnostic callbacks for the Kauai allocator. */
void WarnProc(char *file, long line, char *message)
{
    fprintf(stderr, "%s:%ld: %s\n", file, line, message);
}
int FAssertProc(char *file, long line, char *message, void *data, long length)
{
    WarnProc(file, line, message);
    exit(1);
    return 0;
}
static int warnings, alternative_warnings;
static void BR_CALLBACK Capture(char *message)
{
    (void)message;
    ++warnings;
}
static void BR_CALLBACK Alternative(char *message)
{
    (void)message;
    ++alternative_warnings;
}
static br_diaghandler capture = {"test", Capture, Capture};
static br_diaghandler alternative = {"alternative", Alternative, Alternative};

int main(int argc, char **argv)
{
    char owner, other;
    br_material *material;
    if (argc > 1 && strcmp(argv[1], "fatal") == 0)
    {
        if (!mm_brender_runtime_open(&owner, NULL))
            return 2;
        BrFailure("core fatal diagnostic");
        return 1;
    }
    BrDiagHandlerSet(&capture);
    if (!mm_brender_runtime_open(&owner, NULL))
        return 2;
    material = BrMaterialAdd(BrMaterialAllocate("runtime test"));
    if (!material || !mm_brender_runtime_open(&owner, &alternative) ||
        mm_brender_runtime_open(&other, &alternative))
        return 2;
    mm_brender_runtime_close(&other);
    BrWarning("captured");
    if (warnings != 1 || alternative_warnings || BrMaterialFind("runtime test") != material)
        return 3;
    BrMaterialRemove(material);
    BrMaterialFree(material);
    mm_brender_runtime_close(&owner);
    mm_brender_runtime_close(&owner);
    if (!mm_brender_runtime_open(&other, &alternative))
        return 4;
    BrWarning("captured by the override");
    mm_brender_runtime_close(&other);
    if (alternative_warnings != 1 || BrDiagHandlerSet(NULL) != &capture)
        return 5;
    if (!mm_brender_runtime_open(&owner, NULL))
        return 6;
    BrWarning("core warning diagnostic");
    mm_brender_runtime_close(&owner);
    return 0;
}
