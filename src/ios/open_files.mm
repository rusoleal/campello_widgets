// Files other apps open in this one (Files' "Open in", Share, AirDrop): to
// the app's open-files handler (ui/open_files.hpp), as paths it can read.

#import <UIKit/UIKit.h>

#include "ios_window_internal.h"

#include <campello_widgets/ui/open_files.hpp>

#include <string>
#include <vector>

namespace Widgets = ::systems::leal::campello_widgets;

namespace
{
    /// Inside `folder` (a standardised path, with or without the slash)?
    bool isInside(NSString* path, NSString* folder)
    {
        if (!path || !folder) return false;
        NSString* f = [folder hasSuffix:@"/"] ? folder : [folder stringByAppendingString:@"/"];
        return [path.stringByStandardizingPath hasPrefix:f];
    }
}

void cwIOSOpenURLs(NSArray<NSURL*>* urls)
{
    // A file can be the app's for now only (opened in place: a security-scoped
    // URL into another app's or a cloud's storage) or handed in (a copy in
    // Documents/Inbox). Either way the app gets its own copy, in a folder of
    // its own (two files may have the same name), readable for as long as it
    // likes; the system empties tmp when it needs the space.
    NSFileManager* fm = NSFileManager.defaultManager;
    NSString* inbox = [[NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES) firstObject]
        stringByAppendingPathComponent:@"Inbox"];
    NSString* opened = [NSTemporaryDirectory() stringByAppendingPathComponent:@"campello_opened"];

    std::vector<std::string> paths;
    for (NSURL* url in urls)
    {
        if (!url.isFileURL) continue;
        const BOOL scoped = [url startAccessingSecurityScopedResource];
        NSString* folder = [opened stringByAppendingPathComponent:NSUUID.UUID.UUIDString];
        NSString* name = url.lastPathComponent.length ? url.lastPathComponent : @"file";
        NSURL* to = [NSURL fileURLWithPath:[folder stringByAppendingPathComponent:name]];
        NSError* error = nil;
        // A file in the cloud may not be here yet: coordinated reading waits for it.
        __block BOOL copied = NO;
        __block NSError* copyError = nil;
        if ([fm createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:&error])
        {
            NSFileCoordinator* coordinator = [[NSFileCoordinator alloc] initWithFilePresenter:nil];
            [coordinator coordinateReadingItemAtURL:url
                                            options:NSFileCoordinatorReadingWithoutChanges
                                              error:&error
                                         byAccessor:^(NSURL* readable) {
                                             copied = [fm copyItemAtURL:readable toURL:to error:&copyError];
                                         }];
        }
        if (scoped) [url stopAccessingSecurityScopedResource];
        if (copied)
        {
            paths.emplace_back(to.path.fileSystemRepresentation);
            // The system's copy in the Inbox isn't needed any more.
            if (isInside(url.path, inbox)) [fm removeItemAtURL:url error:nil];
        }
        else
        {
            NSLog(@"campello_widgets: can't open %@: %@", url, copyError ?: error);
        }
    }
    Widgets::deliverOpenFiles(paths);
}

void cwIOSOpenURLContexts(NSSet<UIOpenURLContext*>* contexts)
{
    NSMutableArray<NSURL*>* urls = [NSMutableArray array];
    for (UIOpenURLContext* context in contexts) [urls addObject:context.URL];
    cwIOSOpenURLs(urls);
}
