#pragma once

// The interface's icons: stroked outlines on a 24-unit grid, drawn with
// ImDrawList so they need no font, no asset and no licence, and stay sharp at
// every interface size.

#include "imgui.h"

namespace gui {

enum class Icon {
    Home, Dataset, Train, Viewer, Mesh, Batch, Settings,
    Back, Forward, Up, Down, ChevronDown, ChevronRight, ChevronLeft, ChevronUp,
    Play, Pause, Stop, Record, Resume,
    Folder, File, Save, Download, Upload, Trash, Copy, Link,
    Plus, Minus, Close, Check, Search, Filter, Dots, Menu,
    Info, Warning, Error, Help, Clock,
    Camera, Screenshot, Film, Image, Grid, Reset, Eye, EyeOff, Target,
    Pencil, Mask, Region, Partition, Points, Layers, Ruler, Marker, Move, Rotate, Scale,
    Chip, Memory, Terminal, Globe, Undo, Redo, Lock, Unlock, Pin, Sparkle, Bell, SkipBack, SkipForward,
    Pointer, Ellipse, Lasso, Polygon, Brush, Machines, Monitor, Server,
    Count
};

// `icon` in the square of side `size` whose top-left corner is `p`.
void draw_icon(ImDrawList* dl, Icon icon, ImVec2 p, float size, ImU32 col);

// The stroke `draw_icon` uses at `size`, for lines drawn to sit beside one.
float icon_stroke(float size);

}  // namespace gui
