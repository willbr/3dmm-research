/* Scene caption undo facade extracted from engine/scene.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef SCENE_CONTENT_UNDO_H
#define SCENE_CONTENT_UNDO_H
#include "mm/scene_content.h"
typedef class SceneUndoText *PSceneUndoText;

#define SceneUndoText_PAR MovieUndo
#define kclsSceneUndoText 'SUNX'
class SceneUndoText : public SceneUndoText_PAR
{
    RTCLASS_DEC
    ASSERT

  protected:
    MMSceneTextUndo _content = {};
    SceneUndoText(void)
    {
    }

  public:
    static PSceneUndoText PsunxNew(void);
    ~SceneUndoText(void);

    MMSceneTextUndo *CoreState()
    {
        return &_content;
    }
    virtual bool FDo(PDocumentBase pdocb);
    virtual bool FUndo(PDocumentBase pdocb);
};
#endif
