/* Quick Warp3D V5 context probe for Radeon 9200 */
#include <stdio.h>
#include <exec/exec.h>
#include <graphics/gfx.h>
#include <graphics/modeid.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/warp3d.h>
#include <warp3d/warp3d.h>

struct Library *GfxBase, *IntuitionBase, *Warp3DBase;
struct GraphicsIFace *IGraphics;
struct IntuitionIFace *IIntuition;
struct Warp3DIFace *IWarp3D;

int main(void)
{
    GfxBase = IExec->OpenLibrary("graphics.library", 50);
    IGraphics = (struct GraphicsIFace *)IExec->GetInterface(GfxBase, "main", 1, NULL);
    IntuitionBase = IExec->OpenLibrary("intuition.library", 50);
    IIntuition = (struct IntuitionIFace *)IExec->GetInterface(IntuitionBase, "main", 1, NULL);
    Warp3DBase = IExec->OpenLibrary("Warp3D.library", 5);
    IWarp3D = (struct Warp3DIFace *)IExec->GetInterface(Warp3DBase, "main", 1, NULL);

    struct Screen *wb = IIntuition->LockPubScreen(NULL);
    struct BitMap *sbm = wb->RastPort.BitMap;
    uint32 depth = IGraphics->GetBitMapAttr(sbm, BMA_DEPTH);
    uint32 pfmt  = IGraphics->GetBitMapAttr(sbm, BMA_PIXELFORMAT);
    uint32 mid   = IGraphics->GetVPModeID(&wb->ViewPort);
    W3D_Driver *drv = IWarp3D->W3D_TestMode(mid);
    printf("WB: depth=%lu pfmt=%lu mode=0x%08lx drv=%p (%s)\n",
           (unsigned long)depth, (unsigned long)pfmt, (unsigned long)mid,
           drv, drv ? drv->name : "NULL");

    /* Test 1: AllocBitMap(BMF_DISPLAYABLE|BMF_MINPLANES, friend=sbm) */
    struct BitMap *bm1 = IGraphics->AllocBitMap(256, 256, depth, BMF_DISPLAYABLE | BMF_MINPLANES, sbm);
    uint32 err = 0;
    W3D_Context *c1 = IWarp3D->W3D_CreateContextTags(&err,
        W3D_CC_BITMAP, (Tag)bm1, W3D_CC_YOFFSET, 0, W3D_CC_DRIVERTYPE, W3D_DRIVER_BEST, TAG_DONE);
    printf("Test1 (AllocBitMap depth=%lu, no MODEID): ctx=%p err=%ld\n", (unsigned long)depth, c1, (long)err);
    if (c1) IWarp3D->W3D_DestroyContext(c1);

    /* Test 2: with MODEID */
    W3D_Context *c2 = IWarp3D->W3D_CreateContextTags(&err,
        W3D_CC_BITMAP, (Tag)bm1, W3D_CC_YOFFSET, 0, W3D_CC_MODEID, (Tag)mid,
        W3D_CC_DRIVERTYPE, W3D_DRIVER_BEST, TAG_DONE);
    printf("Test2 (AllocBitMap + MODEID): ctx=%p err=%ld\n", c2, (long)err);
    if (c2) IWarp3D->W3D_DestroyContext(c2);

    if (bm1) IGraphics->FreeBitMap(bm1);
    IIntuition->UnlockPubScreen(NULL, wb);
    return 0;
}
