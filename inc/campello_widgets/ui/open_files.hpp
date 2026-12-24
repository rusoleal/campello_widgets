#pragma once

#include <functional>
#include <string>
#include <vector>

namespace systems::leal::campello_widgets
{

    /**
     * @brief Files the platform asks the app to open: on macOS a document
     * double-clicked in Finder, dropped on the Dock icon or opened with
     * `open -a App file`; on iOS and iPadOS a file opened in the app from
     * Files, Share or AirDrop. The app's Info.plist declares the document
     * types it handles (CFBundleDocumentTypes, and on iOS
     * UTImportedTypeDeclarations for types of its own).
     *
     * On iOS the paths are the app's own copies, in its temporary folder:
     * readable for as long as it likes, never the original (a file opened
     * in place stays where it is, untouched). Other platforms deliver the
     * files' own paths. Android and Windows don't deliver yet: an app
     * reads its activity's intents, or its command line, itself.
     *
     * These don't arrive as command-line arguments. At launch they can
     * come before the app has set its handler, so they're queued and
     * delivered when it is set. The handler runs on the UI thread.
     *
     * @code
     * setOpenFilesHandler([doc](const std::vector<std::string>& paths) {
     *     doc->open(paths.front());
     * });
     * @endcode
     */
    using OpenFilesHandler = std::function<void(const std::vector<std::string>& paths)>;

    /// Sets (or, with nullptr, clears) the handler; files queued so far
    /// go to it at once.
    void setOpenFilesHandler(OpenFilesHandler handler);

    /// Platform side (and tests): files to open, to the handler or queued
    /// until one is set. UI thread.
    void deliverOpenFiles(const std::vector<std::string>& paths);

} // namespace systems::leal::campello_widgets
