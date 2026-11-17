// vdisplay [largeur hauteur] : crée un écran virtuel (API privée CGVirtualDisplay, celle des outils comme
// DeskPad ou BetterDisplay) et le garde tant que le processus tourne. Les fenêtres déplacées sur cet écran
// sont au premier plan sans gêner l'utilisateur ; l'écran disparaît à l'arrêt du processus (SIGTERM).
// Affiche l'identifiant et les bornes de l'écran, puis attend.
#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>
#include <signal.h>

@interface CGVirtualDisplayDescriptor : NSObject
@property (nonatomic, copy) NSString* name;
@property (nonatomic) uint32_t maxPixelsWide;
@property (nonatomic) uint32_t maxPixelsHigh;
@property (nonatomic) CGSize sizeInMillimeters;
@property (nonatomic) uint32_t productID;
@property (nonatomic) uint32_t vendorID;
@property (nonatomic) uint32_t serialNum;
@property (nonatomic, strong) dispatch_queue_t queue;
@property (nonatomic, copy) void (^terminationHandler)(id, id);
@end
@interface CGVirtualDisplayMode : NSObject
- (instancetype)initWithWidth:(uint32_t)width height:(uint32_t)height refreshRate:(double)refreshRate;
@end
@interface CGVirtualDisplaySettings : NSObject
@property (nonatomic) uint32_t hiDPI;
@property (nonatomic, copy) NSArray* modes;
@end
@interface CGVirtualDisplay : NSObject
@property (nonatomic, readonly) uint32_t displayID;
- (instancetype)initWithDescriptor:(CGVirtualDisplayDescriptor*)descriptor;
- (BOOL)applySettings:(CGVirtualDisplaySettings*)settings;
@end

static volatile sig_atomic_t gStop = 0;
static void onSignal(int sig) { (void)sig; gStop = 1; }

int main(int argc, char** argv) {
    @autoreleasepool {
        const uint32_t w = argc > 1 ? (uint32_t)atoi(argv[1]) : 3840, h = argc > 2 ? (uint32_t)atoi(argv[2]) : 2400;
        Class descCls = NSClassFromString(@"CGVirtualDisplayDescriptor"), dispCls = NSClassFromString(@"CGVirtualDisplay"),
              setCls = NSClassFromString(@"CGVirtualDisplaySettings"), modeCls = NSClassFromString(@"CGVirtualDisplayMode");
        if (!descCls || !dispCls || !setCls || !modeCls) { fprintf(stderr, "API CGVirtualDisplay introuvable sur ce système\n"); return 1; }
        CGVirtualDisplayDescriptor* desc = [[descCls alloc] init];
        desc.name = @"MAPA test";
        desc.maxPixelsWide = w; desc.maxPixelsHigh = h;
        desc.sizeInMillimeters = CGSizeMake(600, 375);
        desc.productID = 0x4d41; desc.vendorID = 0x5041; desc.serialNum = 1;
        desc.queue = dispatch_get_main_queue();
        desc.terminationHandler = ^(id a, id b) { (void)a; (void)b; fprintf(stderr, "écran virtuel terminé\n"); };
        CGVirtualDisplay* display = [[dispCls alloc] initWithDescriptor:desc];
        if (!display) { fprintf(stderr, "création impossible\n"); return 1; }
        CGVirtualDisplaySettings* settings = [[setCls alloc] init];
        settings.hiDPI = 1;
        settings.modes = @[ [[modeCls alloc] initWithWidth:w height:h refreshRate:60] ];
        if (![display applySettings:settings]) { fprintf(stderr, "réglages refusés\n"); return 1; }
        usleep(800000);
        const CGDirectDisplayID id = display.displayID;
        const CGRect b = CGDisplayBounds(id);
        printf("display %u : %.0f %.0f %.0f %.0f (points)\n", id, b.origin.x, b.origin.y, b.size.width, b.size.height);
        fflush(stdout);
        signal(SIGTERM, onSignal); signal(SIGINT, onSignal);
        while (!gStop) [[NSRunLoop mainRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.25]];
        display = nil;
    }
    return 0;
}
