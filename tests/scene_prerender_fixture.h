#ifndef SCENE_PRERENDER_FIXTURE_H
#define SCENE_PRERENDER_FIXTURE_H
#include "mm/body_runtime.h"
#include <string.h>

typedef struct PrerenderBody
{
    MMBodyState state;
    int attached, attaches, detaches;
} PrerenderBody;

static MMBodyState *prerender_body_state(void *context, void *body)
{
    (void)context;
    return &((PrerenderBody *)body)->state;
}

static int prerender_body_attached(void *context, void *body)
{
    (void)context;
    return ((PrerenderBody *)body)->attached;
}

static void prerender_body_detach(void *context, void *body)
{
    PrerenderBody *fixture = (PrerenderBody *)body;
    (void)context;
    fixture->attached = 0;
    ++fixture->detaches;
}

static void prerender_body_attach(void *context, void *body)
{
    PrerenderBody *fixture = (PrerenderBody *)body;
    (void)context;
    fixture->attached = 1;
    ++fixture->attaches;
}

static void init_prerender_body(PrerenderBody *body, int hidden)
{
    memset(body, 0, sizeof(*body));
    body->attached = !hidden;
    body->state.shape.hidden = hidden;
    body->state.shape.actors = body;
    body->state.render.attach = prerender_body_attach;
}

static MMBodyRuntimeServices prerender_body_services(void)
{
    MMBodyRuntimeServices services;
    memset(&services, 0, sizeof(services));
    services.shape.state = prerender_body_state;
    services.attached = prerender_body_attached;
    services.detach = prerender_body_detach;
    return services;
}
#endif
