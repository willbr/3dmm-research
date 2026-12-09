/* Host services for the shared block/handle policy. */
#ifndef KAUAI_HANDLE_SERVICES_H
#define KAUAI_HANDLE_SERVICES_H
#include "mm/block_owner.h"
class FileObject;
class Filename;
struct MMFilenamePathHost;
struct MMFilenameCaseHost;
struct MMFilenameEnumHost;
const MMHandleServices *KauaiHandleServices();
const MMBlockFileServices *KauaiBlockFileServices();
// Working-file name arguments are MMFilenameValue views.
const MMBlockFileServices *KauaiWorkingFileServices();
MMFilenamePathHost KauaiFilenamePathHost();
MMFilenameCaseHost KauaiFilenameCaseHost();
MMFilenameEnumHost KauaiFilenameEnumHost();
void KauaiCopyBlockFilename(const MMBlockFileServices *, void *file, Filename &);
bool KauaiSetBlockFilename(const MMBlockFileServices *, void *file, Filename &);
FileObject *KauaiFileObjectForBlock(const MMBlockFileServices *, void *file);
int KauaiTranslateFileText(MMBlockFile *, const MMBlockFileServices *, short encoding);
#ifdef DEBUG
void KauaiMarkBlockFile(const MMBlockFileServices *, void *);
#endif
int KauaiDecodeBlockHandle(void *, void **handle);
int KauaiPackBlockHandle(void *format, void **handle);
const MMStorageAllocator *KauaiCopyAllocator();
const MMStorageAllocator *KauaiResourceObjectAllocator();
#endif
