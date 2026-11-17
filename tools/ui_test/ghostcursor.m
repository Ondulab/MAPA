// ghostcursor FICHIER : halo flottant qui suit la position virtuelle écrite par ginput (x y en points, origine en haut à gauche).
// Fenêtre transparente, au-dessus de tout, qui ignore la souris et ne prend jamais le focus.
#import <Cocoa/Cocoa.h>

@interface HaloView : NSView
@property (nonatomic) double pulse;
@end
@implementation HaloView
- (void)drawRect:(NSRect)dirty {
    NSRect b = self.bounds;
    NSBezierPath* ring = [NSBezierPath bezierPathWithOvalInRect:NSInsetRect(b, 5, 5)];
    [[NSColor colorWithCalibratedRed:0.86 green:1.0 blue:0.24 alpha:0.28] setFill];
    [ring fill];
    [[NSColor colorWithCalibratedRed:0.86 green:1.0 blue:0.24 alpha:0.95] setStroke];
    ring.lineWidth = 2.5;
    [ring stroke];
    NSBezierPath* dot = [NSBezierPath bezierPathWithOvalInRect:NSMakeRect(NSMidX(b) - 3, NSMidY(b) - 3, 6, 6)];
    [[NSColor whiteColor] setFill];
    [dot fill];
}
@end

int main(int argc, char** argv) {
    @autoreleasepool {
        if (argc < 2) { fprintf(stderr, "usage: ghostcursor FICHIER_POSITION\n"); return 2; }
        NSApplication* app = [NSApplication sharedApplication];
        [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
        const double size = 48;
        NSRect f = NSMakeRect(0, 0, size, size);
        NSPanel* w = [[NSPanel alloc] initWithContentRect:f styleMask:(NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel) backing:NSBackingStoreBuffered defer:NO];
        w.level = kCGScreenSaverWindowLevel;
        w.opaque = NO;
        w.backgroundColor = [NSColor clearColor];
        w.ignoresMouseEvents = YES;
        w.hasShadow = NO;
        w.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorStationary | NSWindowCollectionBehaviorIgnoresCycle;
        w.contentView = [[HaloView alloc] initWithFrame:f];
        [w orderFrontRegardless];
        NSString* path = [NSString stringWithUTF8String:argv[1]];
        __block NSString* last = nil;
        [NSTimer scheduledTimerWithTimeInterval:0.03 repeats:YES block:^(NSTimer* t) {
            NSString* s = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil];
            if (s == nil || [s isEqualToString:last]) return;
            last = s;
            NSArray* a = [[s stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]] componentsSeparatedByString:@" "];
            if (a.count < 2) return;
            const double x = [a[0] doubleValue], y = [a[1] doubleValue];
            const double H = [NSScreen screens][0].frame.size.height; // repère CG (haut) → Cocoa (bas)
            [w setFrameOrigin:NSMakePoint(x - size / 2, H - y - size / 2)];
            [w.contentView setNeedsDisplay:YES];
        }];
        [app run];
    }
    return 0;
}
