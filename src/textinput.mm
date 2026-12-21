// 输入小窗。游戏自己的输入框不接系统输入法，这里用一个原生输入框代替，打完回车交给游戏。
#import <AppKit/AppKit.h>

#include "textinput.h"

static const NSUInteger kMaxBytes = 255;   // 游戏取结果用的缓冲区是 256 字节，含结尾

@interface NLTextPanel : NSPanel
@end
@implementation NLTextPanel
- (BOOL)canBecomeKeyWindow { return YES; }
- (BOOL)canBecomeMainWindow { return NO; }   // 游戏把抬键事件转给主窗口，让游戏窗口一直是主窗口
@end

@interface NLTextDelegate : NSObject <NSTextFieldDelegate, NSWindowDelegate>
@end

static NLTextPanel *gPanel;
static NSTextField *gField, *gHint;
static NLTextDelegate *gDelegate;
static NSWindow *gBack;                 // 小窗关闭后把键盘还给它
static TextDone gDone;
static NSUInteger gMaxChars = kMaxBytes;
static unsigned short gSwallow = 0xFFFF;   // 关闭小窗那一下的按键，它的抬起不要传给游戏

// 按字数和字节数截断，不会切开一个字
static NSString *clip(NSString *s, BOOL *cut) {
    __block NSUInteger chars = 0, bytes = 0, end = 0;
    [s enumerateSubstringsInRange:NSMakeRange(0, s.length) options:NSStringEnumerationByComposedCharacterSequences
                       usingBlock:^(NSString *sub, NSRange r, NSRange, BOOL *stop) {
                           NSUInteger b = [sub lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
                           if (chars + 1 > gMaxChars || bytes + b > kMaxBytes) { *stop = YES; return; }
                           chars++, bytes += b, end = NSMaxRange(r);
                       }];
    if (cut) *cut = end < s.length;
    return end < s.length ? [s substringToIndex:end] : s;
}

static void finish(bool ok, bool byKey) {
    if (!gDone) return;
    NSString *t = ok ? clip(gField.stringValue, nil) : @"";
    NSEvent *e = NSApp.currentEvent;
    if (byKey && e.type == NSEventTypeKeyDown) gSwallow = e.keyCode;
    TextDone done = gDone;
    gDone = nullptr;
    [gPanel orderOut:nil];
    if (gBack.visible) [gBack makeKeyAndOrderFront:nil];
    gBack = nil;
    done(ok, t.UTF8String ?: "");
}

@implementation NLTextDelegate
- (BOOL)control:(NSControl *)c textView:(NSTextView *)v doCommandBySelector:(SEL)sel {
    if (sel == @selector(insertNewline:)) { finish(true, true); return YES; }
    if (sel == @selector(cancelOperation:)) { finish(false, true); return YES; }
    return NO;
}
- (void)controlTextDidChange:(NSNotification *)n {
    NSTextView *v = n.userInfo[@"NSFieldEditor"];
    if (v.hasMarkedText) return;   // 拼音还没选字，等上屏后再算
    BOOL cut;
    NSString *s = clip(gField.stringValue, &cut);
    if (cut) { gField.stringValue = s; NSBeep(); }
}
- (BOOL)windowShouldClose:(NSWindow *)w { finish(false, false); return NO; }
@end

static void build() {
    gPanel = [[NLTextPanel alloc] initWithContentRect:NSMakeRect(0, 0, 520, 92)
                                            styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskUtilityWindow | NSWindowStyleMaskHUDWindow
                                              backing:NSBackingStoreBuffered
                                                defer:NO];
    gPanel.releasedWhenClosed = NO;
    gPanel.hidesOnDeactivate = NO;
    gPanel.floatingPanel = YES;
    gPanel.becomesKeyOnlyIfNeeded = NO;
    gPanel.collectionBehavior = NSWindowCollectionBehaviorFullScreenAuxiliary | NSWindowCollectionBehaviorMoveToActiveSpace;
    gDelegate = [NLTextDelegate new];
    gPanel.delegate = gDelegate;

    gField = [NSTextField textFieldWithString:@""];
    gField.frame = NSMakeRect(16, 40, 488, 34);
    gField.font = [NSFont systemFontOfSize:20];
    gField.delegate = gDelegate;
    gField.cell.scrollable = YES;
    gField.cell.wraps = NO;
    gHint = [NSTextField labelWithString:@""];
    gHint.frame = NSMakeRect(16, 12, 488, 18);
    gHint.font = [NSFont systemFontOfSize:12];
    gHint.textColor = NSColor.secondaryLabelColor;
    [gPanel.contentView addSubview:gField];
    [gPanel.contentView addSubview:gHint];

    // 游戏把抬键事件直接转给自己的窗口。关小窗那一下（回车或 Esc）的抬键拦下，免得游戏误以为按了回车或返回；
    // 其余抬键照常给游戏，否则打开小窗前按下的键在游戏里会一直算作按着
    [NSEvent addLocalMonitorForEventsMatchingMask:NSEventMaskKeyUp handler:^NSEvent *(NSEvent *e) {
        if (e.keyCode == gSwallow) { gSwallow = 0xFFFF; return nil; }
        return e;
    }];
}

void textShow(const char *title, const char *text, int maxChars, TextDone done) {
    if (!gPanel) build();
    if (gDone) finish(false, false);
    gDone = done;
    gSwallow = 0xFFFF;
    gMaxChars = maxChars > 0 && maxChars < (int)kMaxBytes ? maxChars : kMaxBytes;
    NSString *t = title && *title ? @(title) : nil;
    gPanel.title = t.length ? t : @"输入文字";
    gField.stringValue = clip(@(text ?: "") ?: @"", nil);
    gHint.stringValue = [NSString stringWithFormat:@"回车确认，Esc 取消。最多 %lu 个字", (unsigned long)gMaxChars];

    NSWindow *game = NSApp.mainWindow ?: NSApp.keyWindow;
    if (!game || game == gPanel)
        for (NSWindow *w in NSApp.windows)
            if (w != gPanel && w.visible) { game = w; break; }
    gBack = game;
    gPanel.level = MAX(NSFloatingWindowLevel, (game ? game.level : 0) + 1);
    NSRect area = game ? game.frame : NSScreen.mainScreen.frame, f = gPanel.frame;
    [gPanel setFrameOrigin:NSMakePoint(NSMidX(area) - f.size.width / 2, NSMinY(area) + area.size.height * 0.6)];

    [NSApp activateIgnoringOtherApps:YES];
    [gPanel makeKeyAndOrderFront:nil];
    [gPanel makeFirstResponder:gField];   // 已有文字全选，直接打字就是替换
}

bool textVisible() { return gDone != nullptr; }

void textCancel() { finish(false, false); }
