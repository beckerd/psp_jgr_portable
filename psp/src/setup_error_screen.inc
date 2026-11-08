/* The SDK debug screen wraps at 68 columns. Bounded fields fit in 34 rows,
 * including filenames with no spaces; no converter pointers are used here. */
static void setup_error_screen(int status,const JgrSetupError *error)
{
    pspDebugScreenInit();
    pspDebugScreenPrintf("JGR Portable - Setup failed\n\n");
    if(error && error->title[0]) {
        pspDebugScreenPrintf("%s\n\n",error->title);
        if(error->detail[0])pspDebugScreenPrintf("%s\n\n",error->detail);
        if(error->file[0])pspDebugScreenPrintf("File: %s\n\n",error->file);
        pspDebugScreenPrintf("%s\n\n",error->action);
    } else {
        pspDebugScreenPrintf("Could not start game preparation.\n\n"
            "Restart the PSP and retry. If this continues, copy\n"
            "EBOOT.PBP again from the matching release.\n\n");
    }
    pspDebugScreenPrintf("Error code: %08x\n"
        "Details: data/log/setup.log\n"
        "         data/log/startup-module.log\n\n"
        "Press START to return to the XMB.\n",(unsigned)status);
}
