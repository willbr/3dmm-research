/* Internal source diagnostics for the chunky compile driver. */
#ifndef MM_ENGINE_CHUNKY_DIAGNOSTICS_H
#define MM_ENGINE_CHUNKY_DIAGNOSTICS_H

#include "mm/chunky_assembly.h"

typedef struct MMChunkyDiagnosticSource
{
    const MMChunkyCompileDiagnostics *sink;
    const MMLexer *lexer;
} MMChunkyDiagnosticSource;

void mm_chunky_diagnostic_report(const MMChunkyDiagnosticSource *, int error,
                                 const char *ascii_detail, const MMStringValue *path);
void mm_chunky_diagnostic_script(void *, int reason);
void mm_chunky_diagnostic_limit(const MMChunkyDiagnosticSource *);
void mm_chunky_diagnostic_setup(const MMChunkyCompileHost *, int issue);

#endif
