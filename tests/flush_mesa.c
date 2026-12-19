/* SPDX-License-Identifier: MIT */
/* Developer helper: drop leaked open counts on mesa.library and expunge it */
#include <stdio.h>
#include <exec/exec.h>
#include <proto/exec.h>

int main(void)
{
    struct Library *lb;
    IExec->Forbid();
    lb = (struct Library *)IExec->FindName(&((struct ExecBase *)SysBase)->LibList, "mesa.library");
    if (!lb) {
        IExec->Permit();
        printf("mesa.library not loaded\n");
        return 0;
    }
    printf("mesa.library at %p open=%u -> forcing expunge\n", lb, (unsigned)lb->lib_OpenCnt);
    lb->lib_OpenCnt = 0;
    IExec->RemLibrary(lb);
    IExec->Permit();
    printf("Expunge requested.\n");
    return 0;
}
