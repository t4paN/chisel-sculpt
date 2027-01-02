# Chisel Weasel Manual

The complete guide to Chisel Weasel: every mode, brush, key, and file format, plus how the
web and native builds differ. If you just want the pitch and the quickstart, read the
[README](README.md) instead.

Chisel Weasel is deliberately spartan. There are no nested menus, no settings screens, no
modal panels between you and the mesh. Everything is a keystroke or a hold-and-drag,
and everything runs on the GPU — brushes, normals, selection, masking, remeshing, and
merging execute as compute shaders, so the app stays fast at high polygon counts. The
design goal is simple: don't make the artist wait, and don't make them dig.

---

## Getting started

**In the browser** — play the live build on [itch.io](https://tpn.itch.io/chisel-weasel).
No install. You need a WebGPU-capable browser: recent Chrome or Edge (113+) works out
of the box; Firefox and Safari currently need their WebGPU flag enabled.

**Native (Linux, Windows)** — grab the AppImage / zip from the releases page, or build
from source (see the README). The native build sculpts identically and reads and
writes the same files.

You start with a sphere, in Edit mode, with the Draw brush active. Left-drag on the
mesh to sculpt; left-drag off the mesh to orbit. That's 90% of the app right there.

## The interface

- **Top toolbar** — Subdiv −/+, Undo, Redo, Export, Save, **+** (incremental save), Load, Merge.
- **Mode row** — Edit, Insert, Select, Paint, plus the `[ ]` paint-visibility toggle.
- **Brush column** (Edit mode) — Draw, Clay, Inflate, Crease, Pinch, Move, Limb, Pose, Stipple, Clip, Smooth, Mask.
- **HUD panel** (bottom left) — active brush and its size / strength / hardness /
  spacing, triangle and vertex counts, subdivision level, mirror axis, normals mode,
  autosmooth state.
- **Notifications** appear briefly at the top of the canvas (selection counts, load
  results, merge status, warnings).
- **(i) shortcut card** — top right, beside the burger menu: every key on one screen.
  Click anywhere outside it to dismiss.
- **Key bindings** — burger menu → **Key bindings…** opens a window listing every
  shortcut. Click a key and press the new one (hold Ctrl/Shift/Alt with it for a
  combo). If another action already uses that key you get a warning; **Continue** swaps
  the two. **X** clears a binding, which then shows as `???`. **Save** keeps your
  changes, and they are remembered next time. **Exit** (or Esc) closes the window and
  throws the changes away. The shortcut card and every tooltip follow your bindings.
  Dialog answers (Y/N, Esc, the merge dialog's keys) and the Shift/Ctrl gestures are
  fixed. **Reset settings to defaults** in the same menu also restores the factory keys.
  The key tables in this manual list the **default** keys.

## Modes

| Key | Mode | What it's for |
|---|---|---|
| 1 | **Edit** | Sculpting the active mesh with brushes |
| 2 | **Object** | Picking, moving, turning, deleting whole objects, and placing new spheres, boxes and cylinders |
| 3 | **Paint** | Vertex-colour painting |
| 4 | **Retopo** | Drawing a clean low-poly over the sculpt (see [Retopology](#retopology-retopo-mode-4)) |
| 5 | **UV** | Unwrapping the low-poly and baking the sculpt into texture maps (see [UV mode](#uv-mode-5-unwrap-and-bake)) |

## Sculpting (Edit mode)

Left-drag on the mesh strokes with the active brush. Left-drag off the mesh orbits
the camera, so you never have to switch tools just to look around.

### The brushes

| Key | Brush | Behaviour |
|---|---|---|
| D | **Draw** | The bread-and-butter brush: pushes the surface out along its normal. |
| T | **Clay** | Builds volume in flat layers: levels the surface up to a plane just above it, filling hollows instead of amplifying what's already there. Ctrl shaves layers back off. |
| I | **Inflate** | Swells vertices along their own local normals — great for fattening limbs and rounding forms. |
| C | **Crease** | Pinches while cutting in: sharp valleys and fold lines. |
| V | **Pinch** | Pulls vertices toward the stroke centre — tightens edges and detail. |
| G | **Move** | Grab-and-drag: picks up the surface under the cursor and moves it with you. |
| H | **Limb** | Snakehook: pulls a tube out of the surface, redistributing and densifying geometry at the tip. Grow arms, tails, horns from nothing. |
| K | **Pose** | Bend a limb at a joint: draw along it, drag the far end. See Posing below. |
| R | **Stipple** | Fine detail stamps with the current alpha: pores, speckle, scratches. Lands the moment you press, every stamp with a random turn, size and depth. Ctrl stamps inward. See Stipple below. |
| L | **Clip** | Drag a curve (or, with Alt, a straight line): the shaded side is pushed onto it, through the whole model. See Clipping below. |
| Shift | **Smooth** | Hold Shift with any brush to smooth instead. In Paint mode it blends colours instead of geometry. |
| M | **Mask** | Paints a protection mask (see Masking below). |

### Stipple

Stipple (R) is for the small stuff. Every dab is a stamp of the current alpha (Q / E
step through them), and it lands the moment you press: tap for one, drag for a trail
spaced by Spacing.

Right-click on the canvas, or use the tool options beside the brush panel:

- **Spin**, **Size**, **Depth** — how far each stamp's rotation, size and strength
  wander. Spin needs an alpha: the Round dot looks the same at any angle.
- **Scatter** — one dab becomes **Copies** smaller stamps (**Dot size** of the brush)
  spread over the brush ring, kept from piling on each other. With the plain Round dot
  and Ctrl held, one tap is a patch of pores; no many-dot alpha needed.

Strength is per stamp: Spacing and hand speed don't change how deep a stamp goes.

### Posing

The Pose brush (K) bends a limb at one joint, no rig to build.

- **Draw along the limb, from the joint to the tip** (shoulder to hand, elbow to
  wrist). The line leaves two handles in the middle of the limb: the **anchor**
  (ring) where you started, the **lever** (dot) where you let go. The faint circle
  round the anchor is the limb's thickness there.
- **The colours show what will move**, before you pull: **red** rides the lever all the
  way, through orange and yellow to **blue**, which barely moves. Plain skin stays put.
  Hold Shift to see the model without them.
- **Size** is the grip, for a part the hinge can't separate by itself: an ear on a
  head, a fin, an arm held against the body. It is how far over the skin from your line
  the hold reaches, so if the colours miss part of the limb, turn Size up; if they spill
  onto the body, turn it down. A limb that stands clear comes along whole at any Size.
- **Strength** is the falloff inside that grip: high stays red most of the way out, low
  starts fading right from the line. Like Size, it only matters where the limb doesn't
  stand clear.
- **Show weights** (in Spacing's place, same key) fades the colours, down to none.
- **Drag the lever**: everything past the anchor swings round it, like a hinge, and
  keeps its length. The bend follows the joint even when the limb is already bent.
- **Hardness** sets how soft the bend is: high is a crisp hinge at the anchor, half
  spreads it over about a limb-thickness each side, and toward 0 it stretches all the way
  out to the lever, so a long leg or a tail curves instead of folding.
- **Drag the anchor**: moves it alone, the mesh stays put.
- **Draw a new line** to pose another joint; it replaces the old handles.
- **Mirror**: the other side bends to match (its handles show faintly).
- **Shift** still smooths, handy for tidying a crease after a bend.
  **Delete** clears the handles (never the mesh); so does **right-click**
  anywhere, then Delete.

The handles show only while Pose is in hand, and aren't saved with the project.
Ctrl+Z on a bend puts the lever back too.

### Clipping

The Clip brush (L) cuts a model along a curve you drag, for hard edges and
quick blockouts.

- **Drag a curve** anywhere, on or off the model. Its ends run on to the window's
  edges, and the shaded side is what gets cut: everything there is pushed onto the
  curve, straight into the screen, through the whole model, back side included.
  Bends and S-shapes are fine; a curve that crosses itself isn't.
- **Hold Alt** while you drag for a straight line from where you started, for a
  flat cut.
- **Which side**: the side to your right as you drag. **Hold Ctrl** to cut the
  other side instead (the shading swaps as you press it).
- **Masked** parts stay where they are; a half mask moves them half way.
- **Mirror**: the other side is cut to match.
- It only moves vertices, so the cut is only as crisp as the mesh is dense. Clip at a
  high subdivision level for a clean edge.
- With Clip in hand a left drag always draws the line; orbit with Alt+drag or the
  other buttons.

### Clay's own controls

**melt** lives in **burger menu → Brush properties...**, under Clay: how hard clay
cuts raised areas back down to its plane. 0 (default) rides over them untouched, so a
stroke crosses earlier work smoothly; 1 flattens everything to the stroke plane.

Clay's **hardness** is its stamp's edge feather rather than a radial falloff: high is a
crisp chisel rim, low melts the rim toward the centre.

### Stroke modifiers

| Key | Effect |
|---|---|
| Ctrl + LMB | Subtract — the brush pushes in instead of out |
| Shift + LMB | Smooth (any brush) |
| Double-tap Ctrl | Lock subtract mode (tap again to unlock) |
| Double-tap Shift | Lock smooth mode (tap again to unlock) |
| Q / E | Previous / next alpha (Draw, Mask, Paint); nothing on other brushes |
| X | Paint mode: swap the brush colour and the second colour |
| B | Toggle autosmooth (a gentle smoothing pass folded into every stroke). Sculpt mode only; in Paint mode B is the fill bucket |

### Brush tuning — hold a key and drag left/right

No sliders to find, no panels to open: hold the key, drag, watch the cursor ring.

| Hold + drag | Adjusts |
|---|---|
| S | Brush size |
| W | Brush strength |
| A | Brush hardness (falloff) |
| O | Brush spacing (dab distance along the stroke); Pose: Show weights |

On the web build these drags use pointer lock — your browser will show its standard
"cursor hidden" notice; that's expected.

**`[` and `]`** step the brush size down and up, holding to repeat. The step is
proportional, so it feels the same at 8 px as at 400. Handy when dragging isn't —
on a trackpad, or when you just want to nudge a size you already like.

Strength, hardness and spacing are remembered per brush and per input profile. Size
is one number shared by every brush — unless you turn on **Individual brush sizes**
in the burger menu, which gives each brush its own (handy when Move and Smooth want
to be large while Paint and Crease stay small).

Brush size is deliberately **not** remembered between sessions, on or off: the right
size depends on the model in front of you, not on what you were doing last week. The
toggle itself is remembered; the sizes it stashes last for the session.

### Pen pressure

Plug in a tablet and pressure drives both strength and size automatically — no
switch to flip, it's on whenever a tablet is present. Sources: XInput2 on Linux
(same as other Linux drawing apps), WinTab on Windows, the Pointer Events pressure channel in the
browser. How hard a full-pressure press actually hits is the **max effect** slider
in the burger menu. Mouse and pen share one brush feel: the pen gets its strength from
pressure, a mouse dab hits at 0.6 of the max effect. Switching between them is silent.
Chisel Weasel is designed to work fine with a mouse — a tablet is nice, never necessary.

### Relative pen

Burger menu > **Relative pen** (off by default) makes the pen move Chisel Weasel's cursor the way
a mouse does: lift it, put it down elsewhere, and the cursor carries on from where it
was. **pen sensitivity** (0.25x to 4x) sets how fast the pen moves the cursor. The real
pointer stays under the tip, so clicks only reach Chisel Weasel while the tip is over its
window: play fullscreen, or map the tablet to the window.

Keep the tablet driver in its normal pen (absolute) mode, so pressure still arrives.
Never both: the driver's relative (mouse) mode and Chisel Weasel's Relative pen fight each other.

Where it works:

- **Browser, Windows:** Chrome, Edge and Firefox, with Windows Ink on or off. In Chrome
  and Edge with Ink off, burger menu > **Pen pressure without Windows Ink** connects the
  tablet for pressure and the lower side button's pan. Firefox needs Ink on for both, and
  the button set to "Erase" in the driver.
- **Browser, Linux:** Firefox; Chrome and Chromium in X11 mode (`--ozone-platform=x11`).
  Under plain Wayland they show the pen's own arrow as a second cursor.
- **Windows app:** driver in pen mode, Windows Ink on or off. A pen in the driver's mouse
  mode works as before, with Relative pen off.
- **Linux app on Wayland** (the AppImage included): works through the compositor's tablet
  protocol. **Pen lift height** lets go of the cursor above a set height, for pens that
  report it.
- **Linux app on X11:** the checkbox is greyed out. Set the tablet driver to its relative
  mode instead; it does the same job, with pressure.

The AppImage runs on Wayland where the desktop does and on X11 elsewhere. Start it with
`--x11` to run on X11 in a Wayland session, if the window or the pen misbehaves.

## Symmetry

The top bar's **Mirror** button toggles X-axis mirror (no shortcut). Strokes, masks, and paint apply symmetrically in real
time. The HUD shows which mirror mode is live. Meshes inserted while mirroring is on can
be committed as a symmetric pair (see Object mode). Voxel merge can produce a
mirror-symmetric result that stays cleanly editable under mirror afterwards.

By default the mirror is **World Space**: the dab is reflected in the centre plane and
applied again to whatever is there. It asks nothing of the mesh, so it works on imported
models, on remeshed and merged ones, and on anything whose two halves are built
differently. The HUD reads `Mirror: World Space`.

The menu's **Mirror** button switches that for **Topological**, which additionally pairs
vertices across the plane and forces them to match, so the two sides can never drift
apart. It needs a mesh that really is built symmetrically; on one that isn't, Chisel Weasel says
so and falls back to the World Space mirror for that stroke. The HUD reads
`Mirror: Topological` when it is on. The button takes effect immediately — the next dab
already uses the new mode — so you can flip between the two mid-sculpt to compare.

**Mirror and quad dyntopo** (the experimental quads, see Dynamic topology). It re-lays the
quads a stroke stretched, and under mirror it lays a stretched patch once and copies it across, so both halves get the same quads. It
can only do that where the two halves still line up; where they don't (a patch on the
centre line, or one whose other half came out a little different), each side is laid on
its own. Over many strokes the two halves' quads drift apart. The shape stays mirrored,
but on a lighter model (around 50k polygons) the different quads can show as a slightly
different surface finish on each side. Start symmetric: remesh with **M** (mirror-remesh)
before turning dyntopo on, and again whenever the two sides start to differ.

## Dynamic topology

The **Dynamic topology** button in the top bar (also in the menu) remeshes what each stroke
stretched or squeezed, as soon as you lift the pen: pull out a horn and it gets the triangles
it needs, while the rest of the mesh stays as it is. Hover the button to pick the detail (Low,
Mid, High); Mid keeps the size the triangles had there. Ctrl+Z takes back the stroke and its
new triangles together. It is off at every launch.

- It works on one level: on a mesh with subdivision levels it asks to collapse them first. A
  mesh with a UV unwrap is left alone.
- Paint layers come along: new triangles take their paint from the ones around them, on every
  layer. (Not with **Quads on quad meshes**, which leaves a painted quad mesh alone.)
- A quad mesh turns into triangles where you sculpt. Remesh to quads when the form is there.
- A spot that is already very dense stays dense, and grows as you pull it. To thin it out, mask
  everything else and press **/**: it comes back at the mesh's typical size.
- **Quads on quad meshes** in the menu keeps a quad mesh in quads instead. It is
  **experimental**: big pulls can take seconds, come out rough, or be left stretched.

## Subdivision levels (multires)

Chisel Weasel keeps a displacement stack: a base cage plus per-level detail layers.

| Key | Action |
|---|---|
| Ctrl + D | Subdivision level up (adds detail resolution) |
| Shift + D | Subdivision level down (edit broad forms; detail is preserved) |
| P | Project displacement (bake current-level changes down the stack) |

Step down to move big shapes, step back up and your fine detail rides along on the
adjusted forms. Each object in the scene has its own independent level and stack.

**Graphics memory** (burger menu: 2 to 16 GB, default 4) tells Chisel Weasel how much memory your
graphics card has, since no graphics API reports it. It decides how many triangles a level
can hold before the skull prompt warns you, and how big a level is still rebuilt on the
card when you step back up (past that the CPU does it, slower). Set it to your card's real
size to get the most out of it.

## Remeshing

**/** remeshes the active mesh, at once. It looks at what the mesh is made of and gives the
same back: a triangle mesh gets fresh even triangles, a quad mesh fresh quads (Quad Patch
Layout). The density stays what it was, the shape and vertex paint are carried across, and
**Ctrl+Z** reverts it. Use it when sculpting has stretched the mesh thin: the Limb brush and
heavy Move strokes are the usual suspects. **remesh detail** in the settings menu asks for
more or fewer.

- **With a mask**, only the unmasked part is remeshed, and it comes back as what it was:
  mostly quads gives quads, mostly triangles gives triangles, whatever the rest of the mesh
  is. The masked side keeps its shape and its own quads or triangles; the first three rows
  past the mask edge slide along the surface so the two sides meet evenly (**Masked remesh
  blends the seam** in the settings menu; off, the masked side doesn't move at all). Only tiny
  leftovers, a speck or a sliver missed between two strokes, are remeshed along with what's
  round them; the message says how many. A triangle part more than twice as dense as the mesh
  typically is comes back at the typical size; paint it red in Paint > Density first to keep
  it finer.
- **Whole mesh**: this is the SDF remesh (**J**) with nothing to set, on the active mesh
  alone, so parts that pass through each other fuse. An open or paper-thin triangle mesh, or
  one with density paint, is remeshed on its own surface instead: openings stay open and the
  density paint is followed. An open quad mesh has to be closed first, and it asks.
- **Mirror X**: with Mirror on and two matching sides, the result is symmetric. If the sides
  differ, both are kept as they are. To copy +X over -X on purpose, use **J** and pick
  Mirror merge.

It asks first only when Undo couldn't bring everything back, or when it would cost density or
a long wait: from a lower subdivision level, on a mesh with a UV unwrap, on very dense meshes,
or on big scenes in the browser. Remeshing drops the subdivision levels.

## Multiple objects

### The Meshes panel

Sculpt and Object modes list every mesh in the scene: an eye, a name and a trash can per
row. Click a row to make that mesh the active one (a dot in the interface colour replaces its
eye), Ctrl+click to add it to the selection or take it out, Shift+click to select every mesh
from the active one to that row, double-click to rename it. **Ctrl+A** with the pointer over
the panel selects every mesh, or only the active one if all were selected (in Object mode,
none). The trash takes two clicks. A hidden mesh isn't drawn and
can't be picked. **Ctrl+Z** brings back a deleted mesh, with its sculpt, retopo and
history, from any mode.

Right-click a row for **Copy**, **Paste**, **Duplicate** and **Linked copy**. A linked copy
shares the original's mesh instead of holding its own, so bolts, scales or spikes can go in by
the hundred; the row says *linked*. It picks, moves, scales, turns, merges and exports like any
mesh. Work on one in Sculpt, Paint, Retopo or UV and it becomes a mesh of its own, where it
stands, and the rest stay as they are. Later changes to the original don't reach its copies.

Parts placed with Insert fold under the mesh they sit on: click **+ 12 parts** on its row to list
them. The ones selected or being worked on always show.

Each mesh keeps its **own retopo** (and UV layout and bake): retopo and UV mode work on
the active mesh's. Moving, scaling or spinning a mesh in Object mode carries its retopo
along; a voxel merge joins the merged meshes' retopos into the result.

### Object mode (2)

Object mode's dock holds five tools; 2 lands you on Select.

| Key | Tool | What it does |
|---|---|---|
| A | **Select** | Pick, move, turn (the table below); **Ctrl+A** selects every mesh |
| W | **Move** | A gizmo on the selection: drag an arm (the one with the cone) to move along that axis only, the right-angle corner between two arms to move across those two, the centre ring to move freely in the view |
| I | **Insert** | Place a sphere, box or cylinder; the shape is on the tab beside the button |
| S | **Scale** | A gizmo on the selection: drag an arm to scale along that axis only, the right-angle corner between two arms to scale those two, the centre ring to scale all three |
| R | **Rotate** | Three rings on the selection, one per axis: grab one (it lights up) and drag any way to turn about that axis; hold **Shift** to turn in 5° steps, with the running total shown |

**Placing parts.** Click the tab beside Insert to pick a part (or press **Q / E** with Insert
on to step through them): shapes, hard parts, cutters in red, creature parts, then your own kits. A see-through ghost stands on the model under the pointer, square to
the surface; off the model it floats level with the view's centre.

| Input | Does |
|---|---|
| Click | Places one the size and turn of the last |
| Drag | Away from the spot sizes it, round the spot turns it |
| Shift while dragging | Turns in 5° steps |
| Wheel while held | Pushes it into the surface or pulls it out; the next ones keep that depth |
| Ctrl | Places it as **Cut**; a cutter from the kit cuts already, and Ctrl makes it add |
| Esc | Drops the part in hand, then puts Insert away |
| Ctrl + Z | Takes back the last one placed |

With **Mirror** on a part goes in with its twin, and the two move, scale and turn together; close
to the middle it snaps onto the mirror plane as one. Work on either in Sculpt or Paint and they
become one mesh in two halves. Every part is a linked copy of its shape (see the Meshes dock)
until then, and the mesh you were working on stays the active one.

**Cut parts** show as red ghosts. **J** carves every visible one that reaches the selected meshes
out of them, whether or not it's selected, then hides it; show it again to reuse it. **Cut** in a
mesh's right-click menu (Meshes dock) switches any mesh between the two.

**Kits.** **Add to kit** in a mesh's right-click menu (Meshes dock) keeps it in *My parts*, levels
and paint along, for any project. Every `.chisel` file in the `kits` folder beside
`settings.cfg` is a kit as well, each mesh in it a part under its name; open one like any project
to edit it. A part stands on its own origin when that's at its foot, else on the middle of its
underside. **Swap for ...** in the same menu puts the part picked in Insert where a linked copy
stands, or where every selected one does. Textured meshes can't be parts yet.

**Adding a mesh from a file.** The **+** at the end of the shapes opens a mesh (OBJ, PLY,
STL, GLB) and always adds it to the scene, at its own scale.

**Move, Scale and Rotate** work on world axes, about the selection's centre (with Mirror on,
Scale works about the mirror plane so a symmetric pair stays one). A press off the gizmo picks
and moves as Select does.

**Select.** Thin grey lines run from the world origin along the positive X, Y and Z axes (tinted red, green, blue). Mirror's plane runs through
it, so slide a model onto it to make it mirror-ready.

| Input | Action |
|---|---|
| LMB | Select an object (any object, not just the active one) |
| Ctrl + LMB | Add / remove from the selection — including the active mesh; peeling out the last one deselects the whole scene |
| Ctrl + A | Select every mesh in the scene |
| LMB + drag | Move the selected object in the view plane |
| RMB + drag | Scale the selected object (Ctrl+RMB stays camera zoom) |
| Q / E | Spin the selection anticlockwise / clockwise **about the view axis** — hold to turn continuously (90°/sec, no acceleration). Face the model from any angle and the turn always reads the way it looks on screen. Every selected piece turns about **its own centre**, so a selection spins in place rather than orbiting a shared point |
| Shift + Q / E | Turn the selection 5° per press (holding repeats), each press its own undo step. Looking straight down an axis (the front / side / top views, or within ~20° of one) it turns about that exact world axis, so 18 presses make a clean 90°; a notice shows the running total |
| Ctrl + Z | Undo the last move / scale / spin — works right here in Object mode |
| Delete | Delete the selected object, or every selected linked copy when only those are selected |

Move, scale and spin are undoable. One press-to-release is one step back, so holding
**E** for two seconds costs a single **Ctrl+Z**, not a hundred. Object mode has its own
history: **Ctrl+Z** here takes back moves, scales, turns and dock deletes/renames, never a
stroke. Undoing strokes in Sculpt mode leaves the object where you put it.

**Spinning under X symmetry.** A symmetrized *pair* — two separate lobes, like a pair of
ears — turns as a mirrored pair: the right lobe goes clockwise while the left goes
anticlockwise, and the pair stays an exact mirror of itself. A piece that is *continuous*
across the mirror plane cannot do that (its two halves would shear apart at the seam), so
it turns as one piece and comes off the plane. You are allowed to do it — you just lose
symmetry on that mesh while it is turned, and Chisel Weasel says so once rather than letting you
find out from a torn seam. Turn it back and symmetry returns.

The selection also drives the voxel merge: selected meshes are the merge set,
deselected (tinted) meshes are bystanders — or carving tools (see Subtract).

## Voxel merge (join for print)

**J** opens the merge prompt for the current selection. It voxelizes the selected
meshes into an SDF grid and extracts one watertight, manifold result — ready for 3D
printing.

| Key (in the prompt) | Action |
|---|---|
| Y | Faithful union of the selection |
| M | Mirror-symmetric union — the result stays editable under X-mirror |
| − | **Subtract**: union the selection, then carve away every *unselected* (tinted) mesh — booleans with your bystander objects as cutters |
| G | **Pattern**: how the new surface is laid. (Tris) Curvature Nudge (default) lays triangles whose rows lean along the shape's bends; (Quads) Patch Layout lays quads patch by patch, with few poles, mirrored when the model is. It can fail on some models (you then get the plain merge) and takes a while on big ones. Levels after is greyed out with it: the levels would be rebuilt as triangles and the quads lost |
| Q | **Rings** (Patch Layout only): Fewest poles, Balanced or Even. Fewest poles keeps one row count round each ring of patches; Even lets lopsided rings take a pole pair for evener quads |
| F | **Quality** (Patch Layout only): High or Fast, trading speed for quality or quality for speed. Fast skips the second size-fit pass: clearly quicker on big models, slightly fewer quads, sizes just as even. Remembered |
| [ / ] | Less / more **Detail**: the prompt shows the triangles to expect, and how long once you've run one merge. A skull marks the top step (desktop only): a very heavy mesh and a long wait |
| H | **Close holes**: Normal, More or Most, for paper-thin models only (see below) |
| N / Esc | Cancel |

Pattern is a dropdown in the prompt; your pick is remembered, and the shipped default
reads "(default)". Needless poles are always cleaned up. The merge runs across frames — the app stays responsive during big grids. Output is
tangentially relaxed onto the iso-surface so it comes out even rather than stair-stepped.

Some imported models, AI-generated ones especially, are paper-thin films the grid can't see
inside. The merge spots these and wraps them in a shell instead (the notification says
"thin skin: wrapped"). The result sits half a voxel outside the original, and holes and
creases narrower than about 2.5 voxels close up, so raise the resolution to keep more shape.

**Close holes** widens that to about 4 voxels (More) or 5 (Most), so a fine grid can seal more
holes, though tight creases get softer too. A closed hole takes its colour from its rim, fading
in toward the middle. Saving rewrites the texture as a PNG, so the file can grow. Solid models
ignore this setting.

## Masking

The Mask brush (M) paints protection: masked vertices ignore sculpting *and* paint.

| Key | Action |
|---|---|
| Ctrl + I | Invert mask (undoable) |
| Ctrl + A | Clear mask |

Masks also steer remeshing (**/** leaves masked areas alone) and survive save/load.

## Painting (Paint mode, 4)

Vertex-colour painting with the same brush engine — size, strength, hardness,
spacing, and pressure all apply.

| Input | Action |
|---|---|
| LMB | Paint with the active colour |
| Shift + LMB | Blend/smooth colours |
| RMB | Open the colour palette at the cursor |
| C | Colour picker: click the model to grab the colour under the cursor (pure paint, shading excluded); ESC or C cancels |
| Q / E | Swap active / alternate colour |
| B | Fill bucket: click to fill the unmasked area you clicked, Ctrl+click erases it. The mask is the wall. Hardness is the fill's edge against the mask: high cuts hard along it, low melts across the mask line, a little way into the masked area (up to one brush radius in all) |
| D | Back to the plain paint brush from the bucket, picker, Stipple or Blend |
| R | Stipple: colour stamps with random spin, size and opacity. RMB shows its knobs under the colour wheel. Scatter turns each dab into small copies; with Scatter on, Two colours alternates the copies between main and second colour, half each. Ctrl erases in specks. R again: back to the brush |
| G | Blend: a directional blur. Colour is taken only from behind the stroke, so it drags the way you move. How far it reaches depends on mesh density (it moves colour one vertex ring per pass). G again: back to the brush |
| `[ ]` toggle (toolbar) | Hide vertex colour while sculpting (Paint mode always shows it) |

Paint lives on the base cage of the multires stack, so it survives level switches,
subdivision, remeshing, and voxel merges. PLY export carries it out of the app,
standing upright (Z-up); re-importing a Chisel Weasel PLY turns it
back.

## Retopology (Retopo mode, 4)

A low-poly cage drawn by hand over the sculpt, for baking and game use. It lives beside
the sculpt and never changes it: the sculpt can keep changing underneath, and the cage
snaps back onto whatever is there. Every mesh has its own; retopo works on the **active
mesh's**, so pick the one you mean (Meshes panel, or Object mode) before pressing `4`.

**Strokes become quads.** Draw a fat stroke and it is built the moment the pen lifts:
closed (back near its start) it is a **donut** (rings round an eye or a mouth), open it
is a **strip**. A small panel by the pen sets its **Size**, **Rings** (quads across) and
**Density** (quads along). A strip whose end reaches another island joins it; one drawn
alongside an island zips onto its edge. The dock lists the meshes, one row each: click one to
work on it, its eye hides or shows its whole low-poly. Right-click an island on the model for
its sliders, or to delete it.

Once grabbed, smoothed, cut or joined, an island is **edited geometry**: Build keeps it as
it is, and lines drawn from its lit vertices (orange dot) or edges (bold blue) connect
things instead of drawing new strips.

Every tool works on any island of the active mesh, selected or not. **Grab and Smooth keep to
the island they were pressed on**: pushed against a neighbour they don't join it. To join two,
draw a line from one to the other.

| Input | Action |
|---|---|
| D | Draw: strips and donuts; from an edited island, lines (below) |
| G | Grab: drag the built quads (soft falloff), they stay on the surface. Drag a picked edge, run or loop and only that moves, all of it by the same amount |
| Click on an edge (Draw, Grab) | Pick it (Ctrl adds it or takes it out). On nothing: drop the pick |
| Shift + drag | Smooth: even out the quads under the ring; outlines slide along themselves |
| C | Cut: a line across the quads splits every face it crosses; starts and ends snap to vertices |
| E | Erase: the edge nearest the ring goes, its two faces become one. Ctrl + E: whole faces |
| M | Mask: freeze vertices against Grab, Smooth and Erase. Ctrl unmasks, Shift softens; Ctrl+I inverts, Ctrl+A clears |
| Q | Wand (below) |
| T | Contours: drag along a limb, rings wrap it and bridge into a tube (below) |
| V | Points: click four points on the model and they become a quad (below) |
| H | Fill every hole with an even number of sides (or just the outlines double-clicked) |
| Space | Build: rebuild every unedited stroke |
| Del | Dissolve the picked edges |
| Double-click on or beside an edge | Pick its edge loop, on any island (Ctrl adds it, finishes one half picked, or drops one picked whole) |
| Shift + Ctrl + click | Draw: pick the shortest run of edges from the last edge picked. Grab: vertex to vertex; the first click is where the run starts, each one after carries it on |
| F / Ctrl + F | Frame the piece being worked on / centre on it and step back out |
| RMB on an island | Its Size / Rings / Density until it's edited, and Delete (Ctrl+click first for several) |
| Ctrl+Z / Ctrl+Shift+Z | Retopo's own undo; the sculpt's history is left alone |

**Lines from an edited island** (Draw, starting on a lit vertex or edge): out into open
space or across to another island, a one-quad-wide **bridge**; from a hole's rim through
the hole to the rim again, a **spine** with the hole filled round it; vertex to vertex of
one outline across a notch, the **notch** closes; outline edge to outline vertex, the gap
closes with a quad. Starting on a picked loop **extrudes** it as far as the line goes, or, let
go on another island, bridges to it. Letting go close to an edge counts as landing on it.

**Wand (Q).** Click a hole: every way to fill it is listed, hovering one shows it on the
model, a click keeps it. **Flow** comes first: quads that follow your loop
and the sculpt's shape, poles where they're needed (a deep pocket is closed straight across),
and one triangle when the hole's count is odd. Below it, the grids, for even holes. Drag a lasso: cleanup inside it (near-miss vertices weld,
slivers and second copies go, tiny holes close). A lasso round **bare sculpt** (no retopo
inside) fills it with a new island of quads, a ring along the outline and a grid inside;
the **wheel** makes it denser or sparser until the next click. With mirror on, the twin
comes along, and a lasso across the middle makes one symmetric grid. Right-click an island: **Copy island**.
Then lasso bare sculpt where the copy should go, right-click, **Paste island**: it is
moved, tilted and scaled to fit what is inside the lasso (lasso looking straight down
at it: a horn from above), snapped on and smoothed, with **Scale / Twist / Offset** to
correct it. Pasted across the middle it comes out mirrored.

**Contours (T).** Drag a line along a limb (an arm, a leg, a horn): rings go round it at
right angles to the line, each one the sculpt's own cross-section there, bridged into a
tube, the line itself an edge running down it. While it's still open the **wheel** sets
the rings (down to 2) and **Ctrl + wheel** the lines round it; a panel by the pointer
shows both, with - / + for a pen. **Q** and **E** turn the tube round the limb, 5 degrees a
press (hold to keep going); each new tube starts unturned. The next click keeps it; one Ctrl+Z takes it all back.
Rings that slip off the limb (into the body at a joint) are left out, so stop the line
short of the shoulder or hip.
**Tip: Closed** on that panel is for fingers, toes, tails and horns: the tube carries on
past the line to the very end and a row of quads closes it. It starts at 8 rings, 6 round,
and every new line gets a closed tip too, on any mesh and after a restart, until you set it back to **Open**.
**Joints:** mark a knuckle, elbow or knee as you draw past it, pen down all the while: a heartbeat (a quick stroke to one
side, across to the other and back to the line), or a little scribble. An orange dot shows it was seen. The tube gets a fan there: three rows of quads over the side you
drew on, closing into one on the other, so it bends without crumpling.
**Kneecap:** line, one mark, line gives a kneecap there instead: a round patch with loops running round it, still with
one row behind. For fans, make more than one mark, or start or end the line with it. **Q** and **E** turn the joints along with the tube.

**Points (V).** Click four points on the model and they become a quad, in any order (a
crossed order is put right, and the quad faces outward). Clicking on a built vertex
(orange dot) uses it instead of a new one, so quads join onto islands. Click a placed point
again to drop it; Ctrl+Z drops the last one first, then whole quads. With mirror on, each
quad gets a twin, and points dropped near the middle snap onto it.

**Mirror.** With `X` on, everything is built twice, the second half the exact reflection
of the first. Grab and Smooth never carry a vertex across the middle: it stops on it.
The dock's **Symmetrize** keeps one half and rebuilds the other from it.

On a mesh that is a separate left and right (arms, eyes, horns), its menu has **The sculpt too**, on
by default: the whole kept limb is copied over, sculpt, paint, levels and low-poly, with its UV islands,
and the pair is set back round the middle, so Object mode moves the two as mirror images again. It works
without a low-poly too. Ctrl+Z in Retopo takes it back, unless you've sculpted on it since: then only the
low-poly steps back. The sculpt's own undo starts over. **Then bake** goes on to UV mode, lays the UVs
out and bakes; if they fold over themselves it stops there, since that wants seams first.

The cage is saved in the `.chisel` project. **Export** (the dock) opens the same window as
UV mode's big export button: **GLB**, **OBJ** or **STL**, quads as quads in an OBJ, with UVs
once it's unwrapped and any baked maps ticked. The toolbar's Export
(Ctrl+E) lists every mesh's sculpt (`-HI`) and retopo (`-LO`) side by side; opening an OBJ
or GLB with a `<mesh>-LO` beside its `<mesh>-HI` brings it back as that mesh's retopo,
UVs and seams included. To bake in Chisel Weasel itself, go on to [UV mode](#uv-mode-5-unwrap-and-bake).

## UV mode (5): unwrap and bake

The last step of the low-poly workflow: lay the retopo mesh flat into a square (its UV
layout), then bake the sculpt's detail and paint into textures for it. Build a retopo
in Retopo mode first; UV mode works on it and never changes the sculpt.

**Seams.** Seams are made in two steps: mark the edges, then cut them.
- **Marking.** Drag on the model to brush edges yellow: an edge is marked once 60% of it
  has passed under the ring, and only what you can see counts, so the brush never reaches
  round the far side (hold **S** and drag, or use the Size slider, to size the ring).
  **Ctrl+drag** unmarks. **Double-click** an edge to mark its whole loop; **Shift+Ctrl+click** marks the shortest
  path from the last point to the one clicked. With mirror on, the twin is marked too.
- **Cutting.** **C** (or the scissors on the rail) turns the marked edges into seams (red)
  and unwraps along them. Existing seams can be marked like any edge (they show yellow with
  a red rim): **W** (or the weld button) joins them back into plain edges and unwraps again.
- A click off the model drops the marks (Ctrl+Z brings them back). **Clear seams** in the
  panel removes every seam and mark.

**Unwrap** cuts along the seams and the mesh's own open borders, nowhere else, flattens
each piece (an *island*) with as little stretch as it can, and packs the islands into the
square. An island with a clear straight side is turned level first. Holes inside an island keep their shape, with the unevenness spread over all its
edges rather than crunched round the rim; a plain cut that doesn't enclose anything is free
to open. **Re-pack** packs them again as they are. The **Padding** slider sets the gap
between islands, in pixels at the bake size.

**Pinning.** **P** pins the island you point at, in the panel or on the model, or else the picked
one; in the big view, every picked one. Right-clicking an island in the square or
clicking the pin on its row does the same. Pinned islands turn grey, whichever mesh they're on, and
the picked island is a lighter shade. A pinned island keeps its place, turn and size: Re-pack puts the others
round it, and so does Unwrap, unless that island's own seams or faces changed. Pins can still be
moved by hand, and they're saved with the project.

**The panel.** The layout shows in a square; double-click it for a big centred view
(scroll zooms, middle-drag pans, Esc or a click outside flies it back). In the big view,
drag moves islands, Ctrl+click picks several, **Q / E** turn them (Shift: exact quarter
turns) and right-drag scales them; each move is one Ctrl+Z. Below the square the meshes
are listed: click one to show its layout, the arrow folds out its islands (hover one
to light it on the model, click for its share of the square and texel density).

**Density and Floor** sit at the top of a mesh's folded-out islands. **Density** is how many
pixels that mesh gets against the others in the square, for its size: a face at 2x gets twice as
many across as the body at 1x. **Floor** is the shortest any of its islands may get along its
longer side, in pixels of the bake size, for small parts beside big ones. Either one packs the
square again, pinned islands aside. On a mesh shown by itself a Density waits for the next
**Atlas**.

**Several meshes, one texture (atlas).** **Atlas**, under Bake, packs every visible mesh that
has UVs into one square, and the button beside it then bakes them all onto one texture, one after
another, each from its own sculpt only. Meshes that already share the square stay as they lie. For
just some of them, Ctrl+click meshes in the panel's list: the
square shows them all, and Unwrap, Re-pack and Bake take them together,
each island at its real size so detail is even across them. Each mesh has its own colour
in the square and on the model; with Viewfinder corners on, each also gets brackets.

**Bake.** Pick the maps and a size (512 to 4K), then **Bake**; it runs a slice per frame
with a progress bar and **Stop**.

| Map | What it holds |
|---|---|
| Normal | The sculpt's detail as seen from the low-poly, an imported model's normal map included (green up; **Green down** flips it for engines that want that) |
| Colour | The paint, every visible layer merged, over an imported model's texture |
| Color ID | The paint layer named `ColorID` alone, flat colours: for picking materials by colour in other apps |

**Reach** sets how far either side of the low-poly the bake looks for the sculpt.
**Preview** shows the low-poly wearing the maps in place of the sculpt.

**Exporting.**
- The **export button** beside Unwrap writes the **UV map**: a PNG of the layout to paint
  over (`<mesh>-UVmap_1024.png`), with a size, the wire's thickness, islands filled or
  just outlined, and optionally the Color ID map beside it (`<mesh>-ColorID_1024.png`).
- **Export model and textures** (the big button at the panel's bottom right) writes the
  low-poly meshes shown as **GLB**, **OBJ** or **STL**, with any of the baked maps ticked.
  A GLB carries the colour and normal maps inside, in one file ready for an engine; an
  OBJ gets an `.mtl` that points at the PNGs beside it; STL is shape only.

In the browser both download straight away. The seams, marks and layout are saved in the
`.chisel` project; the baked maps are not, so bake again after reopening.

## Camera

The camera is orthographic by default — zoom is magnification, so you can zoom as deep
as you like and never clip inside the model.

| Input | Action |
|---|---|
| LMB off mesh / Alt + LMB | Orbit |
| MMB | Pan |
| Scroll | Zoom |
| Ctrl + RMB drag / Alt + RMB drag | Zoom |
| F / Ctrl + F | Focus on the last stroke (or the active mesh), one step closer / one step further out, as far as the full view |
| Shift + F | The full view: every visible mesh, centred and fitted, from the current angle |
| F1 / F2 / F3 | Snap to front / side / top |
| Tab | Toggle fullscreen |
| Ctrl+Tab / Ctrl+Shift+Tab | Next / previous mesh down the Meshes list, hidden ones skipped (in a browser these switch tabs instead) |

### Smooth shading

The burger menu has a **Smooth shading** checkbox, on by default. On, normals are
averaged across each vertex and the surface reads as one continuous form — the look
Chisel Weasel has always shipped. Turn it off and every triangle is shaded by its own facet,
so you see the actual polygons: the fastest way to read topology, check where density
is piling up, or see what a remesh really did to a region.

It is display only. The mesh, the brush behaviour and the saved file are identical
either way, and the setting is remembered between sessions.

### Perspective

The burger menu has a **Perspective** toggle and a **fov** slider (15–80°). Orthographic
keeps parallel lines parallel, so a shape reads the same wherever it sits on screen —
easier for precise detail, and the default. Perspective makes nearer parts read larger,
which is closer to how the eye sees volume and useful when you are judging proportion.

Dragging the fov slider does not zoom: the camera dollies to keep the model the same size
on screen, so you are changing the amount of convergence, not the framing. Low fov is a
long lens (flat, near-orthographic), high fov is a wide one (strong convergence, more
distortion toward the edges).

In perspective the near plane is real, so zooming far enough into the surface will
eventually clip into it — orthographic never does. The setting is remembered between
sessions and is not stored per project.

## Undo / redo

**Ctrl+Z / Ctrl+Shift+Z**. Undo is delta-based and per-stroke,
each object has its own history, and on capable GPUs the ring lives GPU-resident —
undoing a stroke never stalls the app. Mask inversion, level switches, and merges are
all undoable.

Select-mode object transforms (move, scale, **Q**/**E** spin) go on a separate
scene-wide stack, because one gesture can turn several meshes at once. They store the
transform itself rather than a copy of every vertex, so a spin on a million-vertex
mesh costs bytes. The two histories are separate, one per mode: **Ctrl+Z** in Sculpt (or
Paint) walks back the strokes, in Object mode the transforms, and neither touches the
other. A stroke made before a turn still comes off cleanly after it, on the turned mesh.

## Files

### Projects — `.chisel`

**Ctrl+S** saves, **Ctrl+Shift+S** saves under a new name, **Ctrl+O** / the Load
button opens. A project stores every object with its full multires stack, masks,
paint, selection, camera, and mirror settings.

The **+** button beside Save is an incremental save: it writes the next numbered
copy instead of overwriting — `bust.chisel` → `bust_001.chisel` → `bust_002.chisel`
— and keeps working on that newest file. Numbers already on disk are skipped, so an
incremental save never clobbers an earlier version. If the project has never been
saved, **+** asks for a name first.

**Cross-platform:** current files (format v4) open identically on native and web —
sculpt on the itch build at lunch, open the same file at home on native. Files saved
by pre-v4 builds migrate automatically when opened on the platform that saved them
(just re-save to upgrade them to v4). Opened on the *other* platform, a pre-v4 file
loads with correct geometry but its level stack flattened — you'll get a notification;
re-save it on its origin platform first if you want the levels.

### The File menu, autosave and recovery

The project name at the top left is the **File** menu: New, Recents, Recover, Save, About,
Exit (the browser build has New, Save and About). New asks first if there is unsaved work.

On the desktop builds Chisel Weasel **autosaves** in the background: after a minute with your
hands off, or after 5 minutes of unsaved work at the next pause. It never interrupts a
stroke. After a crash or an unsaved close the app starts normally and the work waits under
**File > Recover** (it opens untitled; save it under a name). The newest three ended
sessions are kept; a real save clears its session's autosave.

### The file browser (desktop)

Open, Save and Export all use one file browser: Places (Home, Desktop, Documents,
Downloads, Pictures, drives, bookmarks, recent folders), back / forward / up (Alt + arrows),
a clickable path bar (Ctrl+L to type one), search and new folder. Dialogs open in the folder
you used last; burger menu > **Default folder** sets the fallback. Typing a name lights
the first file that starts with it, **Tab** completes the name and **Enter** opens it. The
**+** next to OK saves the next numbered copy, like Save +.

### Import / export

| Direction | Formats | Notes |
|---|---|---|
| Import (Ctrl+O, or drop a file) | OBJ, PLY, STL, GLB / glTF, .chisel | One picker for all of them; each OBJ / GLB object becomes its own mesh. A GLB's colour texture comes along and shows on the sculpt (paint tints it); compressed GLBs (Draco / meshopt) aren't read |
| Export (Ctrl+E / toolbar) | OBJ, STL, PLY | Every mesh's sculpt (`-HI`) and retopo (`-LO`); PLY carries vertex paint; STL is print-ready — pair it with voxel merge |
| Export from UV mode | PNG, GLB, OBJ + MTL, STL | The UV map, and the low-poly with its baked maps (see [UV mode](#uv-mode-5-unwrap-and-bake)) |

### On the web

Saves and exports arrive as browser downloads (with a name prompt); where the browser
allows it outside sandboxed iframes, a real save dialog is used. Imports go through
the standard file picker. Tip: enable your browser's "ask where to save each file" if
you want to choose folders on itch.

## Web build notes

- Browser shortcuts that collide with Chisel Weasel's (Ctrl+S, Ctrl+D, Ctrl+O, F1, …) are
  captured while the app has focus; devtools shortcuts are left alone.
- `~` toggles a debug console overlay; add `?debug=1` to the URL for on-page logs.
- Performance: hundreds of thousands of triangles flow well on modest hardware; the
  browser tab's memory is usually the ceiling, not the GPU.

## Other keys

| Key | Action |
|---|---|
| N | Toggle fast normals |
| Y | Toggle wireframe overlay (outside prompts) |
| Esc | Quit (native only) / cancel prompts |

## Known limitations

- No texture painting — paint is per-vertex. Imported textures show and bake, and paint
  tints them, but brushes don't paint into them.
- Brush feel is still being tuned (falloff curves, stroke interpolation).
- Voxel-merging heavily damaged, non-watertight input can need a resolution bump.
- After a *full* undo of many overlapping carve strokes, normals can look slightly
  off where they overlapped — cosmetic; one smooth pass fixes it.
- Browser pen-pressure fidelity depends on the browser's Pointer Events support.

---

## Acknowledgments

Chisel Weasel was vibecoded with Anthropic's Claude. Every line of it was written in
conversation with a model, and different models built different parts of the app —
so here is who did what.

| Model | Commits | What it built |
|---|---:|---|
| **Claude Opus 4.8** | 122 | The SDF voxel-merge (mirror-symmetric, Fast Winding Number, Surface Nets), and the entire WebGPU port: the gpu:: seam, every WGSL kernel, the render path, and the first browser builds. |
| **Claude Opus 4.6** | 91 | The core architecture: the multimesh scene (selection, insert mode, mirror logic), cross-entity twin/mirror brushes, the ImGui interface, and the CI / AppImage release pipeline. |
| **Claude Fable 5** | 54 | The itch.io release sprints (browser save/open, export fix, input bugs), the cross-platform .chisel format (v4 + legacy migration), and the WebGPU camera-clip fix. |
| **Claude Opus 5** | 43 | The oblique-stroke overhaul that finally killed the choppy, wavy grazing-angle stroke; the settings layer (persistence, mouse/tablet profiles, web pen pressure, max-effect and spacing); the perspective viewport; the matcap dial and burger menu; the .chisel v7 savefile diet; the UV-sphere base cage and Max-weighted normals; the imported-mesh mirror fixes; undo for remeshing and for object move/scale/spin. |
| **Claude Opus 4.7** | 35 | The remesher's heavy polish (GPU selection, tangential smoothing, seam discipline, convergence), GPU brush mirror-seam fixes, per-entity undo, and OBJ import. |
| **Claude Haiku 4.5** | 30 | "lil' haiku" — the Big GPU Refactor that moved every brush onto compute shaders, and brought the iso remesher home at a point when bigger models were hamstrung by compute constraints. |
| **Claude Sonnet 4.6** | 28 | The multires displacement stack, the icosphere / Loop-subdivision base, and the per-entity refactor (MeshEntity, per-object undo, per-entity compute dispatch). |
| **Claude Sonnet 5** | 4 | Emscripten SSBO-limit blocker, SELECT-mode picking fixes, a WGSL reserved-word crash. |

Commit counts span the project's whole history, including the retired pre-WebGPU
repository; they are a rough measure of volume, not of difficulty.

Early testing by **Ariadne**.
