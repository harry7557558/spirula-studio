#pragma once

// Editing a frame stencil's shapes by hand, with no ImGui: what a finished
// tool stroke becomes, how a selected shape is hit, moved and resized, a pen
// shape's points, and undo. SegmentPanel is the UI over it. A new shape kind
// goes here and in app/FrameMaskSvg.h: docs/notes/frame-stencil.md.

#include "app/FrameMask.h"
#include "app/gui/edit/SelectShape.h"

#include <utility>
#include <vector>

namespace gui {

// `s` was drawn on a canvas of cw x ch pixels that shows the whole frame, in
// the mask editor's shape grammar. False for a stroke too small to be a shape.
bool stencil_shape_from_stroke(const ShapeStroke& s, float cw, float ch, bool remove,
                               app::MaskShape& out);

// A pen path finished on that canvas: anchors of six floats in canvas pixels
// (core/CubicBezier.h). False for fewer than two, or one that encloses nothing.
bool stencil_shape_from_pen(const std::vector<float>& anchors, float cw, float ch,
                            bool remove, app::MaskShape& out);

// Draggable points in normalized coordinates: the first moves the shape, the
// rest resize it. Paths, strokes and pen shapes have only the first.
int stencil_handles(const app::MaskShape& s, float u[3], float v[3]);
bool stencil_contains(const app::MaskShape& s, float u, float v);
// The topmost shape containing (u, v), or -1.
int stencil_topmost(const std::vector<app::MaskShape>& shapes, float u, float v);
// Its extent in normalized coordinates, a brush stroke's width included.
void stencil_bounds(const app::MaskShape& s, float& u0, float& v0, float& u1, float& v1);
void stencil_move(app::MaskShape& s, float du, float dv);
void stencil_move_handle(app::MaskShape& s, int handle, float u, float v);
// `s` with the frame's (u0, v0)-(u1, v1) stretched over the unit square: what
// rasterize_frame_mask needs to draw that part of the frame alone.
app::MaskShape stencil_crop(const app::MaskShape& s, float u0, float v0, float u1, float v1);

// ---- a pen shape's own points; (u, v) normalized, radii in canvas pixels ----

enum class PenPart { None, In, Anchor, Out, Segment };
struct PenHit {
    PenPart part = PenPart::None;
    int index = -1;         // the anchor, or the segment that starts at it
    float t = 0.0f;         // along that segment
};
// Handles first (only with `handles`), then anchors, then segments: the
// nearest within `radius` of each, in that order.
PenHit pen_hit(const app::MaskShape& s, float u, float v, float cw, float ch, float radius,
               bool handles);
// An anchor drags its handles along. A handle of a smooth anchor swings the
// other to stay opposite, unless `split`, which leaves the anchor a cusp.
void pen_move_point(app::MaskShape& s, int anchor, PenPart part, float u, float v, float cw,
                    float ch, bool split);
bool pen_is_smooth(const app::MaskShape& s, int anchor, float cw, float ch);
// Returns the new anchor's index; the outline does not change.
int pen_insert(app::MaskShape& s, int segment, float t);
// Refused when it would leave fewer than two anchors.
bool pen_delete(app::MaskShape& s, int anchor);
void pen_make_corner(app::MaskShape& s, int anchor);

// Which items of a list are picked, by index, kept ascending. click() is a
// list row's grammar: plain picks one, Ctrl toggles, Shift extends a range
// from the last plain or Ctrl click.
class ListSelection {
public:
    bool has(int i) const;
    bool empty() const { return _items.empty(); }
    size_t size() const { return _items.size(); }
    int single() const { return _items.size() == 1 ? _items[0] : -1; }
    const std::vector<int>& items() const { return _items; }

    void clear();
    void set(int i);
    void add(int i);
    void toggle(int i);
    void all(int n);
    void invert(int n);
    void click(int i, bool shift, bool ctrl);
    // After the list shrank to `n`.
    void clamp(int n);
    // After item `i` was erased: the ones past it move down one.
    void erase(int i);

private:
    std::vector<int> _items;
    int _anchor = -1;
};

// Erases the picked shapes; the selection is left empty.
void stencil_erase(std::vector<app::MaskShape>& shapes, ListSelection& sel);

// Undo as whole snapshots: what the panel edits is small (a handful of
// shapes per camera, a few dozen clicks), so copies beat recorded edits.
template <class T>
class SnapshotHistory {
public:
    static constexpr size_t kMaxSteps = 64;
    // Call with the state as it was BEFORE the change.
    void push(T before) {
        _undo.push_back(std::move(before));
        if (_undo.size() > kMaxSteps) _undo.erase(_undo.begin());
        _redo.clear();
    }
    // The snapshot undo() or redo() would restore next; null when there is none.
    const T* peek(bool redo) const {
        const std::vector<T>& v = redo ? _redo : _undo;
        return v.empty() ? nullptr : &v.back();
    }
    // Trade `state` for the next snapshot; `state` goes to the other stack.
    bool undo(T& state) { return trade(_undo, _redo, state); }
    bool redo(T& state) { return trade(_redo, _undo, state); }
    bool can_undo() const { return !_undo.empty(); }
    bool can_redo() const { return !_redo.empty(); }
    void clear() {
        _undo.clear();
        _redo.clear();
    }

private:
    static bool trade(std::vector<T>& from, std::vector<T>& to, T& state) {
        if (from.empty()) return false;
        to.push_back(std::move(state));
        state = std::move(from.back());
        from.pop_back();
        return true;
    }
    std::vector<T> _undo, _redo;
};
using StencilHistory = SnapshotHistory<app::FrameStencil>;

}  // namespace gui
