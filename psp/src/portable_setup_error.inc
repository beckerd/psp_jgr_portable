/* Keep the exact failure and recovery instructions across converter unload. */
static JgrSetupError setup_error;
const JgrSetupError *portable_assets_setup_error(void){return &setup_error;}

#if JGR_BUNDLED_RUNTIME
static void setup_bundle_error(int status)
{
    jgr_setup_error_set(&setup_error,status,"Could not prepare the application",
        portable_bundle_error(status),"EBOOT.PBP",
        "Copy EBOOT.PBP again from the same release. Check free space and that "
        "the Memory Stick is writable, then restart JGR.");
}
#endif
#if defined(__PSP__) && JGR_DEVICE_SETUP
static void setup_install_error(int status,const JgrInstallResult *r)
{
    const char *title="Game data preparation failed";
    const char *detail=r->detail;
    const char *action="Restart JGR to retry. If it fails again, share data/log/setup.log.";
    if(status==JGR_INSTALL_DISC) {
        title="Cannot use this disc image";
        action="Use Jet Grind Radio USA, MK-51058, V1.005 in GDI format. Put the GDI "
               "and every track it names beside EBOOT.PBP. Keep track filenames unchanged.";
        if(strstr(r->detail,"Unsupported game revision") ||
           strstr(r->detail,"Unsupported executable")) {
            title="Unsupported or modified disc image";
            action="Use an unmodified Jet Grind Radio USA disc: MK-51058, V1.005. "
                   "Other regions or revisions are not supported. GDI format is required.";
        } else if(strstr(r->detail,"Keep only one supported GDI")) {
            title="More than one GDI found";
            action="Keep only the Jet Grind Radio USA (MK-51058, V1.005) GDI and "
                   "its matching tracks beside EBOOT.PBP, then restart JGR.";
        } else if(strstr(r->detail,"Place the supported GDI")) {
            title="Game disc image not found";
            if(setup_beta1_upgrade){
                title="Disc image needed for the Beta2 update";
                detail="Your Beta1 data needs some updated files for Beta2. "
                       "Existing valid files will be reused. Your saved progress is kept.";
                action="Put your Jet Grind Radio USA (MK-51058, V1.005) GDI and all its tracks "
                       "beside EBOOT.PBP, then restart. Or use Beta2's matching Prepare HTML "
                       "on a computer with your existing data folder and disc files.";
            }
        } else if(strstr(r->detail,"GDI track") || strstr(r->detail,"data track")) {
            title="Missing or invalid disc track";
            action="Copy the GDI and ALL of its matching tracks beside EBOOT.PBP. "
                   "Keep the filenames listed inside the GDI. Recopy incomplete track files, then retry.";
        }
    } else if(status==JGR_INSTALL_SPACE) {
        title="Not enough free storage";
        action="Free space on the Memory Stick for the generated game data as well as "
               "your GDI and tracks. Restart JGR to resume; completed setup files are kept.";
    } else if(status==JGR_INSTALL_PLAN || status==JGR_INSTALL_INCOMPLETE) {
        title="Application package needs replacing";
        action="Copy EBOOT.PBP from a complete JGR release again, then restart. "
               "Use the matching Prepare HTML if preparing assets on a computer.";
    } else if(status==JGR_INSTALL_CHECKSUM) {
        title="Prepared game data failed verification";
        action="Check your source GDI and tracks, and recopy incomplete files. "
               "Check the Memory Stick, then restart JGR to retry preparation.";
    } else if(status==JGR_INSTALL_IO && !strncmp(detail,"Model conversion:",17)) {
        action="Restart JGR to resume with your completed files. If it stops at the same "
               "step again, share data/log/setup.log or use the matching Prepare HTML on a computer.";
    } else if(status==JGR_INSTALL_IO) {
        action="Check free space and that the Memory Stick is writable. Restart JGR to retry. "
               "If it fails again, share data/log/setup.log, or use the matching Prepare HTML on a computer.";
    }
    jgr_setup_error_set(&setup_error,status,title,detail,r->file,action);
}
#endif
