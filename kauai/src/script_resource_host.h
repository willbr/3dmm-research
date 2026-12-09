#ifndef KAUAI_SCRIPT_RESOURCE_HOST_H
#define KAUAI_SCRIPT_RESOURCE_HOST_H
#include "mm/script_compile.h"
#include "mm/script_resource.h"
#include "handle_services.h"

struct ScriptLexerSource
{
    PLexerBase lexer;
    PMSNK sink;
    Token token;

    MMScriptInput Input(int dialect);
    static void Report(void *context, int reason);
};

void ReportScriptCompileError(PString file, LegacyLong line, LegacyLong column, PMSNK sink, int reason);

static inline const MMScriptHost &ScriptHost()
{
    static const MMScriptHost host = {
        nullptr, nullptr, KauaiResourceObjectAllocator(), KauaiCopyAllocator(), koskCur, sizeof(achar),
        [](void *, const void *input, size_t bytes, int encoding, void *out, size_t capacity) -> size_t {
            return CchTranslateRgb(const_cast<void *>(input), bytes, encoding, static_cast<achar *>(out), capacity);
        },
        [](void *, void *out, size_t bytes) { TrashPvCb(out, static_cast<LegacyLong>(bytes)); },
#ifdef DEBUG
        MarkPv
#else
        nullptr
#endif
    };
    return host;
}

static inline void WriteScriptListing(PMSNK sink, const void *text, MMU32 length, int endLine)
{
    String fragment;
    if (length)
        fragment.SetRgch(const_cast<achar *>(static_cast<const achar *>(text)), length);
    if (endLine)
        sink->ReportLine(fragment.Psz());
    else
        sink->Report(fragment.Psz());
}

static inline void ReportScriptListingError(PMSNK sink, const char *message)
{
    if (!sink || !message)
        return;
    ZString line;
    size_t i = 0;
    for (; i < kcchMaxStn && message[i]; ++i)
        line[i] = static_cast<achar>(message[i]);
    line[i] = 0;
    sink->ReportLine(line);
}
#endif
