/* Host services for the shared block/handle policy. */
#ifndef KAUAI_HANDLE_SERVICES_H
#define KAUAI_HANDLE_SERVICES_H
#include "mm/block_owner.h"
class FileObject;
class Filename;
struct MMFileTextConverter;
struct MMFilenamePathHost;
const MMHandleServices *KauaiHandleServices();
const MMBlockFileServices *KauaiBlockFileServices();
// Working-file name arguments are MMFilenameValue views.
const MMBlockFileServices *KauaiWorkingFileServices();
MMFilenamePathHost KauaiFilenamePathHost();
void KauaiCopyBlockFilename(const MMBlockFileServices *, void *file, Filename &);
bool KauaiSetBlockFilename(const MMBlockFileServices *, void *file, Filename &);
FileObject *KauaiFileObjectForBlock(const MMBlockFileServices *, void *file);
const MMFileTextConverter *KauaiFileTextConverter();
int KauaiTranslateFileText(MMBlockFile *, const MMBlockFileServices *, short encoding);
#ifdef DEBUG
void KauaiMarkBlockFile(const MMBlockFileServices *, void *);
#endif
int KauaiDecodeBlockHandle(void *, void **handle);
int KauaiPackBlockHandle(void *format, void **handle);
const MMStorageAllocator *KauaiCopyAllocator();
const MMStorageAllocator *KauaiResourceObjectAllocator();
#endif
