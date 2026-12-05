#ifndef MM_ENGINE_KIDSPACE_MOUSE_H
#define MM_ENGINE_KIDSPACE_MOUSE_H
#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The phase numbers also appear in the legacy packed cursor state. Press On
 * through Wait own or seek capture. Wait holds capture until the queued click
 * runs, a modal window rolls off, or tracking resumes after a filtered click. */
typedef enum MMKidspaceMousePhase
{
    MM_KIDSPACE_MOUSE_NONE,
    MM_KIDSPACE_MOUSE_ENTER,
    MM_KIDSPACE_MOUSE_IDLE,
    MM_KIDSPACE_MOUSE_ROLL_ON,
    MM_KIDSPACE_MOUSE_ROLL_OFF,
    MM_KIDSPACE_MOUSE_ON,
    MM_KIDSPACE_MOUSE_RELEASE_OFF,
    MM_KIDSPACE_MOUSE_PRESS_ON,
    MM_KIDSPACE_MOUSE_RELEASE_ON,
    MM_KIDSPACE_MOUSE_DOWN_ON,
    MM_KIDSPACE_MOUSE_DRAG_OFF,
    MM_KIDSPACE_MOUSE_DRAG_ON,
    MM_KIDSPACE_MOUSE_DOWN_OFF,
    MM_KIDSPACE_MOUSE_WAIT,
    MM_KIDSPACE_MOUSE_PHASES
} MMKidspaceMousePhase;

typedef enum MMKidspaceMouseEvent
{
    MM_KIDSPACE_MOUSE_FINISH,
    MM_KIDSPACE_MOUSE_MOVE,
    MM_KIDSPACE_MOUSE_LEAVE,
    MM_KIDSPACE_MOUSE_PRESS,
    MM_KIDSPACE_MOUSE_HELD_INSIDE,
    MM_KIDSPACE_MOUSE_HELD_OUTSIDE,
    MM_KIDSPACE_MOUSE_UP_INSIDE,
    MM_KIDSPACE_MOUSE_UP_OUTSIDE,
    MM_KIDSPACE_MOUSE_EVENTS
} MMKidspaceMouseEvent;

typedef struct MMKidspaceMouse
{
    MMKidspaceMousePhase phase;
    short number;
} MMKidspaceMouse;

enum MMKidspaceMouseCapture
{
    MM_KIDSPACE_MOUSE_CAPTURE_FREE,
    MM_KIDSPACE_MOUSE_CAPTURE_SELF,
    MM_KIDSPACE_MOUSE_CAPTURE_OTHER
};

typedef struct MMKidspaceMouseServices
{
    int (*defer)(void *context, int defer);
    enum MMKidspaceMouseCapture (*capture_owner)(void *context);
    int (*capture)(void *context, int track);
    int (*click)(void *context);
    int (*representation)(void *context, MMU32 child, MMU32 type, int *selected);
    void (*invalid)(void *context, MMKidspaceMouseEvent event, MMKidspaceMousePhase phase);
} MMKidspaceMouseServices;

/* Initialize the state to zero. Operations return zero if the object was
 * destroyed, a negative result on a host error, or positive on success. */
int mm_kidspace_mouse_dispatch(MMKidspaceMouse *, MMKidspaceMouseEvent, const MMKidspaceMouseServices *, void *context);
int mm_kidspace_mouse_set(MMKidspaceMouse *, MMKidspaceMousePhase, const MMKidspaceMouseServices *, void *context);
int mm_kidspace_mouse_enter(MMKidspaceMouse *, short number, const MMKidspaceMouseServices *, void *context);
int mm_kidspace_mouse_tracks(MMKidspaceMousePhase);

#ifdef __cplusplus
}
#endif
#endif
