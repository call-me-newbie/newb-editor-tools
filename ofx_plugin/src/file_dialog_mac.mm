#import "file_dialog.hpp"

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <filesystem>

namespace newb_dialog {

std::string openImageFileDialog(const std::string& initialPath) {
    std::string chosen;

    auto runPanel = [&]() {
        @autoreleasepool {
            NSOpenPanel* panel = [NSOpenPanel openPanel];
            [panel setTitle:@"Choose Custom Logo (PNG / JPG)"];
            [panel setCanChooseFiles:YES];
            [panel setCanChooseDirectories:NO];
            [panel setAllowsMultipleSelection:NO];

            NSMutableArray<UTType*>* types = [NSMutableArray array];
            [types addObject:UTTypePNG];
            [types addObject:UTTypeJPEG];
            [types addObject:UTTypeBMP];
            [types addObject:UTTypeGIF];
            if (UTTypeWebP) [types addObject:UTTypeWebP];
            [panel setAllowedContentTypes:types];

            if (!initialPath.empty()) {
                std::error_code ec;
                std::filesystem::path p(initialPath);
                std::filesystem::path dir = p.has_parent_path() ? p.parent_path() : p;
                if (std::filesystem::exists(dir, ec) && std::filesystem::is_directory(dir, ec)) {
                    NSString* nsDir = [NSString stringWithUTF8String:dir.string().c_str()];
                    if (nsDir) [panel setDirectoryURL:[NSURL fileURLWithPath:nsDir]];
                }
            }

            if ([panel runModal] == NSModalResponseOK) {
                NSURL* url = [panel URL];
                if (url && [url path]) {
                    const char* utf8 = [[url path] UTF8String];
                    if (utf8) chosen = utf8;
                }
            }
        }
    };

    if ([NSThread isMainThread]) {
        runPanel();
    } else {
        dispatch_sync(dispatch_get_main_queue(), ^{
            runPanel();
        });
    }

    return chosen;
}

} // namespace newb_dialog
