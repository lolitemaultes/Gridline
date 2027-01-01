// Gridline - K-475 A7: the screen-reader bridge. Gridline's accessibility tree (core/A11y.h, flattened by
// core/A11yPlatform.h) handed to AccessKit, which speaks the platform's protocol: AT-SPI on Linux and the
// BSDs (A7a), UI Automation on Windows and NSAccessibility on macOS (A7c). The C interface is
// include/gl_a11y_bridge.h; its one caller is host/a11y in the Gridline app.
//
// Threads: every gl_a11y_bridge_* call comes from the interface thread. AccessKit calls the activation and
// deactivation handlers from its own thread; they only flip atomics that the interface thread reads.
// A7a sends the tree; the platform's action requests (A7b) are not taken yet.

#![allow(clippy::missing_safety_doc)]

use std::ffi::{c_char, c_void, CStr};
use std::sync::atomic::{AtomicBool, Ordering};
use std::collections::VecDeque;
use std::sync::{Arc, Mutex};

use accesskit::{Action, ActionData, ActionRequest, Live, Node, NodeId, Rect, Role, Toggled, TreeId, TreeInfo, TreeUpdate};

pub const ABI: u32 = 2;

/// The C node (gl_a11y_node in include/gl_a11y_bridge.h): the same layout.
#[repr(C)]
pub struct GlNode {
    pub id: u64,
    pub children: *const u64,
    pub child_count: u32,
    pub states: u16,
    pub role: u8,
    pub live: u8,
    pub changed: u8,
    pub has_range: u8,
    pub has_now: u8,
    pub actions: u8,
    pub name: *const c_char,
    pub value: *const c_char,
    pub description: *const c_char,
    pub shortcut: *const c_char,
    pub min: f64,
    pub max: f64,
    pub step: f64,
    pub now: f64,
    pub x0: f64,
    pub y0: f64,
    pub x1: f64,
    pub y1: f64,
}

/// gl::a11y::Role (core/A11y.h), in its order: host/a11y static_asserts the numbers.
pub mod role {
    pub const UNKNOWN: u8 = 0;
    pub const APP: u8 = 1;
    pub const WINDOW: u8 = 2;
    pub const PANE: u8 = 3;
    pub const MENU_BAR: u8 = 4;
    pub const MENU: u8 = 5;
    pub const MENU_ITEM: u8 = 6;
    pub const GROUP: u8 = 7;
    pub const BUTTON: u8 = 8;
    pub const TOGGLE: u8 = 9;
    pub const CHECKBOX: u8 = 10;
    pub const RADIO: u8 = 11;
    pub const COMBO_BOX: u8 = 12;
    pub const SLIDER: u8 = 13;
    pub const TEXT_FIELD: u8 = 14;
    pub const LIST: u8 = 15;
    pub const LIST_ITEM: u8 = 16;
    pub const TREE_ITEM: u8 = 17;
    pub const GRID: u8 = 18;
    pub const GRID_CELL: u8 = 19;
    pub const TAB: u8 = 20;
    pub const TAB_LIST: u8 = 21;
    pub const LABEL: u8 = 22;
    pub const PROGRESS: u8 = 23;
    pub const STATUS: u8 = 24;
    pub const IMAGE: u8 = 25;
}

/// gl::a11y::state bits (core/A11y.h).
pub mod state {
    pub const FOCUSED: u16 = 1 << 0;
    pub const PRESSED: u16 = 1 << 1;
    pub const CHECKED: u16 = 1 << 2;
    pub const SELECTED: u16 = 1 << 3;
    pub const DISABLED: u16 = 1 << 4;
    pub const EXPANDED: u16 = 1 << 5;
    pub const CHECKABLE: u16 = 1 << 6;
    pub const COLLAPSED: u16 = 1 << 7;
}

/// K-475 A7b: gl_a11y_node.actions bits (core/A11yPlatform.h, namespace action).
pub mod acts {
    pub const FOCUS: u8 = 1 << 0;
    pub const CLICK: u8 = 1 << 1;
    pub const STEP: u8 = 1 << 2;
    pub const SET_VALUE: u8 = 1 << 3;
    pub const SCROLL: u8 = 1 << 4;
}

/// A screen reader's request as the app takes it (gl_a11y_action).
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct GlAction {
    pub target: u64,
    pub value: f64,
    pub kind: u8,
}

pub const QUEUE_MAX: usize = 32;

/// The requests the platform's thread hands over, waiting for the interface thread (a lock held for a push or a pop
/// only; never on the audio thread).
#[derive(Default)]
pub struct Queue(pub Mutex<VecDeque<GlAction>>);

impl Queue {
    pub fn push(&self, r: &ActionRequest) {
        let (kind, value) = match (r.action, &r.data) {
            (Action::Focus, _) => (1, 0.0),
            (Action::Click, _) => (2, 0.0),
            (Action::Increment, _) => (3, 0.0),
            (Action::Decrement, _) => (4, 0.0),
            (Action::SetValue, Some(ActionData::NumericValue(v))) if v.is_finite() => (5, *v),
            (Action::SetValue, Some(ActionData::Value(t))) => match t.trim().parse::<f64>() {
                Ok(v) if v.is_finite() => (5, v),
                _ => return,
            },
            (Action::ScrollIntoView, _) => (6, 0.0),
            _ => return, // nothing else is offered (gl_a11y_node.actions)
        };
        if let Ok(mut q) = self.0.lock() {
            if q.len() >= QUEUE_MAX {
                q.pop_front(); // a reader that floods: the newest requests count
            }
            q.push_back(GlAction { target: r.target_node.0, value, kind });
        }
    }
    pub fn pop(&self) -> Option<GlAction> {
        self.0.lock().ok().and_then(|mut q| q.pop_front())
    }
}

/// The AccessKit role of a Gridline role. The root is the app's window; a checkable menu row is a check item.
pub fn map_role(r: u8, states: u16, is_root: bool) -> Role {
    if is_root {
        return Role::Window;
    }
    match r {
        role::APP | role::WINDOW | role::PANE => Role::Pane,
        role::MENU_BAR => Role::MenuBar,
        role::MENU => Role::Menu,
        role::MENU_ITEM if states & state::CHECKABLE != 0 => Role::MenuItemCheckBox,
        role::MENU_ITEM => Role::MenuItem,
        role::GROUP => Role::Group,
        role::BUTTON | role::TOGGLE => Role::Button, // a toggle: a button with a pressed state (toggled)
        role::CHECKBOX => Role::CheckBox,
        role::RADIO => Role::RadioButton,
        role::COMBO_BOX => Role::ComboBox,
        role::SLIDER => Role::Slider,
        role::TEXT_FIELD => Role::TextInput,
        role::LIST => Role::List,
        role::LIST_ITEM => Role::ListItem,
        role::TREE_ITEM => Role::TreeItem,
        role::GRID => Role::Grid,
        role::GRID_CELL => Role::GridCell,
        role::TAB => Role::Tab,
        role::TAB_LIST => Role::TabList,
        role::LABEL => Role::Label,
        role::PROGRESS => Role::ProgressIndicator,
        role::STATUS => Role::Status,
        role::IMAGE => Role::Image,
        _ => Role::GenericContainer, // Unknown (something is there; nothing describes it yet)
    }
}

/// The states AccessKit keeps on the node (focus is the tree's, not a node's).
pub fn apply_states(n: &mut Node, r: u8, states: u16) {
    if states & state::DISABLED != 0 {
        n.set_disabled();
    }
    match r {
        role::TOGGLE => n.set_toggled(Toggled::from(states & state::PRESSED != 0)),
        role::CHECKBOX => n.set_toggled(Toggled::from(states & state::CHECKED != 0)),
        role::RADIO => n.set_toggled(Toggled::from(states & (state::CHECKED | state::SELECTED) != 0)),
        role::MENU_ITEM if states & state::CHECKABLE != 0 => n.set_toggled(Toggled::from(states & state::CHECKED != 0)),
        _ => {}
    }
    if states & state::SELECTED != 0 && r != role::RADIO {
        n.set_selected(true);
    } else if matches!(r, role::TAB | role::LIST_ITEM | role::TREE_ITEM | role::GRID_CELL) {
        n.set_selected(false);
    }
    if states & state::EXPANDED != 0 {
        n.set_expanded(true);
    } else if states & state::COLLAPSED != 0 || r == role::COMBO_BOX {
        n.set_expanded(false);
    }
}

unsafe fn text(p: *const c_char) -> Option<String> {
    if p.is_null() {
        return None;
    }
    let s = CStr::from_ptr(p).to_string_lossy();
    if s.is_empty() {
        None
    } else {
        Some(s.into_owned())
    }
}

/// One AccessKit node from a C node.
pub unsafe fn build_node(g: &GlNode, is_root: bool) -> Node {
    let role = map_role(g.role, g.states, is_root);
    let mut n = Node::new(role);
    let value = text(g.value);
    if let Some(s) = text(g.name) {
        if role == Role::Label && value.is_none() {
            n.set_value(s); // AccessKit reads a label's text from its value (AT-SPI: its name)
        } else {
            n.set_label(s);
        }
    }
    if let Some(s) = value {
        n.set_value(s);
    }
    let desc = text(g.description);
    // K-475: AT-SPI (AccessKit's adapter) gives a slider's number only, never its text as shown ("80%", "-14.0 dB"):
    // there the shown value leads the description (Orca reads it after the number). UI Automation and
    // NSAccessibility read the value itself.
    #[cfg(any(target_os = "linux", target_os = "freebsd", target_os = "openbsd", target_os = "netbsd", target_os = "dragonfly"))]
    let desc = match (g.has_range != 0 || g.has_now != 0, text(g.value)) {
        (true, Some(v)) => Some(match desc {
            Some(d) => format!("{v}. {d}"),
            None => v,
        }),
        (_, _) => desc,
    };
    if let Some(s) = desc {
        n.set_description(s);
    }
    if let Some(s) = text(g.shortcut) {
        n.set_keyboard_shortcut(s);
    }
    if g.has_range != 0 && g.min.is_finite() && g.max.is_finite() {
        n.set_min_numeric_value(g.min);
        n.set_max_numeric_value(g.max);
        if g.step.is_finite() && g.step > 0.0 {
            n.set_numeric_value_step(g.step);
        }
    }
    if g.has_now != 0 && g.now.is_finite() {
        n.set_numeric_value(g.now);
    }
    apply_states(&mut n, g.role, g.states);
    match g.live {
        1 => n.set_live(Live::Polite),
        2 => n.set_live(Live::Assertive),
        _ => {}
    }
    if g.actions & acts::FOCUS != 0 {
        n.add_action(Action::Focus);
    }
    if g.actions & acts::CLICK != 0 {
        n.add_action(Action::Click);
    }
    if g.actions & acts::STEP != 0 {
        n.add_action(Action::Increment);
        n.add_action(Action::Decrement);
    }
    if g.actions & acts::SET_VALUE != 0 {
        n.add_action(Action::SetValue);
    }
    if g.actions & acts::SCROLL != 0 {
        n.add_action(Action::ScrollIntoView);
    }
    if g.x1 > g.x0 && g.y1 > g.y0 {
        n.set_bounds(Rect { x0: g.x0, y0: g.y0, x1: g.x1, y1: g.y1 });
    }
    if g.child_count > 0 && !g.children.is_null() {
        let kids = std::slice::from_raw_parts(g.children, g.child_count as usize);
        n.set_children(kids.iter().map(|&c| NodeId(c)).collect::<Vec<_>>());
    }
    n
}

/// The update for one frame: every node (`full`) or the changed ones; the tree's root and name on a full one.
pub unsafe fn build_update(nodes: &[GlNode], focus: u64, full: bool, version: &str) -> TreeUpdate {
    let root = nodes.first().map(|n| n.id).unwrap_or(1);
    let mut out = Vec::with_capacity(if full { nodes.len() } else { 16 });
    for (i, g) in nodes.iter().enumerate() {
        if full || g.changed != 0 {
            out.push((NodeId(g.id), build_node(g, i == 0)));
        }
    }
    let tree = if full {
        let mut t = TreeInfo::new(NodeId(root));
        t.toolkit_name = Some("Gridline".to_string());
        t.toolkit_version = Some(version.to_string());
        Some(t)
    } else {
        None
    };
    // a full update's focus must be one of its nodes (AccessKit stops otherwise, and with panic = abort the app with it)
    let focus = if focus == 0 || (full && !nodes.iter().any(|n| n.id == focus)) { root } else { focus };
    TreeUpdate { nodes: out, tree, tree_id: TreeId::ROOT, focus: NodeId(focus) }
}

struct Flags {
    active: AtomicBool,    // a client is listening
    need_full: AtomicBool, // it asked for the tree: the next update is sent whole
}

#[cfg(any(target_os = "linux", target_os = "freebsd", target_os = "openbsd", target_os = "netbsd", target_os = "dragonfly"))]
mod platform {
    use super::*;
    use accesskit::{ActionHandler, ActionRequest, ActivationHandler, DeactivationHandler};

    pub const NAME: &[u8] = b"accesskit_unix\0";

    struct Activate(Arc<Flags>);
    impl ActivationHandler for Activate {
        fn request_initial_tree(&mut self) -> Option<TreeUpdate> {
            // The tree is built on the interface thread: the next update carries all of it.
            self.0.need_full.store(true, Ordering::SeqCst);
            self.0.active.store(true, Ordering::SeqCst);
            None
        }
    }
    struct Deactivate(Arc<Flags>);
    impl DeactivationHandler for Deactivate {
        fn deactivate_accessibility(&mut self) {
            self.0.active.store(false, Ordering::SeqCst);
        }
    }
    // K-475 A7b: called on AccessKit's thread: the request waits for the interface thread (gl_a11y_bridge_next_action).
    struct Actions(Arc<Queue>);
    impl ActionHandler for Actions {
        fn do_action(&mut self, request: ActionRequest) {
            self.0.push(&request);
        }
    }

    pub struct Adapter(accesskit_unix::Adapter);
    impl Adapter {
        pub fn new(_window: *mut c_void, flags: &Arc<Flags>, queue: &Arc<Queue>) -> Option<Self> {
            Some(Adapter(accesskit_unix::Adapter::new(Activate(flags.clone()), Actions(queue.clone()), Deactivate(flags.clone()))))
        }
        pub fn update(&mut self, f: impl FnOnce() -> TreeUpdate) {
            self.0.update_if_active(f);
        }
        pub fn focus(&mut self, focused: bool) {
            self.0.update_window_focus_state(focused);
        }
        pub fn bounds(&mut self, outer: Rect, inner: Rect) {
            self.0.set_root_window_bounds(outer, inner);
        }
    }
}

// K-475 A7c: Windows (UI Automation) through a subclass of the app's window. Created while the window is still hidden
// (the adapter refuses a shown one; host/a11y starts the bridge before the window is first shown). AccessKit calls the
// activation handler on the window's thread when a client first asks; there is no deactivation on Windows.
#[cfg(target_os = "windows")]
mod platform {
    use super::*;
    use accesskit::{ActionHandler, ActivationHandler};

    pub const NAME: &[u8] = b"accesskit_windows\0";

    struct Activate(Arc<Flags>);
    impl ActivationHandler for Activate {
        fn request_initial_tree(&mut self) -> Option<TreeUpdate> {
            self.0.need_full.store(true, Ordering::SeqCst);
            self.0.active.store(true, Ordering::SeqCst);
            None
        }
    }
    struct Actions(Arc<Queue>);
    impl ActionHandler for Actions {
        fn do_action(&mut self, request: ActionRequest) {
            self.0.push(&request);
        }
    }

    pub struct Adapter(accesskit_windows::SubclassingAdapter);
    impl Adapter {
        pub fn new(window: *mut c_void, flags: &Arc<Flags>, queue: &Arc<Queue>) -> Option<Self> {
            if window.is_null() {
                return None;
            }
            let hwnd = accesskit_windows::HWND(window);
            Some(Adapter(accesskit_windows::SubclassingAdapter::new(hwnd, Activate(flags.clone()), Actions(queue.clone()))))
        }
        pub fn update(&mut self, f: impl FnOnce() -> TreeUpdate) {
            if let Some(events) = self.0.update_if_active(f) {
                events.raise();
            }
        }
        pub fn focus(&mut self, _focused: bool) {} // the subclass follows the window's own focus messages
        pub fn bounds(&mut self, _outer: Rect, _inner: Rect) {} // UI Automation asks the window itself
    }
}

// K-475 A7c: macOS (NSAccessibility) through a subclass of the window's content view (SDL's view). Created before the
// window is first shown, on the main thread; the action handler runs on the main thread. No deactivation on macOS.
#[cfg(target_os = "macos")]
mod platform {
    use super::*;
    use accesskit::{ActionHandler, ActivationHandler};

    pub const NAME: &[u8] = b"accesskit_macos\0";

    struct Activate(Arc<Flags>);
    impl ActivationHandler for Activate {
        fn request_initial_tree(&mut self) -> Option<TreeUpdate> {
            self.0.need_full.store(true, Ordering::SeqCst);
            self.0.active.store(true, Ordering::SeqCst);
            None
        }
    }
    struct Actions(Arc<Queue>);
    impl ActionHandler for Actions {
        fn do_action(&mut self, request: ActionRequest) {
            self.0.push(&request);
        }
    }

    pub struct Adapter(accesskit_macos::SubclassingAdapter);
    impl Adapter {
        /// `window`: the NSWindow (SDL_GetWindowWMInfo); its content view is subclassed.
        pub fn new(window: *mut c_void, flags: &Arc<Flags>, queue: &Arc<Queue>) -> Option<Self> {
            if window.is_null() {
                return None;
            }
            // SAFETY: host/a11y passes SDL's live NSWindow, on the main thread, before it is shown.
            Some(Adapter(unsafe { accesskit_macos::SubclassingAdapter::for_window(window, Activate(flags.clone()), Actions(queue.clone())) }))
        }
        pub fn update(&mut self, f: impl FnOnce() -> TreeUpdate) {
            if let Some(events) = self.0.update_if_active(f) {
                events.raise();
            }
        }
        pub fn focus(&mut self, focused: bool) {
            if let Some(events) = self.0.update_view_focus_state(focused) {
                events.raise();
            }
        }
        pub fn bounds(&mut self, _outer: Rect, _inner: Rect) {} // the view reports its own place
    }
}

#[cfg(not(any(target_os = "linux", target_os = "freebsd", target_os = "openbsd", target_os = "netbsd", target_os = "dragonfly",
              target_os = "windows", target_os = "macos")))]
mod platform {
    use super::*;
    pub const NAME: &[u8] = b"none\0";
    pub struct Adapter;
    impl Adapter {
        pub fn new(_window: *mut c_void, _flags: &Arc<Flags>, _queue: &Arc<Queue>) -> Option<Self> {
            None // no adapter for this system
        }
        pub fn update(&mut self, _f: impl FnOnce() -> TreeUpdate) {}
        pub fn focus(&mut self, _focused: bool) {}
        pub fn bounds(&mut self, _outer: Rect, _inner: Rect) {}
    }
}

pub struct Bridge {
    adapter: platform::Adapter,
    flags: Arc<Flags>,
    queue: Arc<Queue>,
    version: String,
    last_focus: u64,
}

#[no_mangle]
pub extern "C" fn gl_a11y_bridge_abi() -> u32 {
    ABI
}

#[no_mangle]
pub extern "C" fn gl_a11y_bridge_platform() -> *const c_char {
    platform::NAME.as_ptr() as *const c_char
}

#[no_mangle]
pub unsafe extern "C" fn gl_a11y_bridge_create(window: *mut c_void, app_version: *const c_char) -> *mut Bridge {
    let flags = Arc::new(Flags { active: AtomicBool::new(false), need_full: AtomicBool::new(false) });
    let queue = Arc::new(Queue::default());
    match platform::Adapter::new(window, &flags, &queue) {
        Some(adapter) => Box::into_raw(Box::new(Bridge {
            adapter,
            flags,
            queue,
            version: text(app_version).unwrap_or_default(),
            last_focus: 0,
        })),
        None => std::ptr::null_mut(),
    }
}

#[no_mangle]
pub unsafe extern "C" fn gl_a11y_bridge_destroy(b: *mut Bridge) {
    if !b.is_null() {
        drop(Box::from_raw(b));
    }
}

#[no_mangle]
pub unsafe extern "C" fn gl_a11y_bridge_active(b: *const Bridge) -> i32 {
    match b.as_ref() {
        Some(b) => b.flags.active.load(Ordering::SeqCst) as i32,
        None => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn gl_a11y_bridge_update(b: *mut Bridge, nodes: *const GlNode, count: usize, focus: u64) -> i32 {
    let Some(b) = b.as_mut() else { return 0 };
    if nodes.is_null() || count == 0 || !b.flags.active.load(Ordering::SeqCst) {
        return 0;
    }
    let nodes = std::slice::from_raw_parts(nodes, count);
    let full_wanted = b.flags.need_full.load(Ordering::SeqCst);
    if !full_wanted && focus == b.last_focus && !nodes.iter().any(|n| n.changed != 0) {
        return 1; // nothing new
    }
    let mut sent = 0;
    let flags = b.flags.clone();
    let version = b.version.clone();
    // AccessKit calls this only while a client is listening; whether it wants everything is decided here,
    // under its lock, so a client that starts listening between frames always gets the whole tree.
    b.adapter.update(|| {
        let full = flags.need_full.swap(false, Ordering::SeqCst);
        sent = if full { 2 } else { 1 };
        build_update(nodes, focus, full, &version)
    });
    if sent != 0 {
        b.last_focus = focus;
    }
    sent
}

#[no_mangle]
pub unsafe extern "C" fn gl_a11y_bridge_next_action(b: *mut Bridge, out: *mut GlAction) -> i32 {
    let (Some(b), Some(out)) = (b.as_mut(), out.as_mut()) else { return 0 };
    match b.queue.pop() {
        Some(a) => {
            *out = a;
            1
        }
        None => 0,
    }
}

#[no_mangle]
pub unsafe extern "C" fn gl_a11y_bridge_window_focus(b: *mut Bridge, focused: i32) {
    if let Some(b) = b.as_mut() {
        b.adapter.focus(focused != 0);
    }
}

#[no_mangle]
#[allow(clippy::too_many_arguments)]
pub unsafe extern "C" fn gl_a11y_bridge_window_bounds(b: *mut Bridge, ox: f64, oy: f64, ow: f64, oh: f64, ix: f64, iy: f64, iw: f64,
                                                      ih: f64) {
    if let Some(b) = b.as_mut() {
        b.adapter.bounds(Rect { x0: ox, y0: oy, x1: ox + ow, y1: oy + oh }, Rect { x0: ix, y0: iy, x1: ix + iw, y1: iy + ih });
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::ptr::null;

    fn node(id: u64, r: u8, states: u16) -> GlNode {
        GlNode {
            id,
            children: null(),
            child_count: 0,
            states,
            role: r,
            live: 0,
            changed: 0,
            has_range: 0,
            has_now: 0,
            actions: 0,
            name: null(),
            value: null(),
            description: null(),
            shortcut: null(),
            min: 0.0,
            max: 0.0,
            step: 0.0,
            now: 0.0,
            x0: 0.0,
            y0: 0.0,
            x1: 0.0,
            y1: 0.0,
        }
    }

    #[test]
    fn roles() {
        let want = [
            (role::UNKNOWN, Role::GenericContainer),
            (role::APP, Role::Pane),
            (role::WINDOW, Role::Pane),
            (role::PANE, Role::Pane),
            (role::MENU_BAR, Role::MenuBar),
            (role::MENU, Role::Menu),
            (role::MENU_ITEM, Role::MenuItem),
            (role::GROUP, Role::Group),
            (role::BUTTON, Role::Button),
            (role::TOGGLE, Role::Button),
            (role::CHECKBOX, Role::CheckBox),
            (role::RADIO, Role::RadioButton),
            (role::COMBO_BOX, Role::ComboBox),
            (role::SLIDER, Role::Slider),
            (role::TEXT_FIELD, Role::TextInput),
            (role::LIST, Role::List),
            (role::LIST_ITEM, Role::ListItem),
            (role::TREE_ITEM, Role::TreeItem),
            (role::GRID, Role::Grid),
            (role::GRID_CELL, Role::GridCell),
            (role::TAB, Role::Tab),
            (role::TAB_LIST, Role::TabList),
            (role::LABEL, Role::Label),
            (role::PROGRESS, Role::ProgressIndicator),
            (role::STATUS, Role::Status),
            (role::IMAGE, Role::Image),
            (200, Role::GenericContainer),
        ];
        for (r, k) in want {
            assert_eq!(map_role(r, 0, false), k, "role {r}");
        }
        assert_eq!(map_role(role::APP, 0, true), Role::Window, "the root is the window");
        assert_eq!(map_role(role::MENU_ITEM, state::CHECKABLE, false), Role::MenuItemCheckBox);
    }

    #[test]
    fn states() {
        let mut n = Node::new(Role::Button);
        apply_states(&mut n, role::TOGGLE, state::PRESSED);
        assert_eq!(n.toggled(), Some(Toggled::True), "a pressed toggle");
        let mut n = Node::new(Role::Button);
        apply_states(&mut n, role::TOGGLE, 0);
        assert_eq!(n.toggled(), Some(Toggled::False), "a toggle that is off still says so");
        let mut n = Node::new(Role::CheckBox);
        apply_states(&mut n, role::CHECKBOX, state::CHECKED | state::DISABLED);
        assert_eq!(n.toggled(), Some(Toggled::True));
        assert!(n.is_disabled());
        let mut n = Node::new(Role::RadioButton);
        apply_states(&mut n, role::RADIO, state::SELECTED);
        assert_eq!(n.toggled(), Some(Toggled::True), "a radio's selection is its checked state");
        let mut n = Node::new(Role::Tab);
        apply_states(&mut n, role::TAB, 0);
        assert_eq!(n.is_selected(), Some(false), "a tab not shown says so");
        let mut n = Node::new(Role::ComboBox);
        apply_states(&mut n, role::COMBO_BOX, 0);
        assert_eq!(n.is_expanded(), Some(false), "a closed combo is collapsed");
        let mut n = Node::new(Role::TreeItem);
        apply_states(&mut n, role::TREE_ITEM, state::EXPANDED | state::SELECTED);
        assert_eq!(n.is_expanded(), Some(true));
        assert_eq!(n.is_selected(), Some(true));
    }

    #[test]
    fn nodes_and_updates() {
        let name = c"Tempo";
        let value = c"120.000";
        let kids = [11u64, 12];
        let mut root = node(1, role::APP, 0);
        root.children = kids.as_ptr();
        root.child_count = 2;
        let mut a = node(11, role::SLIDER, 0);
        a.name = name.as_ptr();
        a.value = value.as_ptr();
        a.has_range = 1;
        a.min = 10.0;
        a.max = 522.0;
        a.step = 0.001;
        a.has_now = 1;
        a.now = 120.0;
        a.x0 = 1.0;
        a.y0 = 2.0;
        a.x1 = 30.0;
        a.y1 = 40.0;
        a.changed = 1;
        let mut s = node(12, role::LABEL, 0);
        s.live = 2;
        s.name = c"Could not open the file".as_ptr();
        let nodes = [root, a, s];
        unsafe {
            let full = build_update(&nodes, 11, true, "0.7.9");
            assert_eq!(full.nodes.len(), 3, "a full update sends every node");
            assert_eq!(full.tree.as_ref().map(|t| t.root), Some(NodeId(1)));
            assert_eq!(full.tree.as_ref().and_then(|t| t.toolkit_name.clone()).as_deref(), Some("Gridline"));
            assert_eq!(full.focus, NodeId(11));
            let (_, r) = &full.nodes[0];
            assert_eq!(r.role(), Role::Window);
            assert_eq!(r.children(), &[NodeId(11), NodeId(12)]);
            let (_, t) = &full.nodes[1];
            assert_eq!(t.label(), Some("Tempo"));
            assert_eq!(t.value(), Some("120.000"));
            assert_eq!(t.numeric_value(), Some(120.0));
            assert_eq!(t.min_numeric_value(), Some(10.0));
            assert_eq!(t.max_numeric_value(), Some(522.0));
            assert_eq!(t.numeric_value_step(), Some(0.001));
            assert_eq!(t.bounds(), Some(Rect { x0: 1.0, y0: 2.0, x1: 30.0, y1: 40.0 }));
            let (_, l) = &full.nodes[2];
            assert_eq!(l.live(), Some(Live::Assertive));
            let part = build_update(&nodes, 0, false, "0.7.9");
            assert_eq!(part.nodes.len(), 1, "a partial update sends the changed node");
            assert_eq!(part.nodes[0].0, NodeId(11));
            assert!(part.tree.is_none());
            assert_eq!(part.focus, NodeId(1), "no focus: the root");
        }
    }

    #[test]
    fn labels_say_their_text() {
        // AccessKit reads a label's text from its value (AT-SPI: the name): an announcement or a text label
        let mut g = node(5, role::LABEL, 0);
        g.name = c"Could not read the file".as_ptr();
        let n = unsafe { build_node(&g, false) };
        assert_eq!(n.value(), Some("Could not read the file"));
        let mut b = node(6, role::BUTTON, 0);
        b.name = c"Play / pause".as_ptr();
        let n = unsafe { build_node(&b, false) };
        assert_eq!(n.label(), Some("Play / pause"));
        assert_eq!(n.value(), None, "a button's name stays its label");
    }

    #[test]
    fn advertised_actions() {
        let mut g = node(7, role::SLIDER, 0);
        g.actions = acts::FOCUS | acts::STEP | acts::SET_VALUE | acts::SCROLL;
        let n = unsafe { build_node(&g, false) };
        for a in [Action::Focus, Action::Increment, Action::Decrement, Action::SetValue, Action::ScrollIntoView] {
            assert!(n.supports_action(a), "{a:?}");
        }
        assert!(!n.supports_action(Action::Click), "a knob is no button");
        let mut b = node(8, role::BUTTON, 0);
        b.actions = acts::FOCUS | acts::CLICK;
        let n = unsafe { build_node(&b, false) };
        assert!(n.supports_action(Action::Click) && n.supports_action(Action::Focus));
        assert!(!n.supports_action(Action::SetValue));
        let none = unsafe { build_node(&node(9, role::LABEL, 0), false) };
        assert!(!none.supports_action(Action::Focus) && !none.supports_action(Action::Click));
    }

    #[test]
    fn requests_queue() {
        let q = Queue::default();
        let req = |action, target, data| ActionRequest { action, target_tree: TreeId::ROOT, target_node: NodeId(target), data };
        q.push(&req(Action::Click, 11, None));
        q.push(&req(Action::SetValue, 12, Some(ActionData::NumericValue(1.0))));
        q.push(&req(Action::Increment, 13, None));
        q.push(&req(Action::Decrement, 13, None));
        q.push(&req(Action::Focus, 14, None));
        q.push(&req(Action::ScrollIntoView, 15, None));
        q.push(&req(Action::ShowContextMenu, 16, None)); // not taken: dropped
        q.push(&req(Action::SetValue, 17, Some(ActionData::Value("0.5".into())))); // a value as text: parsed
        let got: Vec<(u64, u8, f64)> = std::iter::from_fn(|| q.pop()).map(|a| (a.target, a.kind, a.value)).collect();
        assert_eq!(got, vec![(11, 2, 0.0), (12, 5, 1.0), (13, 3, 0.0), (13, 4, 0.0), (14, 1, 0.0), (15, 6, 0.0), (17, 5, 0.5)]);
        for i in 0..40 {
            q.push(&req(Action::Click, i, None));
        }
        let n = std::iter::from_fn(|| q.pop()).count();
        assert_eq!(n, QUEUE_MAX, "at most {QUEUE_MAX} wait");
    }

    #[test]
    fn focus_is_always_in_a_full_update() {
        // a focus that names no node of a full update would stop AccessKit (and, with panic = abort, the app): the root
        let kids = [11u64];
        let mut root = node(5000, role::APP, 0);
        root.children = kids.as_ptr();
        root.child_count = 1;
        let nodes = [root, node(11, role::BUTTON, 0)];
        let u = unsafe { build_update(&nodes, 1, true, "0.7.9") };
        assert_eq!(u.focus, NodeId(5000), "an unknown focus becomes the root");
        let u = unsafe { build_update(&nodes, 11, true, "0.7.9") };
        assert_eq!(u.focus, NodeId(11), "a known one stays");
    }

    #[test]
    #[cfg(any(target_os = "linux", target_os = "freebsd", target_os = "openbsd", target_os = "netbsd", target_os = "dragonfly"))]
    fn shown_value_is_the_description_on_linux() {
        // AT-SPI (AccessKit's adapter) reads a slider's number only: the value as shown goes in its description
        let mut g = node(7, role::SLIDER, 0);
        g.name = c"Volume".as_ptr();
        g.value = c"80%".as_ptr();
        g.has_range = 1;
        g.has_now = 1;
        g.now = 0.8;
        g.max = 1.25;
        let n = unsafe { build_node(&g, false) };
        assert_eq!(n.description(), Some("80%"));
        assert_eq!(n.numeric_value(), Some(0.8), "the number stays (steps and set value)");
        g.description = c"Master volume of the song".as_ptr();
        let n = unsafe { build_node(&g, false) };
        assert_eq!(n.description(), Some("80%. Master volume of the song"), "the value first, then the hint");
        let mut d = node(9, role::SLIDER, 0); // an unbounded drag: a number, no range
        d.value = c"+0.0 dB".as_ptr();
        d.has_now = 1;
        let n = unsafe { build_node(&d, false) };
        assert_eq!(n.description(), Some("+0.0 dB"), "an unbounded drag too");
        let mut b = node(8, role::BUTTON, 0);
        b.value = c"On".as_ptr();
        b.description = c"Metronome".as_ptr();
        let n = unsafe { build_node(&b, false) };
        assert_eq!(n.description(), Some("Metronome"), "only ranged controls");
    }

    #[test]
    fn abi() {
        assert_eq!(gl_a11y_bridge_abi(), 2);
        // the C layout (host/a11y static_asserts the same numbers on gl_a11y_node)
        assert_eq!(std::mem::size_of::<GlNode>(), 128);
        assert_eq!(std::mem::offset_of!(GlNode, child_count), 16);
        assert_eq!(std::mem::offset_of!(GlNode, states), 20);
        assert_eq!(std::mem::offset_of!(GlNode, role), 22);
        assert_eq!(std::mem::offset_of!(GlNode, has_now), 26);
        assert_eq!(std::mem::offset_of!(GlNode, actions), 27);
        assert_eq!(std::mem::offset_of!(GlNode, name), 32);
        assert_eq!(std::mem::offset_of!(GlNode, min), 64);
        assert_eq!(std::mem::offset_of!(GlNode, x0), 96);
        unsafe {
            assert_eq!(gl_a11y_bridge_active(std::ptr::null()), 0);
            assert_eq!(gl_a11y_bridge_update(std::ptr::null_mut(), std::ptr::null(), 0, 0), 0);
        }
    }
}
