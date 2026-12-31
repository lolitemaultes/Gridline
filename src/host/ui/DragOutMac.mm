// Gridline - K-559: the source side of a file drag on macOS (app/DragOut.h).
//
// While the button is held, macOS sends every move to the window that was pressed, so a plugin's own interface never
// hears of a drag of Gridline's. Once the pointer is over a window or a view that is not Gridline's, a dragging session
// starts from the pressed window's view with the files (copy only); the system then shows it to whatever is below.
// Gridline's own drag stays held meanwhile (the session takes the button's release from SDL): back over Gridline's
// window it goes on as it was, with its release there. The session never lands in Gridline as an outside file
// (ExternalDropMac.mm asks xdrop::ownDrag).
#import <AppKit/AppKit.h>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "../../app/DragOut.h"
#include "../../core/ExternalDrop.h"

namespace {
bool gRunning = false;             // a session is under way
bool gEnded = false;               // ... and over since the last look
bool gTaken = false;               // ... its files taken
bool gHeld = false;                // ... with the button still down (Escape)
NSPoint gEndedAt = {0, 0};
bool (*gIsOurs)(void*) = nullptr;  // an NSWindow of Gridline's own
}  // namespace

@interface GridlineDragSource : NSObject <NSDraggingSource>
@end

@implementation GridlineDragSource
- (NSDragOperation)draggingSession:(NSDraggingSession*)session sourceOperationMaskForDraggingContext:(NSDraggingContext)context {
  (void)session, (void)context;
  return NSDragOperationCopy;  // never moved, linked or deleted, whoever takes it
}
- (BOOL)ignoreModifierKeysForDraggingSession:(NSDraggingSession*)session {
  (void)session;
  return YES;  // (Command would ask for a move)
}
- (void)draggingSession:(NSDraggingSession*)session endedAtPoint:(NSPoint)point operation:(NSDragOperation)operation {
  (void)session;
  gRunning = false, gEnded = true, gEndedAt = point;
  gTaken = operation != NSDragOperationNone;
  gHeld = ([NSEvent pressedMouseButtons] & 1) != 0;
  gl::xdrop::setOwnDrag(false);
}
@end

namespace gl::dragout {
namespace {

// What the pointer is over: a view of Gridline's own (its window's content view), a plugin's (a view inside it), or a
// window of another program.
Source::Over under(NSPoint at) {
  const NSInteger n = [NSWindow windowNumberAtPoint:at belowWindowWithWindowNumber:0];
  if (n <= 0) return Source::Over::Nothing;
  NSWindow* w = [NSApp windowWithWindowNumber:n];
  if (!w || !gIsOurs || !gIsOurs(static_cast<void*>(w))) return Source::Over::Target;
  NSView* content = w.contentView;
  NSView* hit = [content hitTest:[content.superview convertPoint:[w convertPointFromScreen:at] fromView:nil]];
  // (SDL draws in its content view; a plugin's interface is a view of its own inside it)
  return !hit || hit == content ? Source::Over::Gridline : Source::Over::Target;
}

class MacSource : public Source {
 public:
  ~MacSource() override { [source_ release]; }

  Over hover(const std::vector<std::string>& files, bool& buttonDown, Write write) override {
    escaped_ = false;
    if (gEnded) {  // let go (or Escape): over Gridline it is a release of Gridline's own drag
      gEnded = false;
      buttonDown = false;
      escaped_ = gHeld && !gTaken;
      return gTaken ? Over::Target : under(gEndedAt);
    }
    if (!gRunning) gTaken = false;
    buttonDown = gRunning || ([NSEvent pressedMouseButtons] & 1) != 0;
    const Over o = under([NSEvent mouseLocation]);
    if (o != Over::Target && !gRunning) ready_ = nullptr;
    if (o == Over::Target && !gRunning && buttonDown) {
      if (write && !ready_) ready_ = write();  // (macOS hands the files over with the drag: they are written before it starts)
      if (!ready_ || *ready_ > 0) start(files);
    }
    return o;
  }
  bool accepted() const override { return gRunning || gTaken; }  // (the system's pointer says what the target answers)
  void drop() override {}                               // the session has dropped it
  void cancel() override {}                             // Escape ends the session itself
  bool escaped() const override { return escaped_; }
  bool ownsPointer() const override { return gRunning; }
  bool tookPointer() override { return std::exchange(took_, false); }
  bool held() const override { return gRunning || ([NSEvent pressedMouseButtons] & 1) != 0; }
  void letGo() override {
    @autoreleasepool {
      NSWindow* w = [NSApp windowWithWindowNumber:pressed_];
      if (!w) return;
      NSEvent* e = [NSEvent mouseEventWithType:NSEventTypeLeftMouseUp
                                      location:[w convertPointFromScreen:[NSEvent mouseLocation]]
                                 modifierFlags:0
                                     timestamp:[NSProcessInfo processInfo].systemUptime
                                  windowNumber:pressed_
                                       context:nil
                                   eventNumber:0
                                    clickCount:1
                                      pressure:0];
      [NSApp postEvent:e atStart:NO];
    }
  }

 private:
  void start(const std::vector<std::string>& files) {
    @autoreleasepool {
      NSWindow* w = [NSApp mainWindow] ? [NSApp mainWindow] : [NSApp keyWindow];
      NSEvent* now = [NSApp currentEvent];
      if (now.window && gIsOurs && gIsOurs(static_cast<void*>(now.window))) w = now.window;  // the pressed one
      NSView* view = w.contentView;
      if (!view) return;
      const NSPoint p = [w convertPointFromScreen:[NSEvent mouseLocation]];
      NSEvent* e = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDragged
                                      location:p
                                 modifierFlags:0
                                     timestamp:[NSProcessInfo processInfo].systemUptime
                                  windowNumber:w.windowNumber
                                       context:nil
                                   eventNumber:0
                                    clickCount:1
                                      pressure:1];
      NSMutableArray<NSDraggingItem*>* items = [NSMutableArray array];
      const NSPoint v = [view convertPoint:p fromView:nil];
      for (const std::string& f : files) {
        NSString* path = [NSString stringWithUTF8String:f.c_str()];
        if (!path) continue;
        NSURL* url = [NSURL fileURLWithPath:path];
        NSDraggingItem* it = [[[NSDraggingItem alloc] initWithPasteboardWriter:url] autorelease];
        NSImage* icon = [[NSWorkspace sharedWorkspace] iconForFile:path];
        const CGFloat k = 6 * static_cast<CGFloat>(items.count);
        [it setDraggingFrame:NSMakeRect(v.x - 16 + k, v.y - 16 + k, 32, 32) contents:icon];
        [items addObject:it];
      }
      if (!items.count) return;
      if (!source_) source_ = [[GridlineDragSource alloc] init];
      gl::xdrop::setOwnDrag(true);
      NSDraggingSession* s = [view beginDraggingSessionWithItems:items event:e source:source_];
      gRunning = took_ = s != nil;
      pressed_ = w.windowNumber;
      if (!s) gl::xdrop::setOwnDrag(false);
      s.animatesToStartingPositionsOnCancelOrFail = NO;
    }
  }
  GridlineDragSource* source_ = nil;
  Ready ready_;
  bool escaped_ = false, took_ = false;
  NSInteger pressed_ = 0;  // the window the drag began in
};

}  // namespace

std::unique_ptr<Source> makeMacSource(bool (*isOurs)(void*)) {
  gIsOurs = isOurs;
  return std::make_unique<MacSource>();
}

}  // namespace gl::dragout
