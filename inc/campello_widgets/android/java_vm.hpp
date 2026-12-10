#pragma once

#include <jni.h>

namespace systems::leal::campello_widgets
{

    /**
     * @brief Gives campello_widgets the Java VM it draws text through.
     *
     * Text is drawn with Android's Canvas and Paint through JNI, so it needs
     * the process's JavaVM. runApp() passes it on its own; call this yourself
     * when campello_widgets runs without runApp(), from a JNI library (in its
     * `JNI_OnLoad`, for example, or a library loaded by `app_process`), before
     * any text is measured or drawn. Without it, text draws nothing there.
     *
     * @code
     * #include <campello_widgets/android/java_vm.hpp>
     *
     * extern "C" JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*)
     * {
     *     systems::leal::campello_widgets::setAndroidJavaVM(vm);
     *     return JNI_VERSION_1_6;
     * }
     * @endcode
     */
    void setAndroidJavaVM(JavaVM* vm);

}
