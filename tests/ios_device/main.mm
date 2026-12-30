// Runs the gtest tests built into the app (CMakeLists.txt) once it has
// launched, prints gtest's output and "CAMPELLO_DEVICE_TESTS_DONE <status>",
// and quits. Arguments after the bundle id reach gtest (--gtest_filter=...).
#import <UIKit/UIKit.h>
#include <gtest/gtest.h>
#include <cstdio>
#include <cstdlib>

static int g_argc;
static char** g_argv;

@interface DeviceTestsDelegate : UIResponder <UIApplicationDelegate>
@end

@implementation DeviceTestsDelegate
- (BOOL)application:(UIApplication*)application didFinishLaunchingWithOptions:(NSDictionary*)options
{
    dispatch_async(dispatch_get_main_queue(), ^{
        testing::InitGoogleTest(&g_argc, g_argv);
        const int status = RUN_ALL_TESTS();
        std::printf("CAMPELLO_DEVICE_TESTS_DONE %d\n", status);
        std::fflush(stdout);
        std::exit(status);
    });
    return YES;
}
@end

int main(int argc, char* argv[])
{
    g_argc = argc;
    g_argv = argv;
    @autoreleasepool {
        return UIApplicationMain(argc, argv, nil, NSStringFromClass([DeviceTestsDelegate class]));
    }
}
