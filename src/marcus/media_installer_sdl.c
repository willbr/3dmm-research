#include "media_installer.h"
#include <SDL3/SDL.h>

static MarcusInstallerProcessResult run_process(void *context, const char *const *arguments)
{
    const SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_Process *process;
    int status = -1, exited;
    (void)context;
    if (!properties)
        return MARCUS_INSTALLER_NOT_LAUNCHED;
    SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)arguments);
    SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
    process = SDL_CreateProcessWithProperties(properties);
    SDL_DestroyProperties(properties);
    if (!process)
        return MARCUS_INSTALLER_NOT_LAUNCHED;
    exited = SDL_WaitProcess(process, true, &status);
    SDL_DestroyProcess(process);
    return exited && status == 0 ? MARCUS_INSTALLER_EXIT_OK : MARCUS_INSTALLER_EXIT_FAILED;
}

MarcusInstallerCommandResult marcus_launch_community_installer(const MMStockExpansionDefinition *pack,
                                                               const char *input, const char *output)
{
    return marcus_run_community_installer(pack, input, output, run_process, NULL);
}
