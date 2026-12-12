/* Licensed under the MIT License. */
#ifdef _WIN32
#define _CRT_RAND_S
#endif
#include "mm/native_entropy.h"
#include "mm/file_diagnostics.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>

MMNativeEntropyResult mm_native_entropy_words(MMU32 values[2], int *native_error)
{
#ifdef _WIN32
    unsigned int words[2];
    int error = rand_s(&words[0]);
    if (!error)
        error = rand_s(&words[1]);
    if (error)
    {
        *native_error = error;
        return MM_NATIVE_ENTROPY_READ;
    }
#else
    MMU32 words[2];
    FILE *random = fopen("/dev/urandom", "rb");
    size_t bytes;
    int error;
    if (!random)
    {
        *native_error = errno;
        return MM_NATIVE_ENTROPY_OPEN;
    }
    bytes = fread(words, 1, sizeof(words), random);
    error = ferror(random) ? errno : EIO;
    fclose(random);
    if (bytes != sizeof(words))
    {
        *native_error = error;
        return MM_NATIVE_ENTROPY_READ;
    }
#endif
    values[0] = words[0];
    values[1] = words[1];
    *native_error = 0;
    return MM_NATIVE_ENTROPY_OK;
}

char *mm_native_entropy_error(MMNativeEntropyResult result, int native_error)
{
    const MMFileDiagnosticStyle style = mm_file_diagnostic_style();
    const char *message;
    if (result == MM_NATIVE_ENTROPY_OK)
        return NULL;
    if (result == MM_NATIVE_ENTROPY_OPEN)
    {
        if (style != MM_FILE_DIAGNOSTIC_LIBSTDCXX)
            return mm_file_system_error("random_device failed to open /dev/urandom", native_error);
        message = "random_device::random_device(const std::string&): device not available";
    }
    else if (style == MM_FILE_DIAGNOSTIC_WINDOWS)
        message = "invalid random_device value";
    else if (style == MM_FILE_DIAGNOSTIC_LIBSTDCXX)
        message = "random_device could not be read";
    else
        return mm_file_system_error("random_device failed to read /dev/urandom", native_error);
    return mm_diagnostic_join(&message, 1);
}
