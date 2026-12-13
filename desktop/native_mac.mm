#include "native.hpp"
#include "paths.hpp"
#import <AppKit/AppKit.h>
#import <WebKit/WebKit.h>
#import <objc/runtime.h>

@interface OpenusBrowserDelegate : NSObject <WKNavigationDelegate, WKDownloadDelegate>
@property(nonatomic, copy) NSString *origin;
@property(nonatomic, weak) NSWindow *owner;
@end

@implementation OpenusBrowserDelegate
- (BOOL)allowsURL:(NSURL *)url {
    NSString *value = url.absoluteString;
    return [value isEqualToString:@"about:blank"] || [value isEqualToString:self.origin] ||
           [value hasPrefix:[self.origin stringByAppendingString:@"/"]] ||
           [value hasPrefix:[@"blob:" stringByAppendingString:[self.origin
                                                                  stringByAppendingString:@"/"]]];
}
- (void)webView:(WKWebView *)webView
    decidePolicyForNavigationAction:(WKNavigationAction *)action
                    decisionHandler:(void (^)(WKNavigationActionPolicy))handler {
    if (![self allowsURL:action.request.URL]) {
        handler(WKNavigationActionPolicyCancel);
        return;
    }
    if (action.shouldPerformDownload) {
        handler(WKNavigationActionPolicyDownload);
        return;
    }
    handler(WKNavigationActionPolicyAllow);
}
- (void)webView:(WKWebView *)webView
    decidePolicyForNavigationResponse:(WKNavigationResponse *)response
                      decisionHandler:(void (^)(WKNavigationResponsePolicy))handler {
    if (![self allowsURL:response.response.URL]) {
        handler(WKNavigationResponsePolicyCancel);
        return;
    }
    handler(response.canShowMIMEType ? WKNavigationResponsePolicyAllow
                                     : WKNavigationResponsePolicyDownload);
}
- (void)webView:(WKWebView *)webView
     navigationAction:(WKNavigationAction *)action
    didBecomeDownload:(WKDownload *)download {
    download.delegate = self;
}
- (void)webView:(WKWebView *)webView
    navigationResponse:(WKNavigationResponse *)response
     didBecomeDownload:(WKDownload *)download {
    download.delegate = self;
}
- (void)download:(WKDownload *)download
    decideDestinationUsingResponse:(NSURLResponse *)response
                 suggestedFilename:(NSString *)filename
                 completionHandler:(void (^)(NSURL *))handler {
    NSSavePanel *panel = [NSSavePanel savePanel];
    panel.nameFieldStringValue =
        filename.lastPathComponent.length ? filename.lastPathComponent : @"download";
    panel.canCreateDirectories = YES;
    panel.directoryURL = [NSFileManager.defaultManager URLsForDirectory:NSDownloadsDirectory
                                                              inDomains:NSUserDomainMask]
                             .firstObject;
    if (!self.owner) {
        handler(nil);
        return;
    }
    [panel beginSheetModalForWindow:self.owner
                  completionHandler:^(NSModalResponse result) {
                    handler(result == NSModalResponseOK ? panel.URL : nil);
                  }];
}
- (void)download:(WKDownload *)download
    didFailWithError:(NSError *)error
          resumeData:(NSData *)data {
    if (error.code == NSURLErrorCancelled || !self.owner)
        return;
    NSAlert *alert = [NSAlert new];
    alert.messageText = @"Не удалось скачать файл";
    alert.informativeText = error.localizedDescription;
    [alert beginSheetModalForWindow:self.owner completionHandler:nil];
}
@end

namespace openus {
void prepare_native_application() {}
void configure_native_window(void *native_window, void *browser, const std::string &origin) {
    NSWindow *window = (__bridge NSWindow *)native_window;
    WKWebView *webview = (__bridge WKWebView *)browser;
    OpenusBrowserDelegate *delegate = [OpenusBrowserDelegate new];
    delegate.origin = [NSString stringWithUTF8String:origin.c_str()];
    delegate.owner = window;
    static char delegate_key;
    objc_setAssociatedObject(webview, &delegate_key, delegate, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    webview.navigationDelegate = delegate;
    webview.allowsBackForwardNavigationGestures = NO;
    NSMenu *menu = [NSMenu new];
    NSMenuItem *application = [NSMenuItem new];
    application.submenu = [[NSMenu alloc] initWithTitle:@"Openus"];
    [application.submenu addItemWithTitle:@"Скрыть Openus"
                                   action:@selector(hide:)
                            keyEquivalent:@"h"];
    [application.submenu addItem:[NSMenuItem separatorItem]];
    [application.submenu addItemWithTitle:@"Завершить Openus"
                                   action:@selector(terminate:)
                            keyEquivalent:@"q"];
    [menu addItem:application];
    NSMenuItem *editing = [NSMenuItem new];
    editing.submenu = [[NSMenu alloc] initWithTitle:@"Правка"];
    [editing.submenu addItemWithTitle:@"Отменить" action:@selector(undo:) keyEquivalent:@"z"];
    [editing.submenu addItem:[NSMenuItem separatorItem]];
    [editing.submenu addItemWithTitle:@"Вырезать" action:@selector(cut:) keyEquivalent:@"x"];
    [editing.submenu addItemWithTitle:@"Копировать" action:@selector(copy:) keyEquivalent:@"c"];
    [editing.submenu addItemWithTitle:@"Вставить" action:@selector(paste:) keyEquivalent:@"v"];
    [editing.submenu addItemWithTitle:@"Выбрать всё"
                               action:@selector(selectAll:)
                        keyEquivalent:@"a"];
    [menu addItem:editing];
    NSApp.mainMenu = menu;
    const auto icon = app_icon_path();
    if (!icon.empty()) {
        NSImage *image = [[NSImage alloc] initWithContentsOfFile:
            [NSString stringWithUTF8String:icon.c_str()]];
        if (image)
            NSApp.applicationIconImage = image;
    }
    [window center];
    [NSApp activateIgnoringOtherApps:YES];
}

void show_app_error(const std::string &message) {
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        [NSApp activateIgnoringOtherApps:YES];
        NSAlert *alert = [NSAlert new];
        alert.messageText = @"Openus";
        alert.informativeText = [NSString stringWithUTF8String:message.c_str()];
        [alert addButtonWithTitle:@"Закрыть"];
        [alert runModal];
    }
}
} // namespace openus
