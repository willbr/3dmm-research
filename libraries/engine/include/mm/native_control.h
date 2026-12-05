#ifndef MM_ENGINE_NATIVE_CONTROL_H
#define MM_ENGINE_NATIVE_CONTROL_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMNativeControlBinding
{
    void *handle;
} MMNativeControlBinding;

typedef struct MMNativeControlServices
{
    /* Failure leaves the handle unregistered. The callbacks do not throw. */
    int (*bind)(void *owner, void *handle);
    void (*unbind)(void *handle);
    void (*destroy)(void *owner, void *handle);
} MMNativeControlServices;

/* Initialize the binding to zero. An empty binding consumes a new handle
 * and destroys it if registration fails. Null is a successful no-op for an
 * empty binding. An occupied binding rejects attachment without taking ownership. */
int mm_native_control_attach(MMNativeControlBinding *, void *owner, void *handle, const MMNativeControlServices *);

/* Publish the empty binding before callbacks and unregister before destruction.
 * Callbacks may repeat release and must keep the binding and owner live. */
void mm_native_control_release(MMNativeControlBinding *, void *owner, const MMNativeControlServices *);

#ifdef __cplusplus
}
#endif
#endif
