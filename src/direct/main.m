/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * One Unreal Engine 4 game as an app of its own: it opens straight into the game, with no launcher and no JIT.
 * scripts/build_direct_ipa.sh puts the APK in the bundle as game.apk, and its libraries, converted ahead of time, in Frameworks.
 */
#import <AVFoundation/AVFoundation.h>
#import <AuthenticationServices/AuthenticationServices.h>
#import <GameController/GameController.h>
#import <QuartzCore/CAMetalLayer.h>
#import <UIKit/UIKit.h>

#include "husk-tl-ld.h"
#include "husk-tl-unity-app.h"

@interface GameView : UIView <ASWebAuthenticationPresentationContextProviding>
@end

static __weak GameView *g_view;
static ASWebAuthenticationSession *g_auth;          /* lives while the login page is up */

/* The login page through the proxy built into the app (HuskProxy), which a web page cannot be given: a server there that signs in by itself sends back to
 * the game at once. Anything else (a page to fill in) is told as nil, and shown. */
@interface ProxyLogin : NSObject <NSURLSessionTaskDelegate>
@property (nonatomic, copy) NSString *scheme;
@property (nonatomic, copy) void (^done)(NSURL *);
@end
@implementation ProxyLogin
- (void)finish:(NSURL *)u { void (^d)(NSURL *) = self.done; self.done = nil; if (d) dispatch_async(dispatch_get_main_queue(), ^{ d(u); }); }
- (void)URLSession:(NSURLSession *)s task:(NSURLSessionTask *)t willPerformHTTPRedirection:(NSHTTPURLResponse *)r newRequest:(NSURLRequest *)q completionHandler:(void (^)(NSURLRequest *))go
{
    bool back = [q.URL.scheme caseInsensitiveCompare:self.scheme] == NSOrderedSame;
    if (back) [self finish:q.URL];
    go(back ? nil : q);
}
- (void)URLSession:(NSURLSession *)s didReceiveChallenge:(NSURLAuthenticationChallenge *)c completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition, NSURLCredential *))go
{
    /* such a proxy (Fiddler) answers for every site with a certificate of its own; only this request, which carries nothing of the user's, takes it */
    bool tls = [c.protectionSpace.authenticationMethod isEqualToString:NSURLAuthenticationMethodServerTrust];
    go(tls ? NSURLSessionAuthChallengeUseCredential : NSURLSessionAuthChallengePerformDefaultHandling, tls ? [NSURLCredential credentialForTrust:c.protectionSpace.serverTrust] : nil);
}
- (void)URLSession:(NSURLSession *)s task:(NSURLSessionTask *)t didCompleteWithError:(NSError *)e { [self finish:nil]; [s finishTasksAndInvalidate]; }
@end

/* The proxy built in, where the system has none of its own; nil otherwise. */
static NSDictionary *own_proxy(void)
{
    NSArray<NSString *> *p = [[NSBundle.mainBundle objectForInfoDictionaryKey:@"HuskProxy"] componentsSeparatedByString:@":"];
    NSDictionary *sys = CFBridgingRelease(CFNetworkCopySystemProxySettings());
    if (p.count != 2 || [sys[(id)kCFNetworkProxiesHTTPEnable] boolValue]) return nil;
    return @{ @"HTTPEnable": @1, @"HTTPProxy": p[0], @"HTTPPort": @(p[1].intValue), @"HTTPSEnable": @1, @"HTTPSProxy": p[0], @"HTTPSPort": @(p[1].intValue) };
}

static void show_login_page(NSURL *page, NSString *back);
static void show_login(const char *url, const char *scheme)
{
    NSURL *page = [NSURL URLWithString:@(url)];
    NSString *back = @(scheme);
    NSDictionary *proxy = own_proxy();
    if (!page || !proxy) { show_login_page(page, back); return; }
    ProxyLogin *l = [ProxyLogin new];
    l.scheme = back;
    l.done = ^(NSURL *to) { if (to) husk_ue4_auth_response(to.absoluteString.UTF8String); else show_login_page(page, back); };
    NSURLSessionConfiguration *c = NSURLSessionConfiguration.ephemeralSessionConfiguration;
    c.connectionProxyDictionary = proxy; c.timeoutIntervalForRequest = 20;
    [[[NSURLSession sessionWithConfiguration:c delegate:l delegateQueue:nil] dataTaskWithURL:page] resume];
}
static void show_login_page(NSURL *page, NSString *back)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        if (!page) { husk_ue4_auth_response(NULL); return; }
        [g_auth cancel];
        g_auth = [[ASWebAuthenticationSession alloc] initWithURL:page callbackURLScheme:back completionHandler:^(NSURL *to, NSError *e) {
            dispatch_async(dispatch_get_main_queue(), ^{ husk_ue4_auth_response(to.absoluteString.UTF8String); });
        }];
        g_auth.presentationContextProvider = g_view;
        if (![g_auth start]) husk_ue4_auth_response(NULL);
    });
}

/* A text box of the game's, as an alert with a field: the box itself may be behind the keyboard. */
static void show_text(const char *label, const char *text, int type)
{
    NSString *title = label ? @(label) : nil, *old = text ? @(text) : nil;
    dispatch_async(dispatch_get_main_queue(), ^{
        static __weak UIAlertController *up;
        UIViewController *root = g_view.window.rootViewController;
        if (!old) { [up dismissViewControllerAnimated:NO completion:nil]; return; }
        if (up) return;                                     /* asked again for the box that is open */
        UIAlertController *a = [UIAlertController alertControllerWithTitle:title message:nil preferredStyle:UIAlertControllerStyleAlert];
        [a addTextFieldWithConfigurationHandler:^(UITextField *f) {
            int kind = type & 0xf, look = type & 0xff0;     /* android.text.InputType */
            f.text = old;
            f.secureTextEntry = kind == 1 && (look == 0x80 || look == 0xe0);
            f.keyboardType = kind == 2 ? UIKeyboardTypeNumbersAndPunctuation : look == 0x20 ? UIKeyboardTypeEmailAddress : look == 0x10 ? UIKeyboardTypeURL : UIKeyboardTypeDefault;
            f.autocorrectionType = UITextAutocorrectionTypeNo; f.autocapitalizationType = UITextAutocapitalizationTypeNone;
        }];
        __weak UIAlertController *w = a;
        [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:^(UIAlertAction *x) { husk_ue4_text_result(NULL); }]];
        UIAlertAction *ok = [UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:^(UIAlertAction *x) { husk_ue4_text_result(w.textFields[0].text.UTF8String ?: ""); }];
        [a addAction:ok]; a.preferredAction = ok;           /* what Return presses */
        up = a;
        [root presentViewController:a animated:YES completion:nil];
    });
}

/* Controllers: a place in g_pads is the controller's number to the game. Bits as in husk-tl-gamepad.h (TL_PAD_*). */
static GCController *g_pads[4];

static void pad_send(int slot)
{
    GCExtendedGamepad *p = g_pads[slot].extendedGamepad;
    GCControllerButtonInput *b[] = { p.buttonA, p.buttonB, p.buttonX, p.buttonY, p.leftShoulder, p.rightShoulder, p.leftThumbstickButton, p.rightThumbstickButton,
                                     p.buttonMenu, p.buttonOptions, p.buttonHome, p.dpad.up, p.dpad.down, p.dpad.left, p.dpad.right };
    unsigned down = 0;
    for (int i = 0; i < 15; i++) if (b[i].pressed) down |= 1u << i;
    husk_gamepad_update(slot, down, p.leftThumbstick.xAxis.value, p.leftThumbstick.yAxis.value,
                        p.rightThumbstick.xAxis.value, p.rightThumbstick.yAxis.value, p.leftTrigger.value, p.rightTrigger.value);
}

/* After one comes or goes, and when the app is back in front, where changes meanwhile were not told. */
static void pads_sync(void)
{
    NSArray<GCController *> *now = GCController.controllers;
    for (int i = 0; i < 4; i++) if (g_pads[i] && ![now containsObject:g_pads[i]]) { husk_gamepad_update(i, 0, 0, 0, 0, 0, 0, 0); husk_gamepad_disconnect(i); g_pads[i] = nil; }
    for (GCController *c in now) {
        int slot = -1;
        for (int i = 0; i < 4; i++) if (g_pads[i] == c) slot = i;
        if (slot >= 0) { pad_send(slot); continue; }
        for (int i = 3; i >= 0; i--) if (!g_pads[i]) slot = i;
        if (slot < 0 || !c.extendedGamepad) continue;
        g_pads[slot] = c;
        husk_gamepad_connect(slot, c.vendorName.UTF8String);
        c.extendedGamepad.buttonMenu.preferredSystemGestureState = GCSystemGestureStateDisabled;        /* the game's, not iOS's */
        c.extendedGamepad.buttonOptions.preferredSystemGestureState = GCSystemGestureStateDisabled;
        c.extendedGamepad.valueChangedHandler = ^(GCExtendedGamepad *g, GCControllerElement *e) { pad_send(slot); };
    }
}

@implementation GameView {
    BOOL _started;
    UITouch *_slots[10];                /* a touch's place here is its Android pointer id */
}

+ (Class)layerClass { return CAMetalLayer.class; }
- (ASPresentationAnchor)presentationAnchorForWebAuthenticationSession:(ASWebAuthenticationSession *)s { return self.window; }

- (void)safeAreaInsetsDidChange
{
    [super safeAreaInsetsDidChange];
    if (NSProcessInfo.processInfo.isiOSAppOnMac) return;     /* a window has no notch */
    CGSize s = self.bounds.size; UIEdgeInsets e = self.safeAreaInsets;
    if (s.width > s.height && s.height > 0) husk_ue4_set_safe_area(e.left / s.width, e.top / s.height, e.right / s.width, e.bottom / s.height);
}

- (void)layoutSubviews
{
    [super layoutSubviews];
    CGFloat k = self.contentScaleFactor;
    int w = (int)lround(self.bounds.size.width * k), h = (int)lround(self.bounds.size.height * k);
    if (_started || !self.window || w <= h) return;         /* the game is told its size once: wait for landscape */
    _started = YES;
    [self safeAreaInsetsDidChange];                         /* it may have come before the view was landscape */
    ((CAMetalLayer *)self.layer).drawableSize = CGSizeMake(w, h);

    NSBundle *b = NSBundle.mainBundle;
    NSString *data = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES)[0];
    setenv("TL_NO_XMEM", "1", 1);                           /* never ask for executable memory */
    setenv("TL_UE4_NO_VULKAN", "1", 1);
    if (NSProcessInfo.processInfo.isiOSAppOnMac) setenv("TL_UE4_FULL_RES", "1", 1);
    g_view = self;
    husk_ue4_set_auth_handler(show_login);
    husk_ue4_set_text_handler(show_text);
    tl_ld_set_aot_dir(b.privateFrameworksPath.fileSystemRepresentation);
    if (!husk_ue4_launch([b pathForResource:@"game" ofType:@"apk"].fileSystemRepresentation, data.fileSystemRepresentation,
                         (__bridge void *)self.layer, w, h,
                         [b.privateFrameworksPath stringByAppendingPathComponent:@"libANGLE-shared.dylib"].fileSystemRepresentation,
                         [b pathForResource:@"cacert" ofType:@"pem"].fileSystemRepresentation)) {
        [self showFailure];
        return;
    }
    [NSTimer scheduledTimerWithTimeInterval:1 repeats:YES block:^(NSTimer *t) {
        int state = husk_unity_state();
        if (state == HUSK_UNITY_STARTING) return;
        [t invalidate];
        if (state == HUSK_UNITY_FAILED) [self showFailure];
    }];
}

- (void)showFailure
{
    UILabel *l = [[UILabel alloc] initWithFrame:self.bounds];
    l.text = @"The game could not start.\nSee native-run.log in this app's folder in Files.";
    l.numberOfLines = 0; l.textAlignment = NSTextAlignmentCenter; l.textColor = UIColor.whiteColor;
    [self addSubview:l];
}

- (void)send:(NSSet<UITouch *> *)touches phase:(int)phase
{
    CGFloat k = self.contentScaleFactor;
    for (UITouch *t in touches) {
        int id = -1;
        for (int i = 0; i < 10; i++) if (_slots[i] == t) id = i;
        if (phase == 0) for (int i = 0; i < 10 && id < 0; i++) if (!_slots[i]) { _slots[i] = t; id = i; }
        if (id < 0) continue;
        CGPoint p = [t locationInView:self];
        husk_unity_touch(phase, id, (float)(p.x * k), (float)(p.y * k));
        if (phase == 2) _slots[id] = nil;
    }
}
- (void)touchesBegan:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e { [self send:t phase:0]; }
- (void)touchesMoved:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e { [self send:t phase:1]; }
- (void)touchesEnded:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e { [self send:t phase:2]; }
- (void)touchesCancelled:(NSSet<UITouch *> *)t withEvent:(UIEvent *)e { [self send:t phase:2]; }
@end

/* The Mac's screen, less the strip beside its camera, and its pixels per point: an iPhone app there is told of an iPhone's. */
static CGRect mac_screen(CGFloat *scale)
{
    id screen = [NSClassFromString(@"NSScreen") valueForKey:@"mainScreen"];
    CGRect r = CGRectZero; UIEdgeInsets e = UIEdgeInsetsZero;           /* laid out as NSEdgeInsets is */
    if (screen) {
        [[screen valueForKey:@"frame"] getValue:&r size:sizeof(r)];
        [[screen valueForKey:@"safeAreaInsets"] getValue:&e size:sizeof(e)];
        *scale = [[screen valueForKey:@"backingScaleFactor"] doubleValue];
    }
    if (r.size.width <= r.size.height || *scale < 1) { r = UIScreen.mainScreen.bounds; *scale = UIScreen.mainScreen.nativeScale; e = UIEdgeInsetsZero; }
    return CGRectMake(0, 0, r.size.width, r.size.height - e.top);
}

@interface GameController : UIViewController
@end
@implementation GameController { GameView *_game; }
- (void)loadView
{
    _game = [GameView new];
    _game.multipleTouchEnabled = YES;
    _game.backgroundColor = UIColor.blackColor;
    _game.contentScaleFactor = UIScreen.mainScreen.nativeScale;
    _game.layer.opaque = YES;                               /* the game leaves its 3D picture at alpha 0, which would show as black */
    self.view = _game;
    if (!NSProcessInfo.processInfo.isiOSAppOnMac) return;
    /* On a Mac the game is drawn for the whole screen, and that picture is fitted to the window, whatever its size. */
    CGFloat k = 0;
    _game.bounds = mac_screen(&k);
    _game.contentScaleFactor = k;
    self.view = [UIView new];
    self.view.backgroundColor = UIColor.blackColor;
    [self.view addSubview:_game];
}
- (void)viewDidLayoutSubviews
{
    [super viewDidLayoutSubviews];
    if (_game == self.view) return;
    CGSize w = self.view.bounds.size, g = _game.bounds.size;
    CGFloat fit = MIN(w.width / g.width, w.height / g.height);
    if (fit <= 0) return;
    _game.transform = CGAffineTransformMakeScale(fit, fit);
    _game.center = CGPointMake(w.width / 2, w.height / 2);
}
- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return NSProcessInfo.processInfo.isiOSAppOnMac ? UIInterfaceOrientationMaskAll : UIInterfaceOrientationMaskLandscape; }
- (BOOL)prefersStatusBarHidden { return YES; }
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }
- (UIRectEdge)preferredScreenEdgesDeferringSystemGestures { return UIRectEdgeAll; }
@end

@interface SceneDelegate : UIResponder <UIWindowSceneDelegate>
@property (nonatomic, strong) UIWindow *window;
@end
@implementation SceneDelegate
- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session options:(UISceneConnectionOptions *)options
{
    self.window = [[UIWindow alloc] initWithWindowScene:(UIWindowScene *)scene];
    self.window.rootViewController = [GameController new];
    [self.window makeKeyAndVisible];
}
- (void)sceneDidBecomeActive:(UIScene *)scene { husk_unity_set_paused(false); pads_sync(); }
- (void)sceneWillResignActive:(UIScene *)scene { husk_unity_set_paused(true); }
@end

@interface AppDelegate : UIResponder <UIApplicationDelegate>
@end
@implementation AppDelegate
- (BOOL)application:(UIApplication *)app didFinishLaunchingWithOptions:(NSDictionary *)options
{
    app.idleTimerDisabled = YES;
    [AVAudioSession.sharedInstance setCategory:AVAudioSessionCategoryPlayback error:nil];
    [AVAudioSession.sharedInstance setActive:YES error:nil];
    for (NSNotificationName n in @[ GCControllerDidConnectNotification, GCControllerDidDisconnectNotification ])
        [NSNotificationCenter.defaultCenter addObserverForName:n object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *note) { pads_sync(); }];
    return YES;
}
@end

int main(int argc, char **argv)
{
    @autoreleasepool { return UIApplicationMain(argc, argv, nil, @"AppDelegate"); }
}
