// The boot helper runs before login on the temporary Data volume. Replace
// only the exact M6 defaults. Leave user preferences and the UFS seed alone.
#include <stdio.h>
#include "hes-checked-install.h"
static int hes_menu_defaults(const char *directory){
    const char *name="com.apple.controlcenter.plist";
    const char *stage=".hes-controlcenter.tmp";
    int dir=open(directory,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW_ANY);
    if(dir<0)return 0;
    int ok=hes_checked_install(dir,name,stage,501,20,0600,HES_MENU_ORIGINAL_BYTES,HES_MENU_ORIGINAL_SHA,
                               hes_menu_plist,sizeof hes_menu_plist);
    close(dir);
    return ok;
}
