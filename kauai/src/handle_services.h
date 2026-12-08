/* Host services for the shared block/handle policy. */
#ifndef KAUAI_HANDLE_SERVICES_H
#define KAUAI_HANDLE_SERVICES_H
#include "mm/block_owner.h"
class FileObject;
const MMHandleServices *KauaiHandleServices();
const MMBlockFileServices *KauaiBlockFileServices();
const MMBlockFileServices *KauaiWorkingFileServices();
FileObject *KauaiFileObjectForBlock(const MMBlockFileServices *, void *file);
#ifdef DEBUG
void KauaiMarkBlockFile(const MMBlockFileServices *, void *);
#endif
int KauaiDecodeBlockHandle(void *, void **handle);
const MMStorageAllocator *KauaiCopyAllocator();
const MMStorageAllocator *KauaiResourceObjectAllocator();
#endif
