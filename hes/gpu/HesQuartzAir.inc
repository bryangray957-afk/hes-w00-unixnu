// Included by the HES-only NativeMetal overlay, inside the device implementation.
// This is a resource of the driver. No bundle traversal or filesystem fallback
// is needed to load QuartzCore's AIR in a sandboxed rendering process.
static NSData *hes_quartz_air(NSURL *url) {
    if (!url.isFileURL || url.host.length || url.query || url.fragment ||
        url.user || url.password || url.port) return nil;
    NSString *path = url.path;
    if (![path isEqualToString:@"/System/Library/Frameworks/QuartzCore.framework/Versions/A/Resources/default.metallib"] &&
        ![path isEqualToString:@"/System/Library/Frameworks/QuartzCore.framework/Versions/Current/Resources/default.metallib"] &&
        ![path isEqualToString:@"/System/Library/Frameworks/QuartzCore.framework/Resources/default.metallib"]) return nil;
    // Backed by the plugin's read-only __TEXT mapping. The library and all
    // functions using it are classes in this same loaded Objective-C image.
    alignas(16) static const unsigned char air[] =
#include "HesQuartzBytes.inc"
    ;
    static_assert(sizeof(air) == 2786032u + 1u, "wrong QuartzCore AIR length");
    return [NSData dataWithBytesNoCopy:const_cast<unsigned char *>(air)
                                length:sizeof(air) - 1u freeWhenDone:NO];
}
