/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Reviewed:
    Copyright (c) Microsoft Corporation

    Graphic object class.

***************************************************************************/
#ifndef GOB_H
#define GOB_H
#include "gfx.h"
#include "cmd.h"
#include "mm/graphics_coordinates.h"
#include "mm/graphics_damage.h"
#include "mm/graphics_draw.h"
#include "mm/graphics_tree.h"
#include "mm/graphics_window.h"
#include "mm/script_runtime.h"
#include "mm/tree_walk.h"
class Cursor;
typedef Cursor *PCursor;

enum
{
    fgobNil = 0,
    fgobSibling = 1,    // for Constructors
    fgobEnsureHwnd = 2, // for FInitScreen
    fgobNoVis = 0,      // for DrawTree
    fgobAutoVis = MM_GRAPHICS_DRAW_AUTO_VISIBLE,
    fgobUseVis = MM_GRAPHICS_DRAW_USE_VISIBLE,
#ifdef KAUAI_SDL3
    fgobUseCache = 16, // presentation pass may reuse an already-rendered subtree
#endif
};

// GraphicsObject invalidation types
enum
{
    ginNil = MM_GRAPHICS_DAMAGE_NONE,
    kginDraw = MM_GRAPHICS_DAMAGE_DRAW,
    kginMark = MM_GRAPHICS_DAMAGE_MARK,
    kginSysInval = MM_GRAPHICS_DAMAGE_SYSTEM,
    kginDefault = MM_GRAPHICS_DAMAGE_DEFAULT
};

const long krelOne = MM_GRAPHICS_RELATIVE_ONE; // denominator for relative rectangles
const long krelZero = 0;

// Native invalidation adapters are implemented by the GUI backend. Public
// object declarations keep window identities and rectangles opaque.
void InvalHwndRcs(CoreNative::WindowHandle, CoreNative::Rectangle *);
void ValidHwndRcs(CoreNative::WindowHandle, CoreNative::Rectangle *);

// coordinates
enum
{
    cooLocal = MM_GRAPHICS_LOCAL,    // top-left is (0,0)
    cooParent = MM_GRAPHICS_PARENT,  // relative to parent
    cooGpt = MM_GRAPHICS_PORT,       // relative to the UI port
    cooHwnd = MM_GRAPHICS_WINDOW,    // relative to the enclosing hwnd
    cooGlobal = MM_GRAPHICS_DESKTOP, // global coordinates
    cooLim
};

/****************************************
    GraphicsObject creation block
****************************************/
struct GraphicsObjectBlock
{
    long _hid;
    PGraphicsObject _pgob;
    ulong _grfgob;
    long _gin;
    RC _rcAbs;
    RC _rcRel;

    GraphicsObjectBlock(void)
    {
    }
    GraphicsObjectBlock(long hid, PGraphicsObject pgob, ulong grfgob = fgobNil, long gin = kginDefault, RC *prcAbs = pvNil, RC *prcRel = pvNil)
    {
        Set(hid, pgob, grfgob, gin, prcAbs, prcRel);
    }
    void Set(long hid, PGraphicsObject pgob, ulong grfgob = fgobNil, long gin = kginDefault, RC *prcAbs = pvNil,
             RC *prcRel = pvNil);
};
typedef GraphicsObjectBlock *PGraphicsObjectBlock;

/****************************************
    Graphics object
****************************************/
#define GraphicsObject_PAR CommandHandler
#define kclsGraphicsObject 'GOB'
class GraphicsObject : public GraphicsObject_PAR
{
    RTCLASS_DEC
    CMD_MAP_DEC(GraphicsObject)
    ASSERT
    MARKMEM

  private:
    static MMGraphicsTree _graphicsTree;

    PCursor _pcurs; // the cursor to show over this gob

    // tree management
    MMGraphicsTreeNode _treeNode{};
    struct LifecycleHost;
    static const MMGraphicsWindowServices _windowServices;
#ifdef MAC
    static void _BindNativeWindow(void *owner, void *window);
#endif

    static PGraphicsObject _ObjectForNode(const MMGraphicsTreeNode *node)
    {
        return node ? static_cast<PGraphicsObject>(node->owner) : nullptr;
    }

    const MMPixelRect &_CurrentBounds() const { return _treeNode.bounds.current; }

    // variables
    MMScriptVariables _scriptVariables;

    void _SetRcCur(void);
    PGraphicsObject _FindByClass(long cls, MMGraphicsSearchScope scope);
    PGraphicsObject _FindByHid(long hid, MMGraphicsSearchScope scope);
    void _DrawTree(PGraphicsPort, RC *destination, RC *clip, PRegion, ulong flags);
    PGraphicsObject _WindowAtOffset(PT *offset = nullptr) const;
    static const MMGraphicsCoordinateServices _coordinateServices;
    static const MMGraphicsDamageServices _damageServices;

  protected:
    static long _ginDefGob;
    long _ginDefault : 8;
    long _fCreating : 1;

    bool FFreeing() const { return _treeNode.freeing != 0; }
    void MarkFreeing() { _treeNode.freeing = 1; }
    MMGraphicsTreeNode *_TreeNode() { return &_treeNode; }

    ~GraphicsObject(void);

    static CoreNative::WindowHandle _HwndApp();
    static CoreNative::WindowHandle _HwndNewMdi(PString pstnTitle);
    static void _DestroyHwnd(CoreNative::WindowHandle hwnd);

    void _Init(PGraphicsObjectBlock pgcb);
    CoreNative::WindowHandle _HwndGetRc(RC *prc);
    virtual void _NewRc(void)
    {
    }
    virtual void _ActivateHwnd(bool fActive)
    {
    }

  public:
    static bool FInitScreen(ulong grfgob, long ginDef);
    static void ShutDown(void);
    static PGraphicsObject PgobScreen(void)
    {
        return _ObjectForNode(_graphicsTree.first_root);
    }
    static PGraphicsObject PgobFromHwnd(CoreNative::WindowHandle hwnd);
    static PGraphicsObject PgobFromClsScr(long cls);
    static PGraphicsObject PgobFromHidScr(long hid);
    static void MakeHwndActive(CoreNative::WindowHandle hwnd);
    static void ActivateHwnd(CoreNative::WindowHandle hwnd, bool fActive);
    static CoreNative::WindowHandle HwndMdiActive(void);
    static PGraphicsObject PgobMdiActive(void);
    static PGraphicsObject PgobFromPtGlobal(long xp, long yp, PT *pptLocal = pvNil);
    static long GinDefault(void)
    {
        return _ginDefGob;
    }

    GraphicsObject(GraphicsObjectBlock *pgcb);
    GraphicsObject(long hid);
    virtual void Release(void);

    // hwnd stuff
    bool FAttachHwnd(CoreNative::WindowHandle hwnd);
    bool FCreateAndAttachMdi(PString pstnTitle);
    CoreNative::WindowHandle Hwnd(void)
    {
        return static_cast<CoreNative::WindowHandle>(_treeNode.binding.handle);
    }
    CoreNative::WindowHandle HwndContainer(void);
    virtual void GetMinMax(RC *prcMinMax);
    void SetHwndName(PString pstn);

    // unique gob run-time id.
    long Grid(void)
    {
        return _treeNode.grid;
    }

    // tree management
    PGraphicsObject PgobPar(void)
    {
        return _ObjectForNode(_treeNode.parent);
    }
    PGraphicsObject PgobFirstChild(void)
    {
        return _ObjectForNode(_treeNode.first_child);
    }
    PGraphicsObject PgobLastChild(void);
    PGraphicsObject PgobNextSib(void)
    {
        return _ObjectForNode(_treeNode.next_sibling);
    }
    PGraphicsObject PgobPrevSib(void);
    PGraphicsObject PgobFromCls(long cls);
    PGraphicsObject PgobChildFromCls(long cls);
    PGraphicsObject PgobParFromCls(long cls);
    PGraphicsObject PgobFromHid(long hid);
    PGraphicsObject PgobChildFromHid(long hid);
    PGraphicsObject PgobParFromHid(long hid);
    PGraphicsObject PgobFromGrid(long grid);
    void BringToFront(void);
    void SendBehind(PGraphicsObject pgobBefore);

    // rectangle management
    void SetPos(RC *prcAbs, RC *prcRel = pvNil);
    void GetPos(RC *prcAbs, RC *prcRel);
    void GetRc(RC *prc, long coo);
    void GetRcVis(RC *prc, long coo);
    void SetRcFromHwnd(void);
    virtual void Maximize(void);

    void MapPt(PT *ppt, long cooSrc, long cooDst);
    void MapRc(RC *prc, long cooSrc, long cooDst);

    // variables
    MMScriptVariables *ScriptVariables(void);

    PGraphicsPort Pgpt(void)
    {
        return static_cast<PGraphicsPort>(mm_graphics_tree_port(&_treeNode));
    }
    void InvalRc(RC *prc, long gin = kginDefault);
    void ValidRc(RC *prc, long gin = kginDefault);
    bool FGetRcInval(RC *prc, long gin = kginDefault);
    void Scroll(RC *prc, long dxp, long dyp, long gin, RC *prcBad1 = pvNil, RC *prcBad2 = pvNil);

    virtual void Clean(void);
    virtual void DrawTree(PGraphicsPort pgpt, RC *prc, RC *prcUpdate, ulong grfgob);
    virtual void DrawTreeRgn(PGraphicsPort pgpt, RC *prc, Region *pregn, ulong grfgob);
    virtual void Draw(PGraphicsEnvironment pgnv, RC *prcClip);
#ifdef KAUAI_SDL3
    // Return true when the complete subtree has been drawn as one image.
    virtual bool FDrawSubtree(PGraphicsEnvironment pgnv, RC *prcClip, ulong grfgob)
    {
        return false;
    }
#endif

    // mouse handling and hit testing
    void GetPtMouse(PT *ppt, bool *pfDown);
    virtual PGraphicsObject PgobFromPt(long xp, long yp, PT *pptLocal = pvNil);
    virtual bool FPtIn(long xp, long yp);
    virtual bool FPtInBounds(long xp, long yp);
    virtual void MouseDown(long xp, long yp, long cact, ulong grfcust);
    virtual long ZpDragRc(RC *prc, bool fVert, long zp, long zpMin, long zpLim, long zpMinActive, long zpLimActive);
    void SetCurs(PCursor pcurs);
    void SetCursCno(PResourceCache prca, ChunkNumber cno);

#ifdef MAC
    virtual void TrackGrow(PEVT pevt);
#endif // MAC

    // command functions
    virtual bool FCmdCloseWnd(PCommand pcmd);
    virtual bool FCmdTrackMouse(PCMD_MOUSE pcmd);
    bool FCmdTrackMouseCore(PCommand pcmd)
    {
        return FCmdTrackMouse((PCMD_MOUSE)pcmd);
    }
    virtual bool FCmdMouseMove(PCMD_MOUSE pcmd);
    bool FCmdMouseMoveCore(PCommand pcmd)
    {
        return FCmdMouseMove((PCMD_MOUSE)pcmd);
    }

    // key commands
    virtual bool FCmdKey(PCMD_KEY pcmd);
    bool FCmdKeyCore(PCommand pcmd)
    {
        return FCmdKey((PCMD_KEY)pcmd);
    }
    virtual bool FCmdBadKey(PCMD_BADKEY pcmd);
    bool FCmdBadKeyCore(PCommand pcmd)
    {
        return FCmdBadKey((PCMD_BADKEY)pcmd);
    }
    virtual bool FCmdSelIdle(PCommand pcmd);
    virtual bool FCmdActivateSel(PCommand pcmd);

    // tool tips
    virtual bool FEnsureToolTip(PGraphicsObject *ppgobCurTip, long xpMouse, long ypMouse);

    // gob state (for automated testing)
    virtual long LwState(void);

#ifdef DEBUG
    void MarkGobTree(void);
#endif // DEBUG
};

/****************************************
    Gob Tree Enumerator
****************************************/
enum
{
    // inputs
    fgteNil = 0x0000,
    fgteSkipToSib = 0x0001,   // legal to FNextGob
    fgteBackToFront = 0x0002, // legal to Init

    // outputs
    fgtePre = 0x0010,
    fgtePost = 0x0020,
    fgteRoot = 0x0040
};

#define GraphicsObjectTreeEnumerator_PAR BASE
#define kclsGraphicsObjectTreeEnumerator 'GTE'
class GraphicsObjectTreeEnumerator : public GraphicsObjectTreeEnumerator_PAR
{
    RTCLASS_DEC
    ASSERT

  private:
    MMTreeWalk _tree;

  public:
    GraphicsObjectTreeEnumerator(void);
    void Init(PGraphicsObject pgob, ulong grfgte);
    bool FNextGob(PGraphicsObject *ppgob, ulong *pgrfgteOut, ulong grfgteIn);
};

#endif //! GOB_H
