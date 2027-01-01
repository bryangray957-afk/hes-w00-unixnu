// Existing 0x4147 progress markers do not create a user client. Accept
// only fixed-size texture status codes from named desktop processes.
if(value>=0x2100 && value<0x5300){
    char name[17]={};
    proc_selfname(name,sizeof name);
    const unsigned client=isRenderServer(name,sizeof name)?1:!strcmp(name,"Dock")?2:
        !strcmp(name,"Finder")?3:!strcmp(name,"SystemUIServer")?4:!strcmp(name,"ControlCenter")?5:
        !strcmp(name,"WallpaperAgent")?6:!strcmp(name,"loginwindow")?7:0;
    static unsigned emitted[8];
    if(client && __atomic_load_n(&emitted[client],__ATOMIC_RELAXED)<16 &&
       __atomic_fetch_add(&emitted[client],1,__ATOMIC_RELAXED)<16){
        char line[32];
        snprintf(line,sizeof line,"MARK TEX %u %x",client,value);
        hes_record(line);
    }
    return kIOReturnUnsupported;
}
