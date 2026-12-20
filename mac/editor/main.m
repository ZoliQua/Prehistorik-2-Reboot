/*
 * Prehistorik 2 level editor window for the macOS app: the web editor (web/editor) in a
 * WebKit window, served by server.c from the app's own data folder.
 *
 *   pre2-editor --datapath=DIR [--editor=DIR] [--level=N]
 */

#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>
#include <stdlib.h>
#include "server.h"

@interface EditorDelegate : NSObject <NSApplicationDelegate, WKUIDelegate, NSWindowDelegate>
@property (strong) NSWindow *window;
@property (strong) WKWebView *webView;
@property (copy) NSString *url;
@end

@implementation EditorDelegate

- (void)applicationDidFinishLaunching:(NSNotification *)note {
	const NSRect frame = NSMakeRect(0, 0, 1440, 900);
	self.window = [[NSWindow alloc] initWithContentRect:frame
		styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
		backing:NSBackingStoreBuffered defer:NO];
	self.window.title = @"Prehistorik 2 – pályaszerkesztő";
	self.window.delegate = self;
	self.window.minSize = NSMakeSize(900, 560);
	[self.window setFrameAutosaveName:@"Pre2LevelEditor"];
	WKWebViewConfiguration *config = [[WKWebViewConfiguration alloc] init];
	self.webView = [[WKWebView alloc] initWithFrame:frame configuration:config];
	self.webView.UIDelegate = self;
	self.window.contentView = self.webView;
	[self.webView loadRequest:[NSURLRequest requestWithURL:[NSURL URLWithString:self.url]]];
	[self.window center];
	[self.window makeKeyAndOrderFront:nil];
	[NSApp activateIgnoringOtherApps:YES];
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app {
	return YES;
}

/* window.confirm (unsaved changes) and window.alert of the page */
- (void)webView:(WKWebView *)webView runJavaScriptConfirmPanelWithMessage:(NSString *)message
	initiatedByFrame:(WKFrameInfo *)frame completionHandler:(void (^)(BOOL))completionHandler {
	NSAlert *alert = [[NSAlert alloc] init];
	alert.messageText = message;
	[alert addButtonWithTitle:@"Igen"];
	[alert addButtonWithTitle:@"Mégse"];
	completionHandler([alert runModal] == NSAlertFirstButtonReturn);
}

- (void)webView:(WKWebView *)webView runJavaScriptAlertPanelWithMessage:(NSString *)message
	initiatedByFrame:(WKFrameInfo *)frame completionHandler:(void (^)(void))completionHandler {
	NSAlert *alert = [[NSAlert alloc] init];
	alert.messageText = message;
	[alert runModal];
	completionHandler();
}

/* closing with unsaved changes asks first, like the page's beforeunload */
- (BOOL)windowShouldClose:(NSWindow *)sender {
	__block BOOL done = NO, changed = NO;
	[self.webView evaluateJavaScript:@"window.__editor && window.__editor.changed ? window.__editor.changed() : false"
		completionHandler:^(id result, NSError *error) {
			changed = [result boolValue];
			done = YES;
		}];
	while (!done) {
		[[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
	}
	if (!changed) {
		return YES;
	}
	NSAlert *alert = [[NSAlert alloc] init];
	alert.messageText = @"A nem mentett változások elvesznek. Bezárod?";
	[alert addButtonWithTitle:@"Bezárás"];
	[alert addButtonWithTitle:@"Mégse"];
	return [alert runModal] == NSAlertFirstButtonReturn;
}

@end

static NSMenu *build_menu(void) {
	NSMenu *bar = [[NSMenu alloc] init];
	NSMenuItem *appItem = [[NSMenuItem alloc] init];
	[bar addItem:appItem];
	NSMenu *appMenu = [[NSMenu alloc] init];
	[appMenu addItemWithTitle:@"Kilépés a szerkesztőből" action:@selector(terminate:) keyEquivalent:@"q"];
	appItem.submenu = appMenu;
	/* copy, paste, select all for the page; no undo item: the page handles Cmd+Z itself */
	NSMenuItem *editItem = [[NSMenuItem alloc] init];
	[bar addItem:editItem];
	NSMenu *editMenu = [[NSMenu alloc] initWithTitle:@"Szerkesztés"];
	[editMenu addItemWithTitle:@"Kivágás" action:@selector(cut:) keyEquivalent:@"x"];
	[editMenu addItemWithTitle:@"Másolás" action:@selector(copy:) keyEquivalent:@"c"];
	[editMenu addItemWithTitle:@"Beillesztés" action:@selector(paste:) keyEquivalent:@"v"];
	[editMenu addItemWithTitle:@"Összes kijelölése" action:@selector(selectAll:) keyEquivalent:@"a"];
	editItem.submenu = editMenu;
	NSMenuItem *windowItem = [[NSMenuItem alloc] init];
	[bar addItem:windowItem];
	NSMenu *windowMenu = [[NSMenu alloc] initWithTitle:@"Ablak"];
	[windowMenu addItemWithTitle:@"Bezárás" action:@selector(performClose:) keyEquivalent:@"w"];
	[windowMenu addItemWithTitle:@"Kis méret" action:@selector(performMiniaturize:) keyEquivalent:@"m"];
	[windowMenu addItemWithTitle:@"Teljes képernyő" action:@selector(toggleFullScreen:) keyEquivalent:@"f"];
	windowItem.submenu = windowMenu;
	return bar;
}

/* the editor page: Resources/editor in the app bundle, web/dist/editor next to a development build */
static NSString *find_editor_dir(void) {
	NSFileManager *fm = [NSFileManager defaultManager];
	NSString *exe = [[[NSBundle mainBundle] executablePath] stringByResolvingSymlinksInPath];
	NSString *exeDir = [exe stringByDeletingLastPathComponent];
	NSArray *candidates = @[
		[[exeDir stringByAppendingPathComponent:@"../Resources/editor"] stringByStandardizingPath],
		[exeDir stringByAppendingPathComponent:@"web/dist/editor"],
		[exeDir stringByAppendingPathComponent:@"editor"],
	];
	for (NSString *dir in candidates) {
		if ([fm fileExistsAtPath:[dir stringByAppendingPathComponent:@"index.html"]]) {
			return dir;
		}
	}
	return nil;
}

int main(int argc, const char *argv[]) {
	@autoreleasepool {
		NSString *dataDir = nil, *editorDir = nil;
		int level = 1;
		for (int i = 1; i < argc; ++i) {
			if (!strncmp(argv[i], "--datapath=", 11)) {
				dataDir = [NSString stringWithUTF8String:argv[i] + 11];
			} else if (!strncmp(argv[i], "--editor=", 9)) {
				editorDir = [NSString stringWithUTF8String:argv[i] + 9];
			} else if (!strncmp(argv[i], "--level=", 8)) {
				level = atoi(argv[i] + 8) + 1;
			}
		}
		if (!editorDir) {
			editorDir = find_editor_dir();
		}
		if (!dataDir || !editorDir) {
			fprintf(stderr, "Usage: %s --datapath=DIR [--editor=DIR] (editor page %s)\n", argv[0], editorDir ? "found" : "not found");
			return 1;
		}
		dataDir = [[dataDir stringByExpandingTildeInPath] stringByStandardizingPath];
		uint8_t random[16];
		arc4random_buf(random, sizeof(random));
		char token[33];
		for (int i = 0; i < 16; ++i) {
			snprintf(token + i * 2, 3, "%02x", random[i]);
		}
		const int port = server_start(editorDir.fileSystemRepresentation, dataDir.fileSystemRepresentation, token);
		if (port < 0) {
			fprintf(stderr, "Cannot start the editor server\n");
			return 1;
		}
		NSApplication *app = [NSApplication sharedApplication];
		[app setActivationPolicy:NSApplicationActivationPolicyRegular];
		app.mainMenu = build_menu();
		EditorDelegate *delegate = [[EditorDelegate alloc] init];
		delegate.url = [NSString stringWithFormat:@"http://127.0.0.1:%d/?native=%s&level=%d", port, token, level];
		fprintf(stdout, "Level editor at %s\n", delegate.url.UTF8String);
		fflush(stdout);
		app.delegate = delegate;
		[app run];
	}
	return 0;
}
