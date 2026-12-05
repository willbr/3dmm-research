/* Kidspace modal Help sequencing converted from Kauai kidworld.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/kidspace_modal.h"
#include <stddef.h>

static int cleanup_result(int status, int cleanup)
{
    return status >= 0 && cleanup < 0 ? cleanup : status;
}

static int run_topic(MMU32 topic, void *world, const MMKidspaceModalServices *host, void *context)
{
    int status = host->sounds(context, 1);
    if (status > 0)
    {
        status = host->route(context, world);
        if (status > 0)
        {
            status = host->create_topic(context, world, topic);
            if (status > 0)
                status = host->loop(context);
        }
        status = cleanup_result(status, host->route(context, NULL));
    }
    return cleanup_result(status, host->sounds(context, 0));
}

int mm_kidspace_modal_topic(MMU32 topic, const MMKidspaceModalServices *host, void *context)
{
    int status = host->videos(context, 1);
    if (status > 0)
    {
        status = host->push(context);
        if (status > 0)
        {
            void *world = NULL;
            status = host->create_world(context, &world);
            if (status > 0)
                status = run_topic(topic, world, host, context);
            if (world)
                status = cleanup_result(status, host->release_world(context, world));
            status = cleanup_result(status, host->pop(context));
        }
    }
    return cleanup_result(status, host->videos(context, 0));
}
