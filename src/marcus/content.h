#ifndef MARCUS_CONTENT_H
#define MARCUS_CONTENT_H
#include "journal_owner.h"
#include "mm/content_vfs.h"
#include "mm/vmm_dependencies.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusContent MarcusContent;

/* Open stock content and then admit the movie. A null file opens stock
 * content alone. A failed open publishes a free()-owned diagnostic or null
 * for memory failure. The caller serializes access to the returned owner. */
MarcusContent *marcus_content_open(const MarcusFileLease *, const char *directory, char **diagnostic);
void marcus_content_close(MarcusContent *);

/* Load deferred content for a counted source name. Failure publishes a
 * free()-owned diagnostic or null for memory failure. */
int marcus_content_prepare_source(MarcusContent *, const char *name, size_t bytes, char **diagnostic);

/* Borrow from the content owner. Retain leases that must outlive the owner. */
MarcusFileLease *marcus_content_selected(const MarcusContent *);
const MarcusFileLease *marcus_content_archive(const MarcusContent *);
int marcus_content_is_bundled(const MarcusContent *);
const MMVmmDependencyList *marcus_content_dependencies(const MarcusContent *);
MMVfs *marcus_content_vfs(const MarcusContent *);

#ifdef __cplusplus
}
#endif
#endif
