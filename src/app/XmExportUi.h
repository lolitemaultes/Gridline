// Gridline - K-433 (GitHub #81): FastTracker II (.xm) export dialog and live compatibility
// check popover with jump-to-fix actions.
#pragma once
#include <string>
#include "../core/XmCompat.h"

namespace gl {
class App;
}

namespace gl::xmexportui {

// Cached real-time compatibility report (recomputed only when a.doc.revision() changes).
const xm::ValidationReport& cachedReport(const App& a);

// Opens the modal FastTracker II (.xm) export dialog.
void openExportDialog(App& a);
void closeExportDialog();
bool exportDialogOpen();

// Opens/closes the live .xm Compatibility Check popover window.
void openCompatCheck(App& a);
void closeCompatCheck();
bool compatCheckOpen();

// Executes a single Compatibility Check issue's Jump / Quick-Fix action.
void applyFix(App& a, const xm::Issue& iss);

// Per-frame dialog drawer (called from Dialogs.cpp::drawDialogs).
void draw(App& a);

// Dev helper: sets the default output path in the export dialog.
void devSetExportPath(const std::string& path);

}  // namespace gl::xmexportui
