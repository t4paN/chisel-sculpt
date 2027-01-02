# Chisel — Changes

Short, chronological log of notable changes. Newest on top.

## 2027-01-02 — Kits: 22 parts to place, and your own
- The tab beside Insert opens a picker with a picture of every part: the five shapes, hard parts (wedge, plate, hex bolt, pipe, elbow, dome, ring, louvre), cutters (slot, round hole, panel line, notch) and creature parts (horn, tooth, claw, eyeball, ear). Q and E step through all of them.
- Cutters go in as Cut; Ctrl turns any part's role round.
- Add to kit in a mesh's right-click menu keeps it in My parts, with its levels and paint, for any project. Any .chisel file put in the kits folder beside settings.cfg is a kit too, every mesh in it a part.
- Swap in the same menu puts the part picked in Insert where a linked copy stands, same spot, turn and size; with several selected, all of them. Ctrl+Z swaps back.
- A project keeps its own copy of the parts in it, so it opens the same without the kit.
- Not yet: GLB files in the kits folder, textured parts, and low-polys for the built-in parts. On the web there is no kits folder.

## 2027-01-02 — Insert seats parts on the surface, and parts can cut
- A see-through ghost stands on the surface under the pointer, square to it. The direction comes from a patch as big as the part, so bumps and pores don't tip it over.
- Press plants the part, dragging away from the spot sizes it and round the spot turns it (Shift: 5 degree steps). A plain click repeats the last one. The wheel, while held, pushes it in or pulls it out.
- Insert stays in hand until Esc. It used to ask about mirroring and drop back to Select after every shape.
- With Mirror on a part goes in with its twin and no question, or snaps to the middle when it's close. The two move, scale and turn together, and sculpting one makes them one mesh in two halves, as before.
- Ctrl places a part as Cut: a red ghost that J carves out of whatever it reaches, selected or not. Cut in the Meshes menu switches any mesh. After J the Cut parts it used are hidden, ready to show and use again.
- Parts fold under the mesh they sit on in the Meshes dock; click "+ 12 parts" to open it.
- Fixed: after an SDF remesh, Ctrl+Z in Object mode could take back an older move before the remesh.

## 2027-01-02 — Linked copies: repeated parts share one mesh
- Linked copy in a mesh's right-click menu (Meshes dock) adds one more that shares its memory: a hundred copies of a 328k-triangle mesh take 0.4 GB in all, where a hundred meshes took 4.2 GB. They draw in one go. The dock marks them "linked".
- Copies pick, move, scale, turn, hide, rename, delete, SDF-merge and export like any mesh. Duplicate on one makes another linked copy.
- Sculpt, Paint, Retopo and UV make the copy you work on a mesh of its own first, where it stands; the others stay as they are. That step isn't undone by Ctrl+Z (nothing on screen changes), and linking it again means a new copy.
- Insert places linked copies of its shapes. Placing one no longer switches the mesh you were on, and Ctrl+Z now takes a placed shape back. A mirrored pair (Y) is still one real mesh.
- With only copies selected, Delete removes all of them in one step, and one Ctrl+Z brings them back.
- Textured meshes can't be linked yet; Duplicate works.
- A project with linked copies in it opens only in this version or later: older ones say the file version isn't supported. One without them opens everywhere, as before.

## 2027-01-02 — UV: Density and Floor per mesh, islands packed straight
- Each mesh has a Density in the UV panel (1/4, 1/2, 1x, 2x, 4x), at the top of its islands: how many pixels it gets against the other meshes in an atlas, for its size. Before, every mesh came out at the same detail. Changing it packs the square again; pinned islands stay put.
- Floor keeps a mesh's islands from getting shorter than that many pixels along their longer side, so a tiny part next to a big one doesn't turn to mush. When there's no room for it, nothing changes and a message says so.
- Set on a mesh shown alone, a Density waits for the next Atlas, which now packs again for it even when nothing overlaps. Both are saved in a part of the project file that older versions skip.
- Islands with a clear straight side are turned level before packing. The unwrap left a square face standing on its corner and the packer only tries quarter turns, so box-like parts packed as diamonds: a test atlas of boxes went from 71% of the square used to 81%. Organic outlines pack exactly as before.

## 2027-01-01 — Retopo Contours: joints drawn into the line
- A mark in the line puts a joint there, for a knuckle, elbow or knee: a heartbeat (a quick stroke to one side, across to the other and back) or a little scribble. An orange dot shows it was seen, before the pen is lifted.
- A joint is three rows of quads over the side drawn on, closing into one flat row on the other, all quads, so it bends without bunching up inside.
- Exactly one mark with line on both sides makes a kneecap instead: a round patch with loops running round it, still one row behind. Two or more marks, or one at the start or end of the line, make the plain joints.
- The wheel adds rings only between the joints; Q and E turn them along with the tube. Lines without a mark come out as before.

## 2027-01-01 — Layer lists: the active row's outline breathes
- The outline round the row being worked on breathes in every layer list: Meshes, Polygon Layers in Retopo, the meshes in UV mode, and Paint's layers, which had no outline before. It never fades right out.
- It replaces the breathing dot in Meshes; the active mesh has a plain open eye there again.
- Like the dot, it goes on while the app sleeps without the scene being redrawn.

## 2027-01-01 — Retopo Contours remembers its Tip
- Open or Closed is saved with the settings, so it holds on every mesh and after a restart. It used to go back to Open.

## 2027-01-01 — Retopo Contours: closed fingertips, and turning the tube
- Tip: Closed on the Contours panel runs the tube on past the line to the end of a finger, toe, tail or horn, and closes it with a row of quads. The line only says which finger and how far back; the rings follow the finger's own middle. It starts at 8 rings, 6 round, and stays on for the next line.
- Where there's no tip to find, it lays an open tube and says why.
- Q and E turn the tube round the limb while the panel is up, 5 degrees a press, held to keep going; cap and mirror twin turn along. Each new tube starts unturned. Once the tube is kept, the two keys are Wand and Erase again.

## 2027-01-01 — Retopo Grab picks edges
- A click on an edge in Grab picks it, as it does in Draw, and a double-click its loop. Dragging what's picked moves only that. Before, Grab had to go back to Draw to pick anything.
- Shift+Ctrl+click runs the pick from vertex to vertex; the start and the vertex under the pointer are marked.
- A single picked edge moves as one piece. Its two ends used to follow the surface each on its own, so the one on the steeper side ran ahead.
- A plain click no longer nudges the quads: Grab waits until the pointer leaves the spot, or is held a moment.

## 2027-01-01 — Meshes dock: the active mesh's dot breathes all the time
- The dot marking the active mesh is bigger and has a white ring, so it holds its own beside the eyes.
- It goes on breathing while the app sleeps. The scene isn't redrawn for it: one picture of it is kept as the app dozes off, and only the interface is drawn over that. Behind another window it stays lit and nothing is drawn.

## 2027-01-01 — Meshes dock: open and hidden eyes are easy to tell apart
- Open eyes are white, bolder and a touch bigger; hidden ones are thin and faded. Both used to be nearly the same grey.

## 2027-01-01 — Symmetrize copies the sculpt too, and can bake
- Retopo's Symmetrize only ever rebuilt the low-poly. On a mesh that is a separate left and right (arms, eyes), it now copies the whole kept limb over: sculpt, subdivision levels, paint, mask and low-poly. "The sculpt too" in its menu turns that off.
- The pair is set back round the middle. A pair that had slid off it no longer counted as one in Object mode, and its halves stopped moving as mirror images.
- An up-to-date UV layout comes along: the kept islands as they were, pins and names too, each with a turned-over copy, packed again.
- One Ctrl+Z in Retopo takes back sculpt and low-poly together, but never sculpting done since. The sculpt's own undo history starts over, as after a remesh.
- "Then bake", for any mesh: on to UV mode, lay out, bake. A mesh that shares an atlas goes back into it. UVs that fold over themselves stop it before the bake.

## 2026-12-31 — A made mouth comes with a throat, a roof and a tongue
- Mouth middle also puts in a ready-made mouth, colour and bumps: a dark throat, waves on the roof, a creased tongue, sized to the lips. It goes into the same pictures the Paint tools use, so it bakes, saves and undoes like painting, and can be painted over. The bumps only become normals in the bake; the mesh doesn't move.
- One that's been painted on is kept when the middle is taken off or made again; an untouched one is drawn again to fit. Mouths in older files stay as they were.
- Ready-made, beside Clear in the Paint tools, puts it back. Clear still means plain flesh.
- The mouth card no longer opens partly under the mode buttons.

## 2026-12-31 — UV: Atlas button, pinned islands
- Atlas, under Bake, packs every visible mesh that has UVs into one square, and the button beside it bakes them all onto one texture. They go one after another, each from its own sculpt only. Before, it took Ctrl+clicking the meshes together first. Meshes without UVs are left out and named; meshes that already share the square stay as they lie.
- Right-click pins an island (or the pin on its row, or P). Re-pack and Atlas leave it where it is, at its size, and pack the rest round it. So does Unwrap, unless that island's own seams or faces changed. Pins are saved in a part of the project file that older versions skip.
- P pins from anywhere in UV mode: the island pointed at, in the panel or on the model, or else the picked one; every picked one in the big view. It can be rebound, and "Project detail down" keeps P in the other modes.
- Pinned islands are one grey whatever their mesh, and the picked island is a lighter shade of its colour, in the square and on the model.
- With pins, the loose islands get no bigger than the densest pinned one or an even pack would make them, so a single small one doesn't grow to fill the square.
- An Unwrap or Re-pack that can't be done now leaves the layout as it was; a failed Unwrap used to clear it.

## 2026-12-31 — Replays: straight to a sped-up video
- `CHISEL_REPLAY_VIDEO_SPEED=<n>` makes a replay's video n times faster and finished in one go: 60 fps, with black bars up to 1920x1080. Before, the whole session was filmed at normal speed and a second ffmpeg pass threw most of the frames away. Now only the frames the video shows are read back, so the replay is quicker too.
- Without it, videos come out as before: normal speed, 30 fps.

## 2026-12-29 — Retopo: paint inside the mouth
- The mouth card has a Paint side, for once the mouth middle is made: Raise, Lower, Smooth and Colour, with size, strength, Mirror, Fill and Clear. Ctrl swaps Raise and Lower, Shift smooths, the wheel over the mouth sets the size, and pen pressure counts. Each stroke is one undo step.
- The bake turns the bumps into the normal map and copies the colour, in the Mouth island. The mesh itself never moves.
- It is painted on the flat mouth, so changing loops, columns or Depth leaves it alone. It is saved in a part of the project file that older versions skip.

## 2026-12-29 — Retopo: the inside of the mouth has UVs and bakes
- The mouth made in the mouth card had no UVs: it was missing from the UV window, the UV map and the bake, and came out of an export without coordinates. Unwrap and Re-pack now give it an island of its own, "Mouth", sized to match the others, to move, turn and scale like them.
- Adding a loop, changing the columns or dragging points inside keeps the island where it is. Its place is saved in a part of the project file that older versions skip.
- There is no sculpt behind it to bake from, so its part of the maps is filled: a flat normal and a dark flesh colour.
- With a layout from before the mouth was made, the UV window says to Re-pack.

## 2026-12-29 — The bake is kept in the project file
- Baked maps were gone after a reload: the model still had its low-poly and UVs, but exporting the maps meant baking again. They are now saved in the `.chisel` and come back with it, ready to export.
- A bake that no longer fits its low-poly or UVs is not saved. An atlas shared by several meshes is stored once. Older versions of Chisel open the file and skip the bake.
- A finished bake counts as unsaved work, so quitting asks about it.

## 2026-12-29 — GLB in the main export
- File > Export offers .glb beside OBJ, STL and PLY; before, it was only in the UV window. All the picked meshes and low-polys go into one file, with vertex paint, the textures of imported models, and the baked maps on a low-poly whose bake is up to date.
- Paint is written as linear colour, as the format asks, so other apps show it as Chisel does. Opening a GLB that Chisel made turns it back; files from elsewhere load as before.
- The file is written out piece by piece instead of being put together in memory first.

## 2026-12-29 — Web: Ctrl, Shift and Alt work in privacy browsers
- Browsers with fingerprinting protection don't tell a page when a modifier key goes down, and the web build relied on hearing it: Alt+drag on the model sculpted or filled instead of orbiting, Ctrl strokes built up, and Ctrl+D or Ctrl+Z did nothing. Every click, pointer move and key press says which modifiers are held, and the web build now goes by that. Native builds are unchanged.

## 2026-12-28 — Replays: strokes-only videos, fast forward, no more drift
- For recordings made with File > Record (still behind `CHISEL_SPECIAL=1`). `CHISEL_REPLAY_VIDEO_PRESSES=<seconds>` keeps only the time around mouse and pen presses in a replay's video, so the hovering in between is gone.
- A replay that isn't at recorded speed draws only the frames its video needs, or ten a second to watch it go by. Making a video no longer waits for every frame to come back from the GPU.
- A masked partial retopo or a dyntopo pen-up that finished while the window sat idle could land much later in a replay, and everything after it went onto the wrong mesh. The replay now wakes on the frame the session did.
- Strokes could end many frames late, because a replay runs ahead of the GPU. It now waits for the GPU's answers (GL build); normal sculpting never does.

## 2026-12-27 — Retopo: quad size follows the drawing speed
- A fast line lays smaller quads, a slow one keeps the brush size, and the squares shown while drawing follow along. It goes by the same "speed falloff" as the sculpt brushes, so at 0% nothing changes. The pen does it too, on top of its pressure.

## 2026-12-27 — Retopo: Grab moves a picked loop
- Press on a picked loop with Grab and all of it moves by the same amount along the surface, the far side of a limb too; the quads beside it stretch to follow and masked points hold still. With Mirror the twin copies it. Pressed anywhere else, or with a single edge picked, Grab is as it was.

## 2026-12-27 — Retopo: undo keeps the picked loop
- Undoing an extrude dropped the loop it was drawn from, so trying again meant picking it again. The pick is now part of every undo step, and comes back with it. The same for a Fill, a wand or a grid that is undone, cancelled or refused.

## 2026-12-27 — Retopo: hide a mesh and its low-poly apart
- Every row in Polygon Layers has an eye for the mesh itself, the active one included, so a low-poly can be looked at alone, or a part in the way put out of sight. The active row has a second button for its low-poly.
- Clicking a hidden mesh's row shows it and picks it.

## 2026-12-27 — Hide paint works after painting too
- Going from Paint to Retopo, UV or Object kept the colour on the model with the paint toggle off: paint always shows while painting, and those modes still counted as that. Now it only does in Paint mode; everywhere else the toggle decides.

## 2026-12-27 — Retopo: Density doesn't change what a strip welds to
- How far a strip's side and ends reach for the quads beside them was measured on its own quads, so dragging Density made it let go of some points and take others. Now Density has no say: the path and Size decide, and Density only divides what's left free, and along a welded side the neighbour's own points set the rows.
- Along its sides Rings has no say either: a strip of several rings reaches as far as a one-ring strip of the same Size, further than it did.
- Next to a weld, and where a mirrored strip ends at an angle on the middle, the rows follow in a soft curve instead of folding over.

## 2026-12-27 — Retopo: a new strip doesn't stick to the mouth seam
- A strip drawn beside a mouth seam zipped onto it, so a bottom lip couldn't be laid under a finished top one. Now nothing new welds to a seam point with seam on both sides, nor to what lies behind it on a thin lip.
- The seam's last point, at the mouth's corner, still takes a weld: a strip that starts or ends by it joins there.
- Grab, Smooth, the Wand's lasso and lines drawn from or onto the seam follow the same rule, and a refused line says so.

## 2026-12-26 — Quitting no longer crashes
- Desktop: Chisel crashed at the very end of every quit, after everything was saved, and left a crash report each time. The window now closes last, after the graphics are cleaned up.

## 2026-12-26 — Retopo: a line over the model's outline stays on the model
- A line drawn across the outline (Draw, Contours, a lasso) could get a point far behind the model: a strip hundreds of units long, and over a minute's freeze while it was built. The outline's pixels now take the model's own depth, never a mix with the empty background.
- A point off the model can't slow a strip's build down any more either.

## 2026-12-26 — Retopo: Flow fills odd holes too
- A hole with an odd count of sides gets Flow as well: quads, and one triangle touching your loop. The loop itself stays as you made it.

## 2026-12-26 — Retopo: the mouth's violet can go off
- Mouth tint, in the retopo dock once there's a mouth: off, the mouth's inside and its seam look like the rest of the low-poly. The violet is back while the mouth is open in its flat view, and its opening still lights up under the Wand.
- The seam is still a UV seam, and UV mode shows it red.

## 2026-12-26 — Retopo: the Wand fills a hole with flow
- New first option in the Wand's list, Flow: the sculpt inside the hole laid as quads that follow your loop and the shape, with poles only where they're needed. Your own points never move.
- A simple four-cornered hole comes out as a plain grid. A deep pocket, like an eye socket, is closed straight across instead of lined.
- With mirror on, the twin hole gets the same. The grids are still in the list.
- Not there for a hole with an odd count, one across x = 0 with mirror on, or one with a loop inside it.

## 2026-12-26 — Export: the type dropdown works
- Both export windows: picking a type in the dropdown changes the file name and what's written. Before, it did nothing.
- Export Model and Textures: the dropdown and the GLB / OBJ / STL buttons follow each other. A type typed on the name counts too.

## 2026-12-26 — Retopo: the inside of a mouth on the model
- With a mouth middle or a loop made, the inside shows on the model as a violet pocket behind the lips: a roof, a floor and a throat. It follows the flat view and the lips as they change.
- It only hangs on the lips' points. It never sticks to the sculpt, and no tool outside the flat view can take hold of it.
- Depth: how far it opens up, 0 to 200%.
- Saved with the project: the middle, loops, columns, depth and drags. Older versions open the file without the inside.
- OBJ, PLY, STL and GLB exports of the retopo have the inside in them once there's a mouth middle. It has no UVs yet and isn't baked.

## 2026-12-26 — Retopo: shaping the inside of a mouth
- In the mouth's flat view, drag any point inside: its twin follows, and one on x = 0 stays on it. The lips' own points only move on the model.
- Columns: 1 (to start with) to 8 quads across each row, either side of x = 0. Dragged points keep their shape when it changes.
- Edge loops slide: drag one between its points, or by its orange handle on the mouth middle, in or out between its neighbours. Past the first, a new one starts out halfway to the centre of the mouth.
- The mouth middle and x = 0 run through every loop, unbroken from lip to lip.
- Ctrl+Z covers the mouth middle, loops, columns and drags.

## 2026-12-26 — Retopo: edge loops inside a mouth
- Add edge loop, in the mouth's flat view: a loop all the way round inside the lips, as far in as the lip points are apart, so the first strip is close to squares. Each next one goes in from the last by the same.
- The rows across then start from the innermost loop. Remove loop takes it off again.

## 2026-12-26 — Retopo: a mouth opens in a flat view
- A mouth seam's inside is shaded violet. The Wand (Q) and a click there, or on the seam, open it laid flat beside the model: top lip, bottom lip, and x = 0 between them.
- Pointing at a lip point there lights it on the model. Esc, or Q again, closes it.
- Fill and the Wand's fills leave a mouth alone.
- Click a point to make it the mouth's side, in that view or on the model with the Wand: it shows in both.
- Mouth middle joins the side to its twin, straight across x = 0, and every other lip point follows with a row of its own. Only in the view so far: no quads on the model yet.
- Each lip lies flat as seen square on to it, so the mouth opens out around its middle.

## 2026-12-26 — Retopo: mouth seam
- Pick a loop, right-click, Make mouth seam: it turns violet and becomes a UV seam. Right-click it again to remove it.
- The top lip never welds to the bottom one there. Grab still joins a point to the next one along the lip.
- Seams follow through cuts, welds and erased points. They used to break there.

## 2026-12-26 — Retopo: the eraser leaves no stray points
- Erasing an edge also takes out its ends when nothing else meets there, on a curve too. They used to stay unless the line was nearly straight.

## 2026-12-26 — Retopo: one mesh, one low-poly
- Islands are gone. Everything on a mesh is one low-poly, joined up or not, and every tool works on all of it. A strip just drawn keeps its sliders until the next press on the model.
- A line lands on whatever edge or corner is lit where you let go, in the same patch too.
- Grab and Smooth move everything under the ring, not only the patch you pressed on.
- Right-click quads: Delete piece takes them and all they're joined to.

## 2026-12-26 — Retopo: click an edge to pick it
- One click in Draw picks the edge there (Ctrl adds or takes out); double-click still picks the loop. A line off one picked edge grows a strip from it.

## 2026-12-26 — Retopo: Draw shows the quads as you draw
- A strip shows as the quads it will be while you draw it, in place of the shaded line. Off an existing edge too, at that edge's width.
- Hovering lights only edges a strip can start from, and edges facing you win over ones seen from the side.

## 2026-12-26 — Retopo: bridges and strips join up
- With mirror on, a line that reaches the middle joins the mirror edge. The side you start on is copied exactly to the other, with an edge down the middle unless it follows a neighbour with an odd count.
- A bridge beside another one shares its side; they used to leave a thin hole between them. A line from one edge to another is always a bridge, however close it runs to the last one.
- A strip drawn up into a narrow corner closes it with a triangle, and an end no longer hooks onto an edge facing away from it.
- Whether a strip's side joins no longer depends on Density.

## 2026-12-26 — Retopo: loops pulled into a hole stay even
- Extruding inward takes small, equal steps and stops where the surface falls away. An eye loop used to land at the back of the socket, tangled.

## 2026-12-25 — Retopo: extruding a loop over a curve
- Extrude measures the drag along the surface. Pulling a loop out of an eye socket and over the brow was refused as too short, because only the part straight out from the loop counted.
- A drag that really is too short says so, instead of asking to draw outward.

## 2026-12-25 — Retopo: the dock has one row per mesh
- Click a row to work on that mesh. Its eye hides or shows all its islands, and brings back any hidden one by one in an older file.
- Right-click an island on the model for its Size / Rings / Density while it still has them, and to delete it. With several selected, Delete takes them all. The Wand's menu has Delete too.
- Merge is gone, and so are the rows, names and eyes of single islands. Draw a line between two islands, or Fill, to join them.

## 2026-12-25 — Retopo: every island on the mesh is live, no selecting first
- Every tool works on any island of the active mesh, and the first drag already counts. A press on an unselected island used to only select it.
- Double-click picks the nearest loop on any island, and says so when there's none. Ctrl finishes a half-picked loop before it drops one.
- A line from a picked loop to another island bridges to it. Letting go beside an edge counts as landing, and strips still on their sliders can be bridged to.
- Grab and Smooth keep to the island they were pressed on; joining two takes a line.
- Session replays pair double-clicks the way they were recorded.

## 2026-12-25 — Retopo: faces stay visible up close
- Orthographic view: zoomed in close, the sculpt covered the retopo faces nearest to you.

## 2026-12-25 — Retopo: even spacing in lasso grids
- The ring of quads round a lasso grid now evens out together with the grid inside it. On a lopsided lasso it stayed wide and squeezed the rows next to it.

## 2026-12-25 — Retopo: Symmetrize keeps UV seams
- Seams and marks on the side you keep stay, and are mirrored onto the other side. They used to be wiped on both.

## 2026-12-25 — Retopo: the wheel over a new grid no longer takes back later work
- After a lasso grid or contours, any change in the dock or to the mask keeps the grid as it is, and the wheel zooms again. The wheel used to put everything back as it was before the grid.
- A lasso grid or contours that couldn't be made no longer clears redo.

## 2026-12-25 — No long freeze after a stroke over folds; full speed after picking another mesh
- The fold guard works on the folds and the points around them, not the whole stroke.
- A dab that touched more points than it had room for sent the fold guard and Autosmooth over the whole mesh. They now skip that stroke; undo still covers it.
- Strokes on a mesh you just picked take the fast path right away, not only after the next remesh or level change.

## 2026-12-25 — Dyntopo works on meshes with paint layers
- New points mix their paint from the ones around them, on every layer; undo and redo put each layer back.
- A painted mesh with subdivision levels is asked about collapsing them, like an unpainted one.
- Undoing a dyntopo stroke made before the mesh had layers no longer clears the inactive ones.
- Still refused with paint layers: "Quads on quad meshes", and Remesh on a masked area.

## 2026-12-25 — Lifting the pen after a big stroke: no long pause, no GPU reset
- The fold guard looks for folds first and only relaxes when it finds some. It used to run in full after every stroke.
- GL: each step after a stroke is its own GPU job. Together they could run into the time limit Linux puts on AMD GPUs, which reset the GPU and closed the app.
- A fold outside the stroke's own points no longer makes the points beside it move.

## 2026-12-24 — Dyntopo removes hidden bubbles
- Brush over a line where the skin runs through itself, with any brush, Smooth included: at pen-up the skin buried behind that line goes and the two edges are joined and remeshed. Smooth and Remesh couldn't fix this, because both work along the surface and never see that another layer is in the way.
- The line is followed past the brush to its end, since half of it can't be closed. A loop of skin turned inside out is turned back instead of dropped.
- Left alone: masked skin, separate parts of one mesh that overlap, open edges, folds with next to nothing behind them, and any spot that wouldn't close into whole skin.
- Undo takes it back together with the stroke.
- Triangle dyntopo only. "Remove hidden bubbles" under the Dyntopo button switches it off. Dev: `CHISEL_UNTANGLE=0/1` overrides the setting.

## 2026-12-24 — Dyntopo settings sit under the Dyntopo button
- Modern and DOS: hover the Dyntopo button and every setting is there, under Low / Mid / High: the exact size, quads on quad meshes and its own switches. They are gone from the menu. Classic and 2000s have no such button, so there they stay in the menu.
- The drop-down stays open while a slider is dragged past its edge or a value is typed.
- Touch: a tap in the drop-down no longer counts as a tap outside the top bar, which closed both before the setting could change.
- DOS: the Low and High labels fit inside the frame.

## 2026-12-24 — Limb: round limbs that follow the hand
- The tip turns to face the pull, so a limb stays round when it is pulled sideways or through a curve. It used to slide without turning, which left a flat ribbon.
- Only what is still near the tip keeps coming; the shaft stays where the hand laid it. Limbs come out more like tubes and less like straight cones.
- Points are fed up the shaft by how far the hand has pulled. They used to be pushed toward the tip on every frame without end, until a long pull crumpled, and the same pull gave another limb at another frame rate.
- A pull shorter than about a brush size keeps its skin detail; past that the shaft is gradually rounded off.
- With Dyntopo off, the tip carries fewer points than before.

## 2026-12-24 — Exact mirror: no crash when a grab comes first
- WebGPU: with the exact-pairs mirror on, Move, Limb or Pose as the first stroke of a session closed the app. They read a buffer that only the other brushes made.

## 2026-12-24 — Inflate fattens thin limbs all round
- How much the form curves under the brush now decides which way Inflate pushes: broad forms swell as one and keep their detail, thin limbs swell along their own surface, with a blend in between. A limb thinner than the brush used to come out flat on the sides with a ridge on top.
- Wrinkles don't count as curvature, so a wrinkled broad surface inflates as before.

## 2026-12-23 — Dyntopo: clean surface beside a mask, no dead points
- A pull beside a mask gets new triangles all the way down to the mask's edge. Every triangle with a masked corner used to be left alone, so the row across the edge took the whole stretch as long slivers.
- Masked points still don't move, and triangles masked on every corner stay exactly as they are. The surface that grows out beside a full mask is unmasked, so the next stroke can move it.
- Points dyntopo drops are used again for the next new ones, in a masked Remesh too. They used to stay in the mesh, in memory and in the file until a full remesh. A mesh that already has some uses them up as it is sculpted. Undo puts back what each one held.

## 2026-12-23 — Lifting the pen costs what the stroke touched, not what the mesh weighs
- Dyntopo: after a stroke only the changed points and triangles are worked out again and sent to the graphics card, undo and redo included. The whole mesh used to be, so the hitch at pen-up grew with the mesh. The buffers keep some room to spare, so a run of strokes no longer makes new ones each time.
- Mask, paint and density strokes read back only the points they touched. They used to read the whole layer.
- Sculpted points scattered over the mesh are packed on the graphics card before they are read, instead of fetching everything between them.
- An edit that reaches a large part of the mesh, and meshes with paint layers, a UV unwrap or a texture, still get the full update.
- Undoing past the first paint or density stroke and redoing: the points dyntopo had added come back unpainted. They came back black, with density at its lowest.
- Dev: `CHISEL_TOPO_CHECK=1` holds every buffer against a full upload after each local edit. `CHISEL_AUTO_STROKE` takes several steps (`draw:30:12:40;mask:30:12:20;undo;redo`, also `mirror`, `up`, `down`, `remesh`), and `CHISEL_AUTO_STROKE_HASH=1` prints what the mesh is after each.

## 2026-12-23 — Dyntopo keeps its density; faster SDF fill; retopo faces stay
- Triangle dyntopo: the density a mesh started with is remembered per mesh, through undo, redo, switching meshes and a masked Remesh. It was measured again after each of those, on a mesh dyntopo had already refined, so every stroke over the same spot came out denser than the last.
- It follows an Object mode scale too. A scaled-up mesh used to get far finer triangles under the brush, a scaled-down one coarser.
- Undo and redo of a dyntopo stroke made before an Object mode move, turn or scale: the points it added come back where the mesh is now. They used to land where it had been, as long spikes.
- SDF remesh and merge: telling inside from outside takes a fraction of the time, with the same result. Surfaces with holes still get the slower way, and the log says so.
- Retopo: an imported low-poly is an island of its own, "Imported" in the list. It had none, so the first strip drawn after the import removed it.
- Retopo: when an island others were joined to is deleted, the shared points go to the ones that stay. Their edge used to vanish from the wireframe, and quads extruded from it were lost at the next stroke. Projects saved in that state get the faces back as "Recovered" islands.
- Retopo and UV: Ctrl+Z does nothing while the button is held. In the middle of a Grab it threw points across the model.

## 2026-12-23 — Remesh (/) with a mask: the patch decides, clean mask edge
- The unmasked part alone decides between triangles and quads, so a patch comes back as what it was. The whole mesh used to decide, and once dyntopo had left both kinds side by side the answer had little to do with the patch.
- The mask edge is evened out before either kind is laid: it and three rows each side slide along the surface. It follows whole faces, so a pull turned it into long teeth that the new mesh was built against, and the triangle remesh had no blend there at all. Same switch as before (Masked remesh blends the seam).
- A triangle patch over twice as dense as the mesh typically is comes back at the typical size. It used to ask for its own density again, so a dense patch could only grow. Density paint keeps one finer.
- Crumpled pockets (surface pulled out and pushed back in) are cleared. The check against folding used to protect the knot.

## 2026-12-23 — Dyntopo: triangles on every mesh; quads become an experimental switch
- Dynamic topology lays triangles, on quad meshes too, where a message says so once. They keep up with any pull; the quads could take seconds, come out rough or be refused.
- Quads on quad meshes (experimental) in the settings menu brings the quads back, off by default and remembered. Its own options only show while it is on.
- Quad dyntopo, big pulls: folds are ironed out and each patch is judged on its own, so one bad spot no longer throws the whole lay away. A patch that would come out worse than the stroke left it stays as it was.
- Triangle dyntopo: a side squeezed to no length no longer leaves points without a position, and two points on the edge of the stroke that are already joined outside it aren't joined a second time.

## 2026-12-23 — Pose brush: a soft bend reaches out to the lever
- Below half Hardness the bend spreads along the limb, at 0 all the way to the lever, so a long leg or a tail curves. It used to stop a little past the joint, which left a leg solid red from the knee down.
- With mirror on, the skin where both hinges reach (between two legs) is shared by how much each holds. It used to be halved along a line, which tore on a big swing.

## 2026-12-23 — Remesh (/): at once, tris or quads as the mesh is; quad layouts without swirls
- `/` has no dialog any more: a triangle mesh gets fresh triangles, a quad mesh fresh quads, at the density it had. Ctrl+Z reverts it. It asks first only when something would be lost (lower levels, a UV unwrap, openings) or the wait would be long.
- With a mask, only the unmasked part is remeshed, triangle meshes included; they used to get quads there. It keeps its own density, with stretched faces counted by their width, so a coarse body masked at a dense neck stays coarse.
- Tiny leftovers of mask inside that part (specks, slivers between strokes) are remeshed too, and the message says how many. Bigger islands stay.
- Without a mask it is the SDF remesh with nothing to set, on the active mesh alone. Open, paper-thin and density-painted triangle meshes are remeshed on their own surface instead, so openings stay open and the density paint is followed.
- Mirror copies only when the two sides match. If they differ, both are kept; `/` used to copy one side over the other.
- Masked quads: areas with small islands, odd corners or uneven mask edges now get a full layout. One patch that didn't fit used to throw the whole layout out for a much coarser fill. When nothing fits, the mesh is left alone and the message says so.
- Masked quads: the blend across the mask edge no longer leaves quads folded over each other where a careful pass can avoid it.
- Quad Patch Layout, masked and whole (J too): the relax goes on until the quads settle, with a time limit for slow graphics cards. A fixed number of rounds stopped too early on wide flat areas and left the rows swirling round the poles.

## 2026-12-23 — SDF remesh: no more flipped faces on thin tips
- Tips thinner than a voxel (spikes, pulled horns) came out with some faces inside out, and a masked remesh then refused the mesh. Each triangle was turned by the field's slope, which has no clear direction there. All faces now follow one winding, so neighbours always agree.
- Loose specks such a tip leaves behind, with no body left to see or sculpt, are dropped.
- The message counts flipped edges, and a result with any no longer calls itself watertight.

## 2026-12-23 — Pose brush: shows what will move; an ear no longer takes the skull along
- With a hinge up, the skin is coloured by how much of the swing it takes: red follows the lever all the way, through orange and yellow to blue, and plain skin stays. The swing uses exactly the weights shown. Hold Shift for the plain model.
- Where the hinge can't part the limb from the body by itself (an ear, a fin, an arm against the side), the hold now spreads over the skin from the drawn line, never past the hinge. It used to open out as a cone past the lever, so pulling an ear took a disc of the head with it.
- Size is how far that hold reaches, Strength how much of it holds fully before it fades. Neither did anything for such a limb before. One that stands clear still comes along whole at any setting.
- Spacing, which Pose never used, is Show weights there (same key): how strongly the colours show, down to none. It is saved under its own name, so an old spacing doesn't hide them.
- The handles sit no deeper than half the line's length. An ear drawn from the side used to get its joint in the middle of the head.

## 2026-12-22 — SDF dialog: Quality row, Fast by default; greyed-out rows look it; Patch Layout leaves Experimental
- Patch Layout's Speed row is now Quality: High or Fast, each tip naming what it trades. Fast is the starting pick, since the pass it skips bought only a few percent more quads and no evener sizes. A saved pick is kept.
- Switched-off rows in the dialog (Rings and Quality off Patch Layout, Levels after on it) fade like any disabled control. They used to look live, their pick still lit. Hovering a greyed Rings or Quality button says it needs (Quads) Patch Layout.
- (Quads) Patch Layout drops its Experimental tag. The manual gains the Rings (Q) and Quality (F) keys.

## 2026-12-22 — SDF remesh: Fast option for Patch Layout; waits for a dyntopo re-lay
- SDF dialog, Patch Layout: a Speed row (F) picks Full or Fast. Fast skips the second size-fit pass, which only brings the quad count up to what the resolution asks for: a big remesh takes clearly less time for slightly fewer quads, sizes as even. Full stays the default, and the pick is remembered.
- An SDF remesh asked for while dyntopo is still re-laying the last stroke waits for it, as a remesh already did, with its progress window up meanwhile. The re-lay used to be thrown away.

## 2026-12-22 — A click on another mesh during a dyntopo re-lay waits for it
- Sculpt and Paint: a click on another selected mesh while dyntopo is still re-laying the last stroke is kept, and the switch follows once it's written back, with a message saying so. It used to be ignored, so the first click often did nothing on slower machines. A drag meanwhile orbits and drops it.

## 2026-12-22 — Session recordings keep SDF remesh results
- A recording keeps each SDF remesh's result (up to 12M tris), and a replay loads it in place of its own. The remesh can't be computed twice the same, so replays used to come out a few thousand verts off there and every stroke after it landed elsewhere. Older recordings still recompute.

## 2026-12-21 — Meshes dock: dot, range select; switching meshes leaves no dab
- Sculpt and Paint: a press on another selected mesh only makes it the active one. It used to go on as a stroke or fill, so every switch left a mark. The colour picker still picks on that press; Retopo and UV are unchanged.
- The active mesh's row has a dot in the interface colour instead of a greyed-out eye. It pulses to black and back, only on frames drawn anyway, and settles at full colour before the app goes idle.
- Shift+click on a row selects from the active mesh to it, hidden meshes left out. Ctrl+A with the pointer over the dock selects every mesh, or deselects; elsewhere in Sculpt it still clears the mask.
- Two quick Ctrl or Shift clicks on a row no longer start a rename.
- Pose brush: right-click anywhere with a hinge up opens a menu with Delete, which clears the hinge like the Delete key.
- The Paint button's droplet is an outline in the full colour wheel. Its colours turn once round when Paint is entered or left, and stay still otherwise, so the app still goes idle.
- The paint Layers window's title names the active mesh ("Layers - Neck"); a name too long for it is cut, whole in its tooltip.
- Shift+F frames every visible mesh, centred and fitted, from the current angle. Ctrl+F steps back out by the same amount F steps in, as far as that full view. Both can be rebound.
- Two quick Shift shortcuts no longer lock Smooth: a double tap of Shift counts only with no other key pressed in between.
- Ctrl+Tab makes the next mesh down the Meshes list the active one, Ctrl+Shift+Tab the one above, hidden ones skipped, in every mode but Insert; a toast names it. Both can be rebound. Ctrl+Tab used to toggle fullscreen and open the UI library's own panel switcher, now off.
- Two quick Ctrl shortcuts no longer lock Subtract, the same rule as Shift.

## 2026-12-20 — Retopo weld reach capped on screen; Object mode select toggles
- Grab and Smooth weld a moved edge point to another edge only within 10 pixels on screen as well as 0.4 of its edge: zoomed in, the edge share alone reached across gaps left on purpose.
- Object mode: Ctrl+A with every mesh already selected deselects them all; Ctrl+I inverts the selection.

## 2026-12-20 — Retopo: islands keep to themselves, Grab follows the surface
- The editing tools reach only selected islands: Grab no longer welds onto an unselected island's edge, Smooth, Erase, Mask, Cut, path and loop picks pass over them, and lines don't start or end on them. Two islands touch only when both are selected or merged.
- A press on an unselected island only selects it (Ctrl adds it), whatever the tool; the next press works on it. Not while a line, grid, wand menu, Points picks or contour counts are half made.
- Grab puts each point where the sculpt is under its new spot on screen, so points follow the surface into dips and over creases instead of hopping to the nearest rim; off the model or onto another part it falls back to the nearest point.
- The debug log records toasts and undo/redo, so a tool that refused can be told from a missed press.

## 2026-12-20 — Partial quad retopo: Symmetric, and the mask's outline kept
- The panel has a Symmetric toggle: mirror on for this tool, and a part across the middle comes out exactly mirrored, joined down the middle on shared points.
- A part across the middle is laid whole on a mirrored copy (its one side joined to its reflection), so the layout lays from the middle out; laying a half alone ringed its edge and pinched rows where the middle met the rim.
- After the lay only one side is kept and Retopo mirrors it: faces across the middle are cut there, faces that are their own mirror image stay whole.
- The quads' edge follows the mask's outline: it is placed on the outline before the lay, a point on each sharp corner (where the layout puts its edge poles), and only slides along it in the finish. A lay that comes out far too dense this way is redone on the plain edge.
- A mirrored grid fallback takes its corners from the outline's sharpest corners (a band's ends), else a quarter in from the middle.
- Fixed: a finished partial retopo or dyntopo pen-up waited for the next mouse move when the window had gone idle; a finished background job now wakes the frame loop.
- Fixed: the 32-bit web build didn't compile (a test bench used threads).

## 2026-12-19 — Partial quad retopo
- Retopo's rail has a Partial quad retopo button: it drops into Sculpt with the Mask brush, and a panel floats beside the masked part's box with Quad size, Make quads, Clear mask and Cancel. Make quads lays the masked part as quads and adds them to Retopo as a new island; the sculpt itself never changes. Leaving Sculpt ends the tool.
- How: on a copy, the masked area is first coarsened to the quad size with the tri remesher's rules, so its edge becomes a clean loop at that spacing; the Patch Layout lays it; the edge is evened out and every point snapped back onto the real sculpt. Without the coarsening the quads come out as dense as the sculpt, one per edge of the mask's rim.
- Quad size is a share of the model's size, so patches made at the same setting match.
- One Ctrl+Z in Retopo takes the island back. The work runs off the main thread (the web: the layout's fiber).
- Each separate part of the selection is laid on its own, with its own retries; one stubborn part no longer drags the rest through a worse layout. With mirror on, every part that stays on one side is laid there and twinned vertex for vertex, so both legs come out alike; a part across the middle is laid whole.
- A band (a limb between two parts left unmasked) is laid as rings round the limb and columns along it: both rims walked and given one column every 360/N degrees round the limb's axis, so columns run straight however slanted a rim is, rows filled between, every quad facing out from the limb. Small holes in the mask (a missed dab) are covered over; specks of mask smaller than a quad are left out.
- Other shapes the layout can't lay at first are retried at slightly different quad sizes, and only then with the rim mended. Leftover triangles pair into quads or get a point on the open edge.
- The finish relaxes points along the surface and snaps them back, a few rounds, so coarse quads wrapped round a curve come out even without shrinking it.

## 2026-12-19 — Tri dyntopo
- Dyntopo now works on triangle meshes too: at pen-up, the triangles a stroke stretched are remeshed in place with the remesher's rules (split, collapse, flip, slide and snap back onto the sculpt), on the stroke's patch alone, sewn back edge for edge into the untouched rest. Quad meshes keep quad dyntopo; the mesh decides.
- Each vertex remembers its edge length from before any stroke, so Mid only re-tiles what stretched, at the density the mesh already had, and leaves a stroke's crown alone; High adds detail as you brush, up to about 1.5x finer; Low only steps in past about 2x stretch. A stroke never coarsens what it didn't squeeze.
- One Ctrl+Z takes the stroke and its new triangles together. Masked triangles never change; Smooth strokes skip it.
- The collapse-levels prompt offers itself on triangle meshes as well, and dyntopo's messages say "Dyntopo" rather than "Quad dyntopo".

## 2026-12-19 — Button colours
- Burger menu > Appearance (Modern skin) has a row of nine button colours: Violet (the default), Aegean, Azure, Teal, Mint, Emerald, Orange, Rose, Orchid. The pick tints buttons, toggles, sliders, tabs and checkmarks, and is saved with the settings.

## 2026-12-19 — File menu: Open, Save As, Save numbered copy
- The filename menu top left now lists Open, Save, Save As and Save numbered copy, each with its shortcut, instead of Save alone with Ctrl held for Save As.

## 2026-12-19 — Dyntopo: a nudge to mirror-remesh lopsided meshes
- With Mirror on, a dyntopo stroke on a mesh whose halves don't line up (under 70% of the laid points have a twin) says so once per mesh: remesh with M to even them, because mirrored dyntopo lays each side differently otherwise.

## 2026-12-19 — Paint: colour decals
- A colour image loaded as a brush alpha becomes a decal: the paint brush stamps its own colours, its transparency soft (0 to 1), its shape. Grey images stay plain alphas.
- It projects straight from the camera, as the see-through copy riding the cursor shows; the longer side spans the brush and the aspect is kept. Shift+Q / E turn it 5 degrees.
- A toast bottom centre names it while it's on the brush; an image with no transparency gets a row of alphas there to cut its shape.
- Stamps are plain layer paint (undo, save, mirror, Stipple all as usual), as sharp as the mesh is dense. Decal swatches show their colours.

## 2026-12-19 — Inserted boxes mirror cleanly
- The Box split every square face on the same diagonal, so its left half wasn't the mirror of its right: two thirds of its triangles had no mirror twin, which mirrored strokes after subdividing trip over. Each face now takes the diagonal through its corner furthest from the middle, which its twin shares; the Pyramid, built from the Box, comes along. Boxes already in a scene are unchanged.

## 2026-12-19 — Paint keys: Q / E step alphas, X swaps colours, no Mirror key
- In Paint mode Q / E step the brush alpha, as in Sculpt (not for the bucket, picker or Blend, which have no stamp); swapping the two colours moved to X, a Paint-only shortcut.
- Mirror has no shortcut any more, in any mode: the top bar's button is the way. The key card, the hints and the manual follow.
- The shortcut table is checked at build time to list every action in order.

## 2026-12-19 — Paint layers: six more blend modes
- Screen, Overlay, Soft Light, Add, Darken and Lighten join Normal and Multiply, in the same formulas on the CPU (bake, export) and in both composite shaders, so the viewport and the export agree. Appended, so saved files keep their modes.
- The mouse wheel over the closed mode box steps through the modes and applies each one; the panel doesn't scroll and the view doesn't zoom.

## 2026-12-19 — Insert: Torus and Pyramid
- Two new shapes in Object mode's Insert picker: a torus lying flat (tube 0.4 of the ring) and a square pyramid cut off near the top in a small flat tip (6% of the base), so every face stays a quad.
- Both are mirror-symmetric down to the triangle: the pyramid re-splits its quads so each one's diagonal mirrors its twin's (a fixed diagonal on every quad mirrors to the other one).
- New icons; Q / E steps through all five shapes; the Y2K skin's shape row grows to fit.

## 2026-12-19 — Speed falloff lands softly at the stroke start
- A mouse stroke opened at full strength and width: the hand is slowest right at the press, so the speed term read it as full. Now a stroke starts as if the hand were already moving fast, an imagined speed that fades to nothing over its first 0.7 s, and the speed term takes the faster of it and the real one.
- The start tapers by the same rules as a fast end: lighter, a little feathered, a little thinner (never under 80% width). Only with Speed falloff on and no real pressure; Move, Limb, Pose and Stipple are left out as before.
- Clay's dab is a flat-topped slab, so a lighter one stays just as wide; its start narrows harder (to ~57% width), its fast end as before.

## 2026-12-19 — Left rail wraps, Tool Options pinned, Dyntopo on the top bar
- The Tool Options panel stays pinned bottom left under the rail at any window size; it used to jump beside the rail when the rail didn't fit above it.
- The sculpt and paint rails stop above that panel; brushes that don't fit go to a small second column on the rail's right, bottom-aligned, each beside a first-column button. The alpha tab moves out to that column's edge where the two meet.
- Limb moved to the bottom of the sculpt rail, under Mask.
- Dynamic topology moved from the Tool Options panel to the top bar, between Subdivision up and SDF merge: a click switches it, hovering drops its detail as Low / Mid / High, in front of every dock. The panel is now one height for every brush, so the rail's wrap no longer shifts with the brush.
- The subdivision stepper is a plain - and + around a narrower "SubDiv / L2/5" readout; the tri count stays in the status panel.
- New icons for Dynamic topology and SDF merge (a box welded to a ball), and the SDF merge dialog's buttons are centred.
- Vector icons drop repeated points inside a path: a line ending where an arc begins made a zero-length segment that flickered as the docks' springs moved.

## 2026-12-19 — Copy / paste meshes from the Meshes dock
- Right-click a mesh's row: Copy, Paste, Duplicate. The pasted mesh lands on top of its source, active and selected; Ctrl+Z takes it back out.
- Copy takes a lean snapshot (a mesh with levels keeps only its stack), so it survives sculpting or deleting the source and File > Open: meshes travel between projects.
- Levels, mask, paint layers and the retopo come along; the bake and the undo history don't.
- Pastes are named `X copy`, then `X copy 01`, `02`…; copying a copy continues the same series.
- `load_entities`' per-mesh rebuild is now `Scene::build_entity_`, shared by load and paste.

## 2026-12-19 — Fold repair for saved models (dev switch)
- Models saved before the fold guard still carry folded fans. New `FoldRepair` (fold_repair.cpp) applies the fold guard's rule offline to a whole file: folded verts and their ring relax toward their neighbours, nothing else moves.
- Models with levels are repaired level by level from the base up; each fix goes into that level's base positions or detail layer, so the levels above rebuild from the repaired surface.
- Dev hook only: `CHISEL_AUTO_UNFOLD=<new file>` loads, repairs, saves to the new file and quits; the input is never overwritten.

## 2026-12-18 — Inflate swells the form, keeps the detail
- Inflate pushed every vertex along its own normal, so small detail was blown apart and a groove's walls were pushed into each other.
- Each dab now fits a sphere to the surface under the whole brush (pen-down screen snapshot, no GPU readback) and pushes out from its centre; neighbouring verts move nearly in parallel, so detail rides along while the area grows. Flat ground pushes nearly straight; a thin limb fattens all round; where the push would turn against a vertex's own surface it keeps its own normal.
- `CHISEL_INFLATE_FORM=0` brings back the old inflate.

## 2026-12-18 — Fold guard at pen-up
- A stroke that pushes the walls of a groove through each other (crease, then inflate on top) left vertices whose fans folded over themselves; their normals are noise, so the detail stored against them came back as spikes on the next level rebuild.
- At pen-up, before the stroke is stored in the levels, the vertices it touched are checked with the same fold test as the load check; folded ones and their neighbours relax toward their surroundings over 16 short GPU passes. Healthy creases don't trip it, and the fix is part of the stroke's undo.
- Console: `[fold-guard] N folded vert(s) relaxed; still folded per pass: …`. `CHISEL_FOLD_GUARD=0` turns it off.

## 2026-12-18 — SDF subtract carves with touching meshes only; Patch Layout's mirror test no longer stalls
- Subtract used every unselected mesh as a cutter, so a far-away sculpt was still splatted, indexed and searched for paint; now only the unselected meshes whose box reaches the selection's carve, and the prompt reads "Subtract N touching".
- Patch Layout's mirror test searched for each vertex's twin with no distance limit and scanned whole cubes per step; on a model that isn't mirror-symmetric (a belt off one side) every search crossed the grid. It now stops at the symmetry threshold and scans only each step's shell; layouts come out identical.
- A belt carved from a body: 100 s -> 1.9 s.

## 2026-12-18 — Scaling a mesh with levels scales its detail too
- Scaling in Object mode used to resize the surface and the base but not the detail stored on the subdivision levels, so the next rebuild (a level change, or reopening the file) put the detail back at the old size; deep creases folded through themselves into spikes.
- Every level's detail now takes the scale when the drag ends, and undo/redo take it back; older strokes and level snapshots in the undo history follow too.
- Console: `[xform] mesh N: detail on K level(s) resized by F`.

## 2026-12-18 — Replays follow the recorded group hops
- A recording now keeps which mesh each press on a group member hopped to (or that it didn't); a replay takes that instead of picking again, so a press near the edge between two meshes can't send the rest of the replay into the wrong mesh.
- Recordings made before this pick again, as they always did.

## 2026-12-16 — Fill bucket mirrors
- With Mirror X on, a bucket fill also floods the matching spot across the mirror, so separate parts like the two hands fill together; gradients and patterns come out mirrored.
- The other side is found by position, not by vertex pairs, so remeshed or slightly lopsided parts still match: anywhere inside the brush ring's reach counts.
- Both halves go into one undo step, and repeat clicks keep growing both.

## 2026-12-16 — Paint colour square: centred on the cursor, recent colours
- Right-click in Paint opens the colour square with its centre under the cursor, so any colour is a short move away (both skins).
- A row of the last 7 colours painted or filled with sits under the square, newest first; click one to paint with it again. Saved with the settings.
- The square no longer flips to the wheel when right-clicked a second time: ImGui's mode menu on the picker is off and the square is pinned.

## 2026-12-16 — Multi-selection works in Sculpt, Paint, Retopo and UV
- The Object-mode selection now survives the switch to Sculpt/Paint (it used to shrink to the active mesh), so a Ctrl+clicked set stays lit as a group.
- A press on another selected mesh makes it the active one and the stroke, fill or colour pick goes on there; every mesh keeps its own subdivision levels, paint layers, retopo and undo.
- Ctrl+Z in Sculpt/Paint takes back the newest stroke across the group, switching to its mesh first; redo follows the same order back.
- The press only draws the scene's pick pass when the cursor is inside another member's screen outline, so presses on the active mesh cost nothing extra.
- Select tool tooltip: "Ctrl + click for multiple selection, drag moves, right-drag scales, Q / E turn".

## 2026-12-15 — Quad dyntopo lays in the background (native)
- The pen-up re-lay runs on its own thread, so the window keeps drawing and orbiting while it works; Windows no longer greys the window out as "Not Responding" during a long traced lay.
- Strokes, undo, level switches and remeshes wait for the lay, as in the browser; a stroke started meanwhile begins once the lay is written back.
- The 300 ms pen-up limit no longer applies on native: it only bounded the freeze, and a lay that outruns it is now kept instead of dropped.

## 2026-12-15 — `~` console: mouse wheel and text selection (native)
- The wheel over the console scrolls its text instead of zooming the camera; touchpad scrolling works too. PgUp/PgDn still work.
- Click and drag selects text, and letting go copies it to the clipboard ("copied to clipboard" shows at the bottom). Dragging past the panel's top or bottom edge scrolls along. A click on the console never starts a stroke underneath.

## 2026-12-14 — Quad dyntopo: pinched cut-out rims filled
- A stroke whose re-lay cut-out touched itself at one corner (a figure 8) was refused outright, leaving a crease's crushed quads raw; the faces round each touch point now join the cut-out's outer ring and the lay goes ahead.

## 2026-12-14 — Quad dyntopo lays with the remesher; masked remesh blends its seam
- Quad dyntopo can re-lay a stretched area with the quad remesher's traced layout, any shape, poles included ("Lay with the remesher", native GL app). Areas too big for it at pen-up, or that it can't lay, get one patch as before.
- The re-lay follows the directions of the quads the stroke stretched ("Keep the old flow"), so loops and rings carry through; masked remesh can do the same (off by default).
- After every re-lay the new quads, the seam and three fading rings of untouched quads are relaxed back onto the sculpted surface, so the seam doesn't bunch.
- Masked remesh relaxes its seam three fading rings into the masked side (positions only, on by default), so the new grid meets the kept rows evenly.
- A re-lay that comes out with a hole, or a traced patch that would fold a quad onto a kept one at a notch of the border, is thrown away; the stroke stays as sculpted.
- The ragged edge of a stretched area is evened out before it is re-laid, and small layout solves skip their polish passes, shortening the pen-up pause.
- Subdividing a model up again after collapsing its levels asks about collapsing again instead of refusing quad dyntopo.
- The debug log is read by its own thread: a pen-up that printed more than the log pipe holds froze the app for good.
- Quad dyntopo's traced re-lay no longer retries a piece whose patches break a rule; the retries rarely helped and could stretch a pen-up to seconds.
- The browser gets the traced re-lay too: it runs a slice between frames, so the page keeps drawing and orbiting; only its row counts use the GPU, the rest runs on the CPU to save round trips. A stroke started meanwhile begins once the re-lay lands.
- Quad dyntopo also re-lays quads a stroke squeezed into slivers (the inside of a curved crease, a valley between two lobes), at the size of the quads around them.
- A re-lay piece whose quads would stay folded after the seam relax is left as the stroke left it and the rest is laid again; the one-patch fallback checks for a quad folded onto a kept one at a notch, as the traced lay does.
- The wireframe no longer turns thick after subdividing a dyntopo mesh: dyntopo's spare vertex slots came out of a level-up with no position, which zeroed the model size the line width is read from. Collapsing the levels now gives those slots a position.
- The manual's Symmetry section explains how the two halves' quads drift apart under mirrored dyntopo, and that a mirror-remesh sets them even again.

## 2026-12-14 — Dialog keyboard pick, Ctrl+Save = Save As, tooltip delay
- Dialogs (Quit, Reset, Remesh, Merge and the rest, every skin but Classic) outline one answer button: Left / Right move the outline, Enter presses it; it starts on the default and follows the mouse.
- Ctrl held on any Save button or File > Save opens Save As; their hover notes say so.
- Tooltips wait 0.45 s before popping, and show at once while sweeping from one to the next.

## 2026-12-10 — Quad dyntopo: pen-up time limit; Windows build fixed
- The pen-up re-lay stops at 300 ms and leaves the stroke as sculpted, instead of freezing the app for over a second on a model full of poles; retries share the same limit, and no chop wave starts that would end past it. Dev: `CHISEL_QDT_BUDGET=ms` (0 = no limit).
- The rectangle checks build the cut-out's quad grid once per stroke instead of once per piece, which was most of the pen-up time.
- Windows build: portable bit count in quad dyntopo (MSVC has no `__builtin_popcount`).

## 2026-12-09 — Quad dyntopo: band lay along a stroke (experiment, off)
- Dev only, off by default (`CHISEL_QDT_BAND=1`): a crease that is a line gets a band laid along it, its rows following the curve, instead of a rectangle of the grid; the band's stair-stepped long sides are evened out at the rim, short or awkward strokes fall back to the rectangle lay. Parked: rim teeth and curled ends still rough.

## 2026-12-09 — Quad dyntopo: re-lays are kept, however they come out
- The pen-up re-lay is no longer thrown away when many of its quads come out stretched or leaning, and no longer skipped when the stroke left the area badly stretched: laid anyway, it still beats the stroke's own quads, and creases get rows that run along the trench. Lays still stop on structural failures (pinched rims, poles in the way). Dev: `CHISEL_QDT_BAD=0.2` and `CHISEL_QDT_SKIP_BAD=0.4` bring the old checks back.

## 2026-12-09 — Quad dyntopo: no pen-up stall on hopeless re-lays
- A stroke that left more than 40% of the quads it would re-lay already bad skips the lay outright: lays that bad were always refused, and a big Move pull spent most of a second laying thousands of quads only to throw them away. Dev: `CHISEL_QDT_SKIP_BAD=x` sets the share (0 = always try).
- The second try for a refused lay runs only after a lay that was chopped into blocks: an unchopped one was being laid twice, the same way.
- The re-lay log says what share of the quads to re-lay the stroke left bad.

## 2026-12-08 — Quad dyntopo: Π joins for finer lays, refused lays leave the stroke alone
- A lay finer than the quads around it steps up in density at its rim: a second ring just inside the border where one quad meets two through a fan quad (a Π join), spread evenly along each side and kept off the corners, with facing sides given the same number so the middle is one plain finer grid. Before, the extra quads came from rings inside the patch whose poles all stacked at its corners. Dev: `CHISEL_LOCAL_NOJOINS=1` brings the rings back.
- The Dynamic topology meter goes finer again: 100% = half the size of the quads around the stroke.
- With the re-lay on, a stroke whose lay is refused (or that stretched nothing far enough) is left as sculpted: the square-up no longer runs on its own and slides the stretched quads about. Dev: `CHISEL_QDT_SQUARE_UNLAID=1` squares up anyway.

## 2026-12-08 — Quad dyntopo: detail slider, slanted stretches; replays fast and past the save dialog
- A Dynamic topology meter in the brush panel, for the brushes that change the shape: 0 turns quad dyntopo off, above 0 turns it on and sets how big the re-laid quads are against the quads around the stroke (100% = the same size, lower = fewer, bigger quads). The same setting shows as "re-laid quads ×" under Re-lay pulled areas.
- Finer than the quads around the stroke is held back for now: the rings that would add the extra quads stack poles at the lay's corners, and most such lays came out too bad to keep.
- A quad stretched along its diagonal counts as stretched: its four sides stay equal, so the side test alone missed the slanted bands a pull leaves on a neck.
- The re-lay log says how bad the stroke had left the area next to how bad the lay came out. Dev: `CHISEL_QDT_BETTER=x` keeps a lay whose bad share is at most x times the stroke's own; off by default, as such lays swirl against the grid around them.
- Replays run as fast as frames go: they no longer wait out the idle pauses or the screen's refresh.
- A replay sees files as the session did: ones made after the session started stay out of the save dialog's list and its overwrite check until the replay saves them, so a save no longer stops on an "overwrite?" the session never saw.
- Dev: `CHISEL_REPLAY_VIDEO_ALL=1` writes the video from launch, not from the Record mark.

## 2026-12-08 — Quad dyntopo: graded re-lay edges, second try for refused lays
- A re-laid area's quads grade from the size of the quads around it to their own over a few rows, instead of the rows along its edge coming out squeezed.
- A re-lay laid in blocks that the bad-lay check throws away is tried once more as one piece, and kept if that passes: small blocks on Clay walls came out sheared where the whole piece is clean.
- Corner turns (border rows turning at each corner, a smaller grid in the middle) are built but off: `CHISEL_LOCAL_TURNS=1` (dev).
- Dev: `CHISEL_QDT_SIZE` sets the laid quads' size against the quads around them; `CHISEL_LOCAL_SIZED=N` sets how many rows the grading takes (0 = off).

## 2026-12-08 — Quad dyntopo: no L-shaped re-lays
- Two stretched pieces whose rectangles overlap into an L or a T are no longer laid as one block (one grid in an L came out twice as dense and folded under itself): the bigger piece is laid, the other waits for a later stroke.
- Dev: `CHISEL_QDT_DUMP_BAD=1` keeps only the dumps of strokes whose re-lay was refused, numbered without the 16-stroke wrap; `CHISEL_QDT_DUMP_RANGE=A-B` keeps strokes A..B as well. With `CHISEL_REPLAY_SET` a recorded session gives back its bad strokes.

## 2026-12-07 — Session recorder: replay to video (dev)
- `CHISEL_REPLAY_VIDEO=<file.mp4>` writes a replay's frames from the Record mark on as a 30 fps video through ffmpeg (native GL build), on the recorded clock; pauses are held to 2 s.
- `CHISEL_REPLAY_PACE=2` plays at recorded speed from launch, not only from the Record mark.

## 2026-12-07 — Quad dyntopo: re-lay Clay walls and crossings, refuse bad lays
- Horn-tip handling only for a stroke that pulled something out: a ridge crossing earlier ridges no longer drags the quads into a knot where they meet.
- Quads drawn out one way and squeezed the other count as stretched, not only ones whose area grew.
- Quads grown too big or too long next to the ones around the stroke get re-laid even when no single stroke stretched them far: Clay builds a wall a little at a time.
- The pre-lay smoothing runs for pulls only; on ridges and Clay walls it sanded the creases away.
- A re-lay with over a fifth of its quads bad is thrown away and the stroke kept as sculpted, instead of folding under itself.
- The stroke dump loader reads dumps from before a setting was added.

## 2026-12-07 — Quad dyntopo: Smooth leaves topology alone, coarser re-lay
- Smooth strokes (Shift or the Smooth brush) no longer re-lay: smoothing evens quads out, the re-lay read that as stretch and laid the area again finer each time.
- New quads in a re-laid area fill at 1.2x the size of the quads around them: fewer to sculpt and cheaper to run.

## 2026-12-07 — Quad dyntopo: stroke dump (dev)
- `CHISEL_QDT_DUMP=prefix` saves each quad dyntopo pen-up's input (the last 16) so a real stroke can be replayed offline in the dyntopo test harness.

## 2026-12-07 — Quad dyntopo: collapse levels prompt
- The first stroke with quad dyntopo on a quad mesh that has subdivision levels asks to collapse them instead of refusing: Y keeps the level on screen as the mesh and drops the others, then quad dyntopo works on it. That stroke is dropped.
- Undo reaches a rescue copy that keeps the levels. Cancel keeps them and isn't asked again for that mesh until quad dyntopo is switched off and on.

## 2026-12-07 — Session recorder (special projects, native Linux)
- File > Record / Stop recording / Play back last recording, shown with `CHISEL_SPECIAL=1` (the debug launcher sets it).
- Input is kept in memory from launch; Record marks where the part to keep starts and Stop writes the session to `~/.local/share/chisel/recordings/<date_time>/`: the input as text, copies of the files opened, and the scene at Stop. A crash while recording still writes it.
- `CHISEL_REPLAY=<folder>` plays it back exactly: mouse, keys, pen and its pressure, clock, settings, the File menu's lists, and when background jobs (SDF layout, masked remesh) finished. Each change of the scene is checked against the recording and the first difference printed as `[replay] DIVERGED`.
- A replay writes nothing outside its own `replay-out/` folder. `CHISEL_REPLAY_PACE=1` plays at recorded speed, `CHISEL_REPLAY_SAVE` / `_QUIT` save the end scene and close, `CHISEL_REPLAY_SET="NAME=value,..."` replays with dev switches flipped.
- Works by routing GLFW's input calls through the recorder at link time; Windows and the web build don't have it.

## 2026-12-07 — Quad dyntopo: chop at poles; re-lay on by default, row cuts parked
- A stretched piece no single rectangle fits (a long, slanted or across-pole stroke) is chopped along grid lines out of the poles into blocks, each laid as its own patch. Blocks are laid in waves; touching ones never in the same wave.
- Where two blocks meet, the shared edge is split back toward its size before the stroke, its new points on a curve through the neighbours, so the seam follows the sculpt.
- Mirror on: a chopped piece's twin gets the same blocks, mirrored, and they come out symmetric.
- "Re-lay pulled areas" is on by default and no longer marked experimental.
- The row cuts are parked: a spot the re-lay can't lay stays stretched instead of cut, and the "cut at x stretch" slider is hidden. Dev: `CHISEL_QDT_CUTS=1` brings them back.
- Dev: `CHISEL_QDT_CHOP=0` (no chop), `CHISEL_QDT_RELAY=0/1`, `CHISEL_CHOP_DEBUG=1` (the split tree and walls).

## 2026-12-07 — Quad dyntopo: re-lay pulled areas (experimental)
- New "Re-lay pulled areas (experimental)" checkbox under Quad dyntopo: at pen-up, the quads a stroke stretched are grown to a rectangle of the grid around them and laid again as one clean patch, instead of cut. Where no rectangle fits (a pole in the way), those quads are cut as before; a failed lay leaves the mesh untouched and the cuts run.
- A pulled horn gets rows of loops round it, spaced evenly along its length, and ends on a flat quad facing the pull instead of a spike.
- A Draw ridge counts its crown too, so a short ridge comes back as one patch with a pole only at each corner.
- Mirror on: twin pieces are laid once and copied across.
- Local Patch Layout gained tip detection, the rectangle picker and the horn rows; `chisel-layout ... --rect N` picks the rectangle.
- Dev: `CHISEL_AUTO_QDT=relay`, `CHISEL_QDT_MARGIN`, `CHISEL_LOCAL_TIP`, `CHISEL_LOCAL_NOCAP`, `CHISEL_LOCAL_NOPULL`, `CHISEL_LOCAL_NOHORN`, `CHISEL_LOCAL_STACKS`.

## 2026-12-06 — Masked Remesh: mirror, web, Detail; quads survive subdivision
- Mirror on: an unmasked area with an unmasked twin across the middle is laid on both sides, the better one kept and copied over, so the two sides match vertex for vertex. An area whose twin is masked is laid on its side only, and the notice says so.
- The web build now traces each unmasked area too, like desktop GL, a slice at a time between frames so the window keeps drawing.
- The remesh Detail slider sets how dense the re-laid part comes out.
- Subdividing a quad mesh keeps it in quads at every level: each quad becomes four. Saving at a higher level and stepping back down keeps the quads at the base too.
- Dev: `chisel-layout ... local --mirror 1`; a scripted masked remesh (`CHISEL_AUTO_REMESH`) honours `CHISEL_AUTO_QUIT` and `CHISEL_AUTO_SAVE`.

## 2026-12-06 — Masked Remesh lays quads (Local Patch Layout, test version)
- Remesh with a mask now re-lays only the unmasked part as quads and stitches it to the masked part exactly; masked faces and vertices never change (a `[local-layout-audit]` line checks it every run). Works on meshes with subdivision levels: they are wiped, with a rescue copy for undo, as the plain remesh does.
- A support loop runs along the mask edge, and the new quads are sized to the mask edge's own edges, packed in rings toward the middle.
- Desktop GL: each unmasked area is also traced like Quad Patch Layout (the area thickened into a closed slab, the mask edge a path the trace keeps), filled with the mask edge pinned; the result with fewer stretched quads and poles is kept. Rings (an unmasked belt between two masked parts) lay only this way, including belts whose two edges differ in length. WebGPU builds lay one patch per area and skip rings.
- A region whose surface is creased (a pull over too few polygons) is smoothed before laying, the mask edge held still.
- A speck of mask inside the unmasked area makes nothing lay there for now: wipe stray mask first.
- Dev: `chisel-layout MESH local --mask|--region`, `CHISEL_LOCAL_DUMP=prefix` saves the app's input, `CHISEL_LOCAL_PICK`, `CHISEL_LOCAL_IRON`, `CHISEL_LOCAL_RINGS`, `CHISEL_LOCAL_DEBUG`, `CHISEL_LOCAL_GRAPH`.

## 2026-12-06 — Quad dyntopo: row cuts
- Stretched quads are now cut a whole row at a time instead of one quad at a time, so a pull no longer leaves patches of mixed density.

## 2026-12-06 — Quad dyntopo: horn regrid (off by default), coarsen groundwork
- New "Rebuild pulled horns" checkbox under Quad dyntopo, off by default: a long pull's stretched quads are relaid as rings and columns ending in a cap, instead of cut. The plain cuts come out more even for now; the option stays for comparison.
- New vertices blend colour, mask and density from their parents by weight; vertices the regrid reuses get theirs back on undo.
- Coarsen groundwork (not in the UI): at pen-up, a strip of quads a Smooth stroke narrowed can be taken out, its two sides merged. Writing it back and undo are still to do.
- Dev: `CHISEL_AUTO_QUAD_PAIR`, `CHISEL_AUTO_QDT`, `CHISEL_AUTO_WIRE`, `CHISEL_AUTO_STROKE_LINE`, `CHISEL_QDT_REGRID_LEN` / `_GROW`.

## 2026-12-05 — Quad dyntopo (experimental, off by default); .chisel keeps quads
- New "Quad dyntopo (test)" checkbox under the remesh detail slider, with a "cut at" stretch slider. On a quad mesh (a Patch Layout result), a stroke that stretches quads past the bar gets them cut at pen-up, and only ever into quads. Cuts go across the direction that grew; odd ends are paired up by the cheapest run of extra cuts, and an end with no partner waits as a small fan for a later stroke to close. Not live during the stroke yet.
- Cuts are judged against each quad's neighbourhood density from before any stroke, and only where the area around it grew. Smoothing slides vertices without growing the surface, and judged quad by quad it popped pockets of fine quads.
- Square-up evens out the diamonds a pull makes where the grid runs diagonal to it: each quad is pulled toward the closest square of its own size, along the surface, before the cuts and after. It only touches quads the stroke made worse, and it runs threaded on the desktop. The cuts are judged on the shape as sculpted, not as squared, or the stretch it spreads over a bump's crown got cut there.
- Only the quads that changed are rewritten; undo keeps just those, and normals are recomputed around them. One Ctrl+Z takes the cuts and their stroke together.
- Refused, with a notice, on meshes with subdivision levels, UVs or paint layers, and on triangle meshes. Topological mirror is held to World Space while it is on.
- .chisel files keep which triangles pair up into quads (a new chunk, skipped by older versions). A Patch Layout result used to reload as plain triangles.

## 2026-12-05 — Patch Layout: air bubbles and floating specks no longer refuse the merge
- Before laying quads, the merged skin is split into its separate pieces. Air bubbles (sealed pockets inside the solid, left where a masked move or inflate pushed the skin through itself) face inward and are dropped; outside pieces under 0.5% of the surface are dropped as specks. A single leftover piece used to send the whole merge back to plain triangles, because the layout can't border a piece no path crosses. The merge notice says what was dropped; the plain fallback keeps every piece.

## 2026-12-05 — Patch Layout: less stretch from the size fit
- The size fit's later rounds correct the quad count only. Their per-patch size boosts evened quad sizes out, but a boosted patch's rows no longer matched its neighbours' along shared sides, and relax paid for it in stretch and shear bands. Quad sizes come out a little less even; shapes clearly better, with fewer poles. `CHISEL_FIT_BOOST=1` brings the boosts back (dev).

## 2026-12-05 — Patch Layout: no more swirls on dense merges, repair in seconds
- Relax gets more rounds the denser the merge (300 per 75k quads, up to 2400). Each round evens the grid out over a fixed number of quads, so a fixed 300 left dense merges half-relaxed: the leftover stretch and shear stood out as swirls wherever the layout happened to put them. Dense merges take longer; small ones are unchanged.
- The trace's repair no longer crawls on dense merges: candidate cuts are thinned to a spread-out sample, and broken patches are counted from the live layout instead of a full copy.
- A repair merge may no longer fuse two broken patches into one broken giant (it used to snowball and then force a full re-trace).
- A cut that leaves the same number of broken patches is kept when it takes sides off an over-sided one, so fewer patches reach the last-resort corner demotion that fills them twisted.

## 2026-12-05 — Patch Layout: Rings row, evener patches; Keep detail in the merge dialog
- Merge dialog, new Rings row (Q cycles, Patch Layout only): Fewest poles (as before), Balanced or Even. A closed ring of four-sided patches carries one row count all the way round, so where it is wide in one place and narrow in another its quads stretch and shear; Balanced and Even let such rings take a 3/5 pole pair, Even more readily. If pole pairs leave a model with no layout, it is laid the old way.
- The trace cuts three- and five-sided patches whose sides can't be filled honestly (a negative spoke) into pieces that can, keeping the cut whose worst piece comes out best.
- Keep detail moves into the merge dialog (On/Off, K key); same setting as the burger menu's Remesh keeps detail.
- Keep detail's snap: a vertex the snap left on the voxel surface borrows its snapped neighbours' move instead of staying a voxel's step below them (blocks and streaks on noses and lids once quads were laid over them).
- The layout log reports quad shape per fit round and for the kept layout: stretch and corner lean, plus the worst patches. Dev: `CHISEL_LAYOUT_COUNTS_DUMP`, `CHISEL_LAYOUT_SIDES`, `CHISEL_TRACE_BAL`, `CHISEL_RING_RATIO`, `CHISEL_MERGE_RINGS`.

## 2026-12-04 — Merge dialog: two patterns, tris or quads
- The Pattern list offers two: (Tris) Curvature Nudge, the default, and (Quads) Patch Layout - Experimental. Plain, 6-way and Graph paper measured no better than Curvature Nudge and are hidden with Flow and Quad flow; dev hooks still reach them.
- Levels after is greyed out on Patch Layout: Rebuild levels would remesh the quads into triangles. The L key and a saved pick skip it too.

## 2026-12-04 — Quad Patch Layout, out in the open (experimental); Flow line tool removed
- The merge dialog's Pattern list offers Quad Patch Layout to everyone, tagged experimental: some models it can't lay yet, and then the merge keeps its plain triangles. Flow and Quad flow stay parked behind special projects; the list, the G key and saved settings skip what's hidden.
- The Flow line tool (U) is gone: its brush, key, icon, overlay and the lines kept on meshes. Quad Patch Layout never used them. Flow and Quad flow still read lines from the `CHISEL_FLOW_LINES` dev hook.

## 2026-12-04 — Patch layout in the browser: smooth slices, faster
- Pause points wherever the layout ran long without one: the trace's candidate, repair and relabel loops, the flattening solver (a single giant patch could hold the page for seconds), the start-up and final mesh checks, and the GPU graph packing. No-ops natively; native output unchanged.
- The layout is pumped by tasks of its own instead of the frame: a slice continues via a posted message, a GPU readback wait via whichever comes first of a timer and the next frame. Tied to the frame, every readback cost a whole vsync.
- The web keeps drawing frames during the layout: Firefox hands back GPU readbacks on its frame tick, so idle frames slowed it down.

## 2026-12-04 — Patch layout runs in the browser
- The web build runs Patch layout's GPU stages on the app's own WebGPU device, from an emscripten fiber that runs in short slices; GPU readbacks inside it hand the browser its turn instead of sleeping. The page keeps drawing while it works.
- Same result as native on Chromium and Firefox, wasm32 and wasm64.
- The fiber's stack is carved 16-aligned: wasm32's malloc gives 8, and an 8-aligned stack silently corrupted aligned locals (printf digits, the GPU relax).
- A readback from inside the fiber gets its own staging buffer: the frame's readbacks run while it waits on its map.
- `chisel-layout` also builds on native WebGPU trees (headless wgpu-native device), matching the GL tool.
- Dev: `CHISEL_LAYOUT_CPU=bits` sends the field (1), loop searches (2) or relax (4) back to the CPU; `chisel-fiber-probe` (web, not built by default) tests fibers + readbacks.

## 2026-12-04 — Patch layout: tiny tunnels closed, broken traces retried
- Tunnels a voxel or two across (the merge bridging two surfaces that nearly touch) are cut out and capped before the trace, together with their mirror twins; real holes, straps and thin limbs are left alone. Only surfaces with handles pay for the search (gogginz 0.7 s, most nothing).
- A trace that still leaves a broken patch is traced again with other seeds or curvature pull (up to 5 tries), and the first clean one is kept.
- 33 app runs: the 30 that laid out are byte for byte the same, the 3 that failed now lay out. 30 grid nudges (dinohead, wolfie, shark) and 20 sculpts not tried before all lay out.

## 2026-12-04 — Patch layout without HiGHS (removed)
- The vendored HiGHS solver is gone: the GPU count solver does the row counts alone. Where HiGHS used to prove "no answer" before the next try (mirrored -> unmirrored, then 3/5 pairs), the same ladder now runs on the GPU's word; that word was already a proof in every case seen (an arc no wire reaches can't change).
- 33 app runs (30 sculpts, R128, mirror on and off) give byte for byte the same result as the HiGHS build, same times: 30 laid out, 3 failed the trace in both. Orc and goggs on the command line too. The native app shrinks 15.9 -> 8.8 MB; 655 files leave the repo.
- Gone with it: the old graph layout's own corner pick and corner repair (both HiGHS solves), sliver merging, the DIAG block and their settings; `CHISEL_PATCH_LAYOUT=graph` and `CHISEL_LAYOUT_CPU` in the app. A graph still builds and lays out with its corners given.
- Patch layout needs the GPU (native GL builds); elsewhere it says so up front and keeps the plain merge. `chisel-layout` is built with GL builds only and turns the GPU counts on by itself.

## 2026-12-03 — Patch layout: 3/5 pole pairs on the GPU
- When facing sides can't all match (a quad row that loops back into its own patch), the GPU count now places the 3/5 pairs itself: the 4-sided patches on those rows become pair candidates, priced as HiGHS prices them (a fixed price, plus one per cell the sides differ, border even, every side wider than the difference). These sculpts no longer go to HiGHS.
- In the decimal solve a pair's difference is priced per cell, not squared: squared, it spread a fifth of a cell over every patch on the row and rounding put the pair wherever the scraps added up (wolfie, first size-fit round: 1013 -> 990, HiGHS 961).
- A pair can hop whole along one wire to a cheaper patch; repair loops compare the pairs' price along with length.
- Layout time, wolfie R128: 120 -> 2.2 s; 3DBenchy 60 -> 3.1 s, spread 0.21 both; harness shark 40 -> 2.3 s, spread 0.21 -> 0.22. Wolfie's spread came out 0.40 vs HiGHS's 0.37, but under ten grid nudges it ranged 0.28-0.40, the un-nudged run the worst; sculpts that never need pairs come out byte for byte the same.

## 2026-12-03 — Patch layout: poles on the mirror line where a strip changes width
- A strip of patches along the mirror line took one row count end to end, so where it wants 3 cells at one end and 70 at the other the cells squash and stretch. Up to four poles now go on the line where its width changes, each making one patch five-sided; a steep change over a short patch is shared out as the count solve would.
- Mirrored dinohead R128: spread 0.38 -> 0.17, cells over twice the median 6.2% -> 0.1%, poles 104 -> 112; the other 14 sculpts the same or a little better, no slower.

## 2026-12-03 — Patch layout: dinohead's row counts back on the GPU
- An arc whose row reaches a 3/5 patch one way and closes into a ring the other way now takes that ring as its wire; it sat on no wire, so the GPU count gave up and the whole thing went to HiGHS. A pass of its own after the usual ones, so layouts that never needed it come out byte for byte the same.
- Dinohead R128, no mirror: merge 25.5 -> 3.0 s, 126 poles either way, spread 0.23-0.24 -> 0.25. Shark still goes to HiGHS: its facing sides really can't all match.

## 2026-12-03 — Patch layout: flattening 6x faster, lighter set-up and repairs
- Flattening a patch: the solve's factor backs off in small steps and the calmer one carries into the stretch rounds (a 15k-point patch ran 13k rounds, now ~3k); each neighbour is read once from one flat list; the biggest patches start first. 606k chameleon: 3.0 -> 0.5 s a fill.
- Adding border nodes where a patch has too few no longer re-labels every face after each split (a split moves no border): 1.9 -> 0.2 s.
- The surface's face-neighbour and mirror tables fill on all cores.
- Row-count repairs read only the chains that pay, from a short list the GPU keeps, instead of the whole 12 MB table each round: same answers, ~6 -> 3 ms a round.
- The decimal solve skips snapped wires' slopes: same answers, the four starts ~10% faster.
- 606k chameleon in the app: layout 26.8 -> 19.8 s, merge 35.7 -> 29.1 s, same 302 poles, watertight; on the command line 21.7 -> 13.8 s.
- The spread 0.44 -> 0.41 in the row-counts entry below was one lucky run: under three nudges both builds give 0.41-0.44 (the second fill swings with any tiny change).

## 2026-12-03 — Patch layout: row counts ~1.7x faster, steadier
- The GPU swarm keeps each 3-/5-sided patch's side totals per copy instead of re-adding them from the counts twice a move, and a rejected move only puts the counts back; same answers, polish ~20% faster.
- 4096 copies x 200 moves instead of 2048 x 400: the GPU sat mostly idle, so the same moves take ~2/3 the time.
- The decimal starts run on their own threads, at four spoke floors (2, 1.75, 1.5, 1.25) instead of two; a start that keeps every rule leads even when a broken one is cheaper (which sent rounds to the slow grow fallback). L-BFGS adds its dot products in four lanes and stops allocating a step.
- Four starts take the luck out of pairing and repair, which turned near-identical starts into answers 10% apart: meathead 578-630 before, 577.7 every time now.
- 606k-vert chameleon in the app: counts 17.6 -> 10.9 s over two fills, layout 33.2 -> 26.5 s, merge 42.5 -> 35.7 s, size spread 0.44 -> 0.41, same 302 poles. Four small heads: counts ~1.9 -> ~1.0 s a fill.

## 2026-12-03 — Patch layout: the trace 2.8x faster, same layout
- Set-up on all cores (winding check, half-edges, curvature, the node graph built node by node instead of one 14M-link sort); each sum still adds its terms in the old order, so every number is bit-for-bit the same.
- Patch labelling keeps each patch in a fixed slot between updates instead of renumbering every face; the passes read it directly instead of copying a snapshot; a refused clean-up drop puts its patches back instead of re-flooding them.
- Single-patch searches touch only that patch's nodes; each path's vertex set is sorted once.
- 606k-vert chameleon: trace 17.4 -> 6.3 s; in the app, layout 43.5 -> 33.2 s, merge 52.7 -> 42.5 s. Byte-identical trace output on six models, GPU and CPU paths.

## 2026-12-03 — Patch layout: the fills' relax on the GPU
- The 300 relax rounds of each fill run on the GPU (fill_relax kernel): quad centres, each free point's walk across the sculpt's triangles (unfolded over every edge it crosses, so it stays on pocket walls), then the mirror twins. Floats, worked relative to each triangle's first corner; the CPU relaxes if the GPU gives up.
- 606k-vert chameleon: relax 6.6 -> 0.5 s a fill; in the app, layout 55.9 -> 43.5 s, merge 65.1 -> 52.7 s, same poles and size spread. One-fill outputs match the CPU's to 0.0001 of an edge on average (worst point 0.07) on five models.
- Native GL app and `chisel-layout --gpu-relax 1`; web and native WebGPU stay on the CPU.

## 2026-12-03 — Patch layout: no triangle pole walk before it
- The merge no longer walks the triangle mesh's poles when Patch layout re-lays it as quads: 7.5 s of a 606k-vert chameleon's merge. Six models laid out as well on balance without it (size spread better on 3, worse on 1; poles fewer on 2, more on 2).

## 2026-12-03 — Patch layout: a patch's flattening no longer blows up
- Its solve (SOR) could run away on non-symmetric weights, a few % a round, which the jump test missed: two 15k-point patches of a 606k-vert chameleon ran to 1e118 and inf for 20000 rounds each, and came out as garbage (stretch ~900). A step past 100x the smallest so far now restarts the patch with a calmer factor.
- That chameleon: average stretch 48 -> 1.3, size spread 0.50 -> 0.41, 62.1 -> 44.0 s. Five other models unchanged, byte for byte.

## 2026-12-03 — Patch layout: no GPU count try that can't succeed
- When a region's sides don't map onto its mirror twin's, no mirrored answer exists; HiGHS proves it at once, the GPU swarm only after its whole schedule. The swarm now skips that try and takes the unmirrored one. 606k-vert chameleon: 86.2 -> 62.1 s, same output.

## 2026-12-03 — No redraws while a merge waits on the patch layout
- While a merge only waits on the patch layout's thread, the main loop skips frames as it does when idle (input still draws; the merge finishes within 0.1 s of the thread). A subdivided chameleon (3.3M tris) drew 6634 frames during its merge, now 1706; layout 113.3 -> 111.7 s, same result.

## 2026-12-03 — Patch layout: the app runs its GPU stages
- Native GL: the cross field, the trace's loop searches and the row counts run on the GPU from the layout's own thread, in a hidden window's GL context of its own (not shared with the app's). HiGHS stays the fallback for the counts; `CHISEL_LAYOUT_CPU=1` keeps it all on the CPU.
- GL backend scratch that holds GL names (staging buffers, read tickets) is per thread; the `CHISEL_GPU_MEM` ledger takes a lock.
- Meathead: Patch layout 22.9 -> 6.5 s. The web and the native WebGPU build stay on the CPU (no threads; one thread's upload batching).

## 2026-12-03 — Patch layout: the trace's clean-up checks only what a dropped path merges
- The clean-up tries dropping each path (1332 on the chameleon); each try copied the whole layout state (~2 ms) and then walked every face to find the merged patches (~2.4 ms). It now reads the labeller's own arrays, notes only the patches beside the path, and checks only the patches flooded afresh.
- Same decisions: traced layouts byte-identical on six models. Chameleon R384 clean-up ~6.2 -> ~1.3 s, trace 17.6 -> 12.4 s (with the GPU field and loop searches).

## 2026-12-03 — Patch layout: the trace's loop searches on the GPU (dev tool only)
- `chisel-layout ... --gpu-paths 1`: the loops round's ~60 shortest field loops run as one GPU search (path_* kernels): one shared work list, nearest-first in bands, pruned at each search's best loop, loops walked home on the GPU.
- Each workgroup reserves its work-list slots with one atomic; one global counter hit by every push made the first version slower than the CPU (4 ms a round).
- Chameleon R384: searches 3.08 s (8 CPU threads) -> 0.81 s, trace 19.9 -> 17.5 s; small heads ~3x faster at this step. Traced layouts byte-identical on six models.
- The command-line tool now reads the GL driver's buffer limits, as the app does.

## 2026-12-03 — Patch layout: GPU row counts start from decimals (dev tool only)
- The counts are solved as decimals first (wire amounts, spoke rules as steep walls, L-BFGS on the CPU in ~1 s), then snapped to whole numbers in passes; quads stay even by construction. Replaces the swarm's "grow" start, and runs in every size-fit round.
- The decimals hold spokes >= 2 (and >= 1.5, raced) and longest/shortest <= 8: rounding right on the rule's own edge left thin patches one cell over, past what any repair loop could fix.
- Each round races its starts (both decimals, plus last round's answer) and polishes the best two together; grow only runs if no start settles.
- Whole layout, field + counts on the GPU: chameleon R384 35.6 -> 23.3 s, spread 0.40 -> 0.35, 331k -> 392k quads (target 418k; HiGHS: 92.5 s, 0.37, 379k). Small heads ~9 -> ~5 s at the same spread.
- The log prints a floor: what the decimals cost with the true rules; no whole-number answer can cost less.

## 2026-12-03 — Patch layout: row counts and cross field on the GPU (dev tool only)
- `chisel-layout ... --gpu-counts 1`: the row counts come from the GPU. Every move adds or removes one row of quads between two 3/5-sided patches, so 4-sided patches stay even by construction; a swarm of 2048 copies, charge pairing for odd borders (Bellman-Ford on the GPU), then every short loop of rows priced at once. Whole layout: meathead 21.0 -> 9.8 s, goggs R180 13.6 -> 9.1 s, chameleon R384 92.5 -> 35.6 s, same poles; chameleon a little less even (spread 0.40 vs 0.37).
- HiGHS still solves layouts the rows can't: when a quad row loops back into its own patch only a 3/5 pair inside that quad works (shark head); the GPU spots it up front and hands over.
- `--gpu-field 1`: the cross field's solve runs on the GPU in floats, refined in doubles on the CPU; chameleon 6.8 -> 0.75 s, traced layouts byte-identical on four heads.
- GL ran a few hundred dispatches as one GPU job, past the driver's 5 s limit, and later kernels silently did nothing; each dispatch is now its own job.
- Row counts: each size-fit round starts from the previous round's answer again (lost in daac568; meathead round 2 16 -> ~3 s), and the solver summary says when the first answer came.
- Not in the app yet.

## 2026-12-03 — Merge: no holes at the top level; Patch layout fixes one bad patch on the spot
- Merge: a sculpt shown at its top level is splatted as a lower level's cage, and a cage bulges out past the surface at every tip. The grid was sized to the surface, so tips were cut at its wall and the merge came out with holes (shark head: fin tips, 8-20 open edges, every pattern). The grid holds the cage now; the log says how far it poked out (shark: 10.7% of the size, so cells about 11% coarser there).
- Patch layout (dev-only): a ring patch round a thin tip that no cut could open swallows the tip it wraps and becomes one disc. Before, that one patch threw the whole layout away (shark, R180).
- Patch layout (dev-only): a patch with more than five sides drops its flattest corners until five are left (any count; six only before). An 8-sided patch threw the whole layout away.
- Shark head, no mirror: R180 lays out (80.9k quads, 188 poles; was refused); R128 at the top level lays out (110 poles; was holes). Smoothed shark, Curvature merge then Patch layout at R384: 417k quads, 408 poles, spread 0.28, 158 s.
- The same merge run twice can end on slightly different quad counts since the solver race (the winning copy depends on timing); patches and poles come out the same.

## 2026-12-02 — Quad flow: Patch layout on big merges, all cores (dev-only)
- Merge: a marching-cubes edge whose corner sits exactly on the surface put several vertices on one point; the weld fused them and left holes, so big merges (chameleon R384, shark R256) came out not watertight and Patch layout refused them. The crossing is kept off the corners now (both shader twins); the merge log counts triangles the weld collapsed.
- Trace: the cross field is solved on up to 16 threads (sums in fixed slices, so any thread count gives the same answer); 2.3M faces 40 s to 15 s.
- Trace: the loops round traces its ~60 seed loops in parallel, and patch states are shared instead of copied each call. Output unchanged; trace 22 s to 14 s on a 570k-face head.
- Row counts: past 5 s, up to 8 solver copies with different random seeds race and hand each other their answers, stopping once one is within the gap or the best answer has stood for a while. On the chameleon a single copy found no answer at all in 60 s on 3 seeds of 6, and Patch layout fell back to the plain merge. A solve done within 5 s is unchanged.
- Row counts: a size-fit round's start (last round's counts) is completed once and is the bar to beat; before, the race stopped on the start itself and the round changed nothing.
- Row counts: running out of time is no longer read as "no answer"; the mirror and 3/5-pair fallbacks are skipped then (each would also run out of time).
- Chameleon, R320, no mirror, in the app (418k-vertex merge): Patch layout 130 s, 390k quads, 278 poles, spread 0.37, watertight; before, it gave up after 282 s and kept the plain merge. Meathead 64 s to 20 s; five test models unchanged byte for byte.

## 2026-12-02 — Quad flow: Patch layout on more sculpts (dev-only)
- Trace: faces wound against their neighbours are flipped to agree first. A merge can leave a few with every edge still two-faced; the bird head failed on two.
- Trace: a patch with no corners (a cap round a thin tip: ear, fin, horn) gets three, a third of the way round; one on the mirror line starts on it.
- Trace: a ring patch (two border loops, round a fin or horn) is opened by two cuts from loop to loop, along the field where it gives two, else along mesh edges, along the mirror line for a ring on it. The two strips take the four cut ends as corners. Shark and wolf heads failed on these.
- Mirror: extra nodes for patches with too few border pieces come in twin pairs (or sit on the mirror line); every -x patch takes its +x twin's corners; a patch on the mirror line gets corners that are their own mirror image. One one-sided node or corner left the mirrored cell count with no answer, so it was solved unmirrored: lopsided and slow. 0 of 17 test sculpts fall back now (was 8).
- When facing sides can't all match, a 4-sided patch may take a 3/5 pole pair instead of the count solve failing (shark head: one mirrored pair).
- The fractional-spokes start is off again in the app and the quick preset: over 17 sculpts 382 s with it, 295 s without (one head 64 s vs 20 s).
- "no mirrored answer" names the patches that don't mirror; the graph line counts arcs without a twin.
- 13 sculpts, mirror merge R128, in the app: 12 lay out (the 13th merge isn't watertight and is still refused). Shark, bird, wolf: 156 / 268 / 138 poles vs Crests 1173 / 1022 / 448, worst surface miss about 1 voxel vs 8-11. Patch layout on the slow heads: 112 s to 30 s, 69 s to 18 s, 64 s to 16 s.

## 2026-12-02 — Quad flow: Patch layout keeps pockets, 3x faster (dev-only)
- Fill: each patch is flattened (mean-value weights, then stretch-evening rounds), its rows are placed through that map onto the true surface, and relax slides points along the surface. Before, rows were blended in 3D and snapped to the nearest surface point, which put lids over pockets. Male head, R180, mirror off: worst surface miss 4.0 to 0.7 voxels, nostrils back; poles unchanged on all five test models.
- Row counts are solved to within 2% of the best instead of 0.01%: same layouts; Patch layout in the app 120 s to 43 s on that head.
- Trace: patch labels are updated in place (only patches a path came or went from are re-flooded), and the distance-to-paths field is kept between rounds. Output unchanged; trace 27 s to 7 s.
- The first row-count solve starts from a fractional-spokes answer (`Options::start_relay`, on in the quick preset and the app): whole spokes in 3-/5-sided patches took 8 of its 11 s. Now 4 s, scores within 0.6%.
- In the app, same head: Patch layout 43 s to 14 s.
- Mirror merge at R128 still lids the male head's nostrils: a 5-sided patch gets strips 1-2 cells across there (a cell-count issue, not the fill).
- `chisel-layout --fit-time`, `--start-relay`.

## 2026-12-02 — Quad flow: Patch layout uses the traced layout (dev-only)
- The merge's Patch layout pattern now traces its layout from a cross field, with the settings of chisel-layout's new `--preset quick` (curvature pull 0.5, 2 fills, one quad per merge vertex). Male head, mirror merge, R128: 92 poles, size spread 0.19, layout in ~35 s off the main thread.
- Drawn Flow lines are ignored by it; `CHISEL_PATCH_LAYOUT=graph` brings back the older layout that uses them as borders.
- `chisel-layout MESH trace --preset quick`: the same settings headless; flags given with it still win.

## 2026-12-02 — Quad flow: traced patch layout in C++ (dev-only)
- `src/patch_trace.cpp`, `chisel-layout MESH trace`: a smooth cross field that follows the curvature, its singularities as pole spots, patch borders traced along the field (loops, border-to-border paths, splits inside bad patches, clean-up newest first), then the existing fill. Same result as the Python prototype; layout 5 s on the orc (was 131 s), 8 s on the smiley (was 515 s). Not wired into the app yet.
- The curvature pull is weighted by how one-way the curvature is (`--aniso-ref`): ridges steer, round areas don't. Weighted against the median face, the smiley's ball was laid out like a globe: cells crowded at top and bottom, the back starved (size spread 1.23).
- Patch fixes: a 2-sided patch gets a corner, mirrored to its twin; a 6-sided one drops its flattest corner (on the mirror line) or mirrored pair.
- Fill: each size-fit round starts the cell-count solve from the last round's answer (orc fill 135 s to 66 s); the squared length term as stepped segments; `--mip-gap`.
- Mirror merge, R128, `--aniso-ref 0.3`, poles / size spread (Crests in brackets): orc 88 / 0.31 (325 / 0.23), smiley 48 / 0.31 (365 / 0.17), male head 124 / 0.30 (424 / 0.23), frog head 84 / 0.33 (277 / 0.17). Shape kept as closely as Crests.
- At 0.5: orc 60 poles, male head 92 / 0.16, but the frog head gets a squeezed strip along the mirror line.
- `--field-shift` (pull towards the smoothest field) changes nothing on these models; off.

## 2026-12-01 — SDF merge dialog: fewer rows
- The Mode row is gone: merges always use Marching Cubes (S no longer toggles Surface Nets in the prompt; a saved Surface Nets pick is dropped). The Surface Nets code is still in, unused, until a later clean-up.
- The Poles row is gone too (one choice): needless poles are always cleaned up; P and O no longer do anything in the prompt.
- Quad flow's dev knobs panel is gone: Quad flow runs the Crests preset; `CHISEL_QUAD_PRESET` and the other env hooks still steer it.

## 2026-12-01 — Quad flow: Patch layout on the orc (dev-only)
- Big patches that are also out of round ((longest walk across)^2 / area over 2.3; a disc is ~1.3) are cut into round pieces before the borders are traced, mirrored, repeated until none is left (`GraphOptions::max_region` 4%, `max_shape`). On the orc the "facing front" patch ran from the ear tip round the eye to the jaw. The smiley's big patches are round: its layout is unchanged (56 poles).
- The size fit keeps its best round, not its last, when no round lands near the quad count; the count miss and the poles (100 x pole share) are priced into the choice. Later rounds even sizes by adding 3/5 pairs: on the orc 118 -> 328 poles, clumped.
- Orc, mirror merge, R128, in the app: 284 poles / size spread 2.01 / 208 s before, now 182 / 0.61 / 185 s, closed, 99% mirrored. Nose quads stretched, pole clumps at the mouth corners; Quad flow Clean on the same orc: 237 / 0.24 in 7 s.
- Dev: `CHISEL_LAYOUT_IN_DUMP=path.obj` saves the surface the layout gets; `chisel-layout --patches F --max-region S --max-shape X`.

## 2026-12-01 — Quad flow: presets instead of dev sliders (dev-only)
- The merge dialog's dev knobs are a Preset row (Default, Clean, Few poles, Crease sym, Crests) plus Lines; each preset sets every knob, including the wide start grid, snapped splits and spring relax that were env-only. `CHISEL_QUAD_PRESET=n` picks one; single-knob env hooks still override. The merge log names the preset.
- Orc at R128, mirror merge: Clean 237 poles, size spread 0.29, no folds; Default 246 / 0.42; Crease sym 262 / 0.40; Few poles leaves 877 folds. Every preset flattens tooth tips and the lip rim that the plain merge keeps.
- Patch layout on the same orc (plain merge): closed but 284 poles, size spread 2.01, thin fans; 208 s.
- Tooth tips and the lip rim were faceted, not cut off (the surface stays within a voxel): the coarse grid bridges them, so too few quads cover them (17 edges where the plain merge has 90). Clean now runs 200 spring rounds instead of 80, and relaxes after the middle split too (`CHISEL_QUAD_MID_RELAX`; that level moves points twice as far per round): points facing more than 35 deg off the true surface 56 -> 24, same 237 poles, ~+2 s. Smiley: same 365 poles, its halves match a little less on the plain merge.
- New preset Crests = Clean plus splitting the squares that bridge a crest (`CHISEL_QUAD_REFINE_SAG`, now a knob): orc 325 poles, 10 points facing > 35 deg off, size spread 0.23; the smiley has no such squares and comes out as Clean.

## 2026-12-01 — Quad flow: Patch layout works on merged sculpts, off the main thread (dev-only)
- Corner repair: when the first pick has no answer with equal facing sides, sides may miss at a steep price per cell; the repair pushes the misses to zero, then scores as before. Merged smiley R128 (mirrored): 12 cells off, all fit after one move; 68k quads, 56 poles.
- The repair scores a patch's candidate moves in parallel (same pick as one by one): 42 s to 10 s.
- Points held by just two quads (doublets) are dissolved; two quads touching only at opposite corners split their tris along the other diagonal. Merged smiley without mirror: 75k quads, 131 poles, closed.
- Points are placed exactly on the merge surface, not on a tangent-plane fit.
- The layout runs on its own thread as a merge phase: the window stays live for its ~35 s. The web build still runs it in place (no solver there).
- Bad quads are reported with why and where before a refusal.

## 2026-12-01 — Quad flow: layout graph in C++, Patch layout pattern in the merge (dev-only)
- The layout graph (islands by curvature and facing, their borders, sharp bends, landmark lines, ring cuts, cuts across necks) is built in C++ too; `chisel-layout MESH auto` needs no Python. Smiley: every stage and all 67 arcs match the prototype, the final mesh is identical, graph in 1.6 s instead of 25 s.
- New merge Pattern "Patch layout" behind special projects: the finished merge surface is re-laid by the patch layout, drawn Flow lines as landmarks, one quad per merge vertex.
- The result is checked before it reaches the scene: every edge joins two quads, every point sits in one fan, no two quads share a diagonal; a quad wound backwards is turned round (one on the smiley, in the prototype too). A failed layout keeps the plain merge, with a note.
- A region with no border no longer crashes the layout.
- Merged smiley (R128, mirrored or not): the first corner pick has no answer with equal facing sides, so the repair can't start and the layout is refused. A repair that scores with 3/5 pairs works but takes minutes; built, switched off.

## 2026-12-01 — Quad flow: patch layout ported to C++ (dev-only)
- HiGHS 1.16 (MIT) vendored in `external/highs` as the integer solver; native on by default, web off (`CHISEL_WITH_HIGHS`) until Quad flow ships. The web build needs a 1 MB stack for it.
- `src/patch_layout.cpp`: the prototype's stages after the graph: corner pick + repair, cell counts with 3/5 pole pairs, row-pattern fill, Coons map, relax re-mirrored each round, size fit keeping the best round.
- `chisel-layout` (native dev tool) runs it headless on an OBJ plus a layout graph exported from the prototype.
- Smiley at 17k: the same mesh as the prototype, point for point (72 poles, spread 0.22), in 17 s instead of 3.5 min; 68k in 20 s instead of about 7 min.
- The graph itself (islands, cuts, landmark lines) is still built by the prototype.

## 2026-11-30 — Quad flow: patch layout prototype, mirror follow-up (Python, outside the repo)
- A patch that is its own mirror image only gets row patterns with equal bundles at mirrored corners.
- Every point is paired with its mirror twin before the relax and re-mirrored after each round; on a half-head patch the relax otherwise drifted about a quarter cell.
- At 68k: every pole has its twin, points mirrored 98-100% per round. The rest comes from the sculpt itself being mirrored only to about 0.001, which is a visible fraction of a cell at that density.

## 2026-11-30 — Quad flow: patch layout prototype, pass 9: slivers out, best fit kept (Python, outside the repo)
- Regions smaller than 40 cells join the neighbour they share the longest plain border with (landmark borders stay); the thin three-cornered slivers at the inner eye corners are gone.
- The row re-count per region now corrects the quad count in the same loop and keeps the best round instead of the last; a separate count refill at the end had been undoing the fit.
- Smiley at 17k: size spread 0.22, cells under half the median 2.9%, over twice 0.2%, 56 poles, all mirrored; socket floors 1.21x the median cell (was 1.45x); the mouth crease band is no longer squeezed.
- At 68k: cells under half the median 3.4% (pass 6: 6.8%), spread 0.30, 136 poles, but only 95% of points mirrored and the quad count overshoots; open.

## 2026-11-30 — Quad flow: patch layout prototype, pass 8: row patterns (Python, outside the repo)
- New filler `flowshading/chords.py` for a four-sided patch with any cell counts (total even): the patch is described by its rows, each joining two border edges; a few rows turn a corner instead of crossing, and every quad is where two rows cross. Each turning bundle = one 3/5 pole pair at its bend.
- Turning rows are drawn as an L (straight in, square turn), not a diagonal: the bend, and so the pair, can sit anywhere in the patch, still one clean pair. Diagonals multiplied the poles as soon as the bundle left the corner.
- What one pair now absorbs: 1+1 and 2+2 (one bundle); 2+0 and 6+0 take two. The corner cut from pass 7 is gone.
- Row counter: any even mismatch smaller than the patch's shortest side, price per pair plus per cell. Patches crossing the mirror line may take pairs too (both bends mirror twins). A mirror twin's fill is copied point for point.
- Smiley at 17k: 78-82 poles, all mirrored, size spread 0.24-0.25, cells under half the median 3-4%; calmer cheeks, no pinched fan at the inner eye corners; socket floors still coarse. Poles level off near 82: each patch takes at most one or two bundles, so more patches are next.

## 2026-11-30 — Quad flow: patch layout prototype, pass 7: fast corners, 3/5 pole pairs (Python, outside the repo)
- Corner pick in 15-19 s instead of 3-4 min: a quick pick with no side lengths, then a repair that slides corners one or two border points (or drops / adds one where a middle pole suits), keeping a move only if the real cell counts improve. Mirror twins move together. It scores slightly better than the old solver by the same measure (71.9 vs 72.7). Old solver: `--exact`.
- Why the quick pick alone fails: cell counts chain from patch to patch round the head, and corners picked patch by patch close that chain turned 90 degrees, forcing a 54-cell side to equal a 1-cell side. Lengths as fractions in the old solver did not speed it up.
- A four-sided patch's facing sides may now differ, paid for with one 3/5 pole pair: the fill cuts a corner off along a curve, a 3-sided piece (3-pole) and a 5-sided rest (5-pole). `--pair-price`, 0 = off.
- One pair can only absorb a mismatch of 4 cells or more (2+2, 1+3, 4+0); 1+1 and 2+0 are impossible with one pair. Smiley at 17k: only 2 of 9 patches could take a pair, 30 poles, size spread 0.29. Reaching ~100 spread-out poles needs fills for any even side counts with several pairs per patch (not started).
- Pass 6's size spread of 0.20 was a lucky draw: a fresh run of the old solver through the same fill gives 0.25, the fast pick 0.27-0.28.

## 2026-11-30 — Quad flow: patch layout prototype, pass 6 (Python, outside the repo)
- Corners are picked once at a fixed reference density and reused at every quad count, so a coarse and a fine run share one layout (the forehead rows no longer twist at 17k).
- Rows are re-counted per region after each fill: regions whose cells come out too big get more rows on their borders, too small fewer.
- The relax pulls each point toward its bigger neighbouring cells, which spreads cells evenly down into the eye sockets instead of bunching them at the rim.
- Smiley at 17k quads: size spread 0.34 -> 0.20, 22 poles, mirrored, rows on the landmark lines 88% / 99%. At 68k the spread is still 0.30.

## 2026-11-30 — Quad flow: patch layout prototype, passes 4-5 (Python, outside the repo)
- Regions may have three or five corners: a pole in the middle, a spoke to each side, one grid per corner. Only roomy, roundish regions qualify (no bands, no bowls); spokes stay within 10x of each other.
- The corner solver now picks each region's corner count together with the corners and side lengths. Undersized cells on the smiley 8.5% -> 3.6%.
- Landmark lines become layout borders: the line is traced on the sculpt, each end carried to the nearest border, and the border takes the true line's shape. An island wrapped round a landmark (the mouth crease inside the lips) merges into its wrapper, so the crease divides the lips instead of the lip edges.
- Smiley at 68.5k quads: 22 poles, mirrored, rows on the landmark lines 87% / 100% (was 37% / 87%); size spread 0.38.

## 2026-11-30 — Quad flow: patch layout prototype (Python, outside the repo)
- Tracing rows out of every pole of today's result gives 833 four-sided patches on the smiley (220 on the 96-pole one), most one cell wide: tracing from the cleaned grid is not a usable layout source.
- Layout designed from islands instead (`flowshading/layout.py`, not in the repo): curvature islands + six facing patches become a graph of regions, borders and corner points on the sculpt.
- Rings get four cuts per hole, borders ending on a narrow island are carried across it, sharp bends in borders become corner points, islands thinner than a set width dissolve.
- One solver picks which corners are poles so that every region is four-sided and facing sides can carry equal cell counts; a border ending on a straight side costs no pole. A second solver sets the cell counts.
- Each patch is filled with a regular grid, stuck onto the sculpt and relaxed. Every cut is copied point for point across x = 0, so the result is mirrored without cutting the mesh.
- Smiley at 69k quads: 11 poles (was 365), all points mirrored; size spread 0.41 (was 0.18) and rows on the landmark lines 44% / 83% (was 93% / 99%) are still worse than the field result.

## 2026-11-30 — Quad flow: wide-grid tools, springs, hard landmark lines (dev)
- `CHISEL_FLOW_SPLIT_SNAP=1`: each split casts its new points along the surface normal onto the surface, so a wide starting grid fills deep sockets instead of bridging them.
- `CHISEL_QUAD_SPRING=rounds`: spring relax before the final quad relax (one rest length, tangent steps, seam and line points slide along their row); evens out quad sizes without new poles.
- `CHISEL_QUAD_REFINE` / `CHISEL_QUAD_REFINE_SAG`: split oversized or sagging squares one level before the last split, the ring round them closed with lone tris; costs about two poles per border side.
- A lines file line headed `# hard` stays hard in every soft mode (landmark creases among soft layout lines).

## 2026-11-30 — Quad flow: dev knobs, symmetric solve, pole spots (dev)
- Dev knobs panel in the SDF merge dialog (special projects only): Flow lines, line mode, pole spots, clean-up and pole settings, presets ("Crease sym"), all mirrored by the env hooks.
- Line mode "Crease" (`CHISEL_FLOW_SOFT=3`): a line stays hard only where the surface folds more than `CHISEL_FLOW_CREASE_DEG` across it (default 55), soft elsewhere. Fewer folds to untangle, no jagged lip facets.
- Symmetric solve (`CHISEL_FLOW_SYM=1`): the whole model is solved, each smoothing pass averaged with its x-mirror twin; no cut. The clean-up still breaks part of the symmetry.
- Pole spots (`CHISEL_QUAD_POLE_SPOTS=file`): a locked twist round each spot makes a pole form there; the clean-up keeps it.
- Mirror merge now uses Flow lines (the +x half of each) beside the seam instead of dropping them.
- Dev hooks: `CHISEL_QUAD_PAIRS` (pairs travel, off), `CHISEL_FLOW_SPLIT_SNAP` (snap after each split).

## 2026-11-30 — Quad flow: poles slide, soft Flow lines (dev)
- Edge rotations may leave a free point's corner straight for a moment (settling straightens it), so 3-5 pole pairs can now slide; line and seam points still keep the ~6 degree turn. Smiley R192: poles 522 -> 477 plain, 554 -> 468 mirrored, 726 -> 662 with Flow lines.
- Pole price on by default with Flow lines; lone tris with no partner drift toward cheaper ground before they become poles. Near small lines 169 -> 160 poles, near big lines 71 -> 110.
- Dev switch `CHISEL_FLOW_SOFT`: a soft Flow line only turns the rows to run along it, without pinning them (1 = all soft, 2 = small lines soft, `CHISEL_FLOW_SOFT_R0` sets "small"). R128 with lines: 452 -> 310 poles, 825 -> 0 folds; creases stair-step more.
- Dev: `CHISEL_FLOW_LINES` now replaces the model's own lines instead of adding to them (re-merges doubled them). `CHISEL_QUAD_PLACE_DEBUG` prints pole counts by price zone.

## 2026-11-30 — Quad flow: grid clean-up, ~half the poles
- New clean-up on Quad flow's coarse grid before it is split: dissolves 2-edge points, pairs neighbouring lone tris into quads, fuses 3-5-3-5 quads, rotates edges downhill. Smiley test at R192: poles 1383 -> 522 plain, 1342 -> 704 with Flow lines, 1152 -> 554 mirrored; no lone tris left, watertight.
- Lone tris travel: a tri and the quad beside it re-split as a pentagon, stepping the tri toward its nearest lone partner until they pair up (each leftover tri becomes a 3-edge pole once split).
- Moves keep every corner turning at least ~6 degrees, so no sliver quads form along a Flow line; seam and Flow line points never move; a bad result puts the original grid back.
- Pole price follows Flow line size (dearer near small lines, cheaper near big ones), to steer leftovers off tight features. Measured effect so far is small.
- Dev hooks: `CHISEL_QUAD_CLEAN` (rounds, 0 = off), `CHISEL_QUAD_CLEAN_DEBUG`, `CHISEL_QUAD_TRI_DE`, `CHISEL_QUAD_MIN_TURN`, `CHISEL_QUAD_PLACE`, `CHISEL_QUAD_PLACE_R0`.

## 2026-11-30 — Flow pattern switch, two dev hooks
- The Pattern dropdown's length follows the special-projects switch, so one flip shows or hides Flow / Quad flow. Flow's tooltip no longer says "not with mirror".
- Dev hook: `CHISEL_FLOWLINE_DUMP=file` appends each drawn Flow line (points, normals, camera) in the `CHISEL_FLOW_LINES` format. Off unless set.
- Dev hook: `CHISEL_AUTO_EXPORT_OBJ=path` writes the opened file's active mesh as OBJ, then quits.

## 2026-11-29 — Move: big grabs ~30% faster on dense meshes
- A grab's moving set is fixed from pen-down, so its one-ring is too: it is now expanded once per stroke and the normals list is held, instead of re-claimed every frame (~13M atomics at 1.5M tris). Orc at 6M, 300 px: 51 -> 65 fps native, 41 -> 51 fps in Chrome; 5.2M sphere, 900 px: 52 -> 70 fps; Vega 8 at 1.5M: 14 -> 21 fps. Same geometry, pixel-identical shading.
- A frame with no hold drops the kept list as before, so it can't outlive the stroke; a new grab starts a clean list.
- Dev hook: `move` added to `CHISEL_AUTO_STROKE`.

## 2026-11-29 — Smooth 3x cheaper; slow GPUs no longer reset on big strokes
- Smooth caches each vertex's surface weight once per pass (new `smooth_owned` pre-pass) instead of re-summing every neighbour's ring, ~70 triangle areas per vertex: ~3x faster at 6M tris on an Arc B570, ~7x on a Vega 8 iGPU (big brush at 1.3M: 8 -> 57 fps). Results match the old kernel within its own run-to-run spread.
- Stroke frames over 100 ms cut the next frame's dab count (the step stretches, as with the 64-dab cap), and GL flushes after every dab. A big Smooth on a slow GPU used to queue seconds of work in one job and trip the 2 s amdgpu watchdog (GPU reset, app abort). `CHISEL_DAB_TRACE=1` logs dabs per frame.
- Smooth also flushes after each of its passes (GL), so one job is about a quarter of a dab: a big dab at 6M tris is ~0.8 s on a Vega 8 and would cross the 2 s watchdog around 24M.
- Dev hook: `CHISEL_AUTO_STROKE=brush:size:px_per_frame:frames:wait` plays a fixed scripted stroke through the real input callbacks (`_DUMP` writes the final positions, `_HOLD` keeps the window for a screenshot). `CHISEL_AUTO_LEVELS` no longer stalls on the idle frame skip.

## 2026-11-28 — WebGPU: one submit per dab
- Each dab now records all its GPU steps (block select, clear, the brush kernel, apply, mirror, normals, touched fold, readback copy) into one command encoder and submits once. It used to be ~11 encoders and submits per dab.
- Why: on wgpu-native/D3D12 (Intel Arc B570) each finish + submit cost ~65 µs of CPU, ~1 ms per crease dab, and a small crease brush runs up to 64 dabs a frame: ~20 fps at L8, whatever the mesh size. Browsers pay more per call. GL is unchanged (the batch calls are no-ops there).
- Small uniform writes inside a dab go through an upload ring and are copied in order, so each step still sees its own parameters. Async readbacks map after the dab's submit. Blocking reads, render passes and big uploads submit what is recorded first.
- The scope is one dab on purpose: one encoder per frame (~64 passes) cost ~50 ms in `encoder.finish` alone.
- `CHISEL_DAB_BATCH=0` turns it off (native). New probes, off by default: `CHISEL_FRAME_SPLIT=1` (with `CHISEL_PERF=1`) splits sculpt frames into dab / render / acquire / present time; `CHISEL_GPU_OPSTATS=1` times each WebGPU call; `CHISEL_DAB_BATCH_STATS=1` counts passes, uploads and submits.

## 2026-11-27 — Flow work parked (special projects)
- Flow line (U), Flow and Quad flow are hidden: no rail button, toolbar button, key, help line or Pattern entry. One switch (`kSpecialProjects` in input.h) brings them all back. A saved Flow pick falls back to Curvature nudge.
- The code stays and is reachable from the dev hooks (`CHISEL_MERGE_PATTERN=4/5`, `CHISEL_FLOW_LINES`).

## 2026-11-27 — Quad flow evens out
- Quad flow relaxes its grid: each point moves toward its square neighbours along the surface and snaps back on, 6 rounds on the coarse grid and again after the splits. Points on the mirror seam or a Flow line slide along their row only.
- Orc: quads stretched past 4:1 went from 1,268 to 100, past 8:1 from 322 to 8, folded from 112 to 11. Across the comparison models: 5–40× fewer stretched quads. Pole count unchanged, mirror symmetry exact. Triangle Flow untouched.

## 2026-11-27 — Flow line (U)
- New sculpt tool **Flow line** (U): draw lines on the model where Flow's grid should start, such as a centre line down an asymmetric figure or a loop round an eye. Delete clears them. Nothing is sculpted.
- A plain Flow or Quad flow merge starts from the drawn lines instead of x = 0. Each line is smoothed and snapped to the surface first. On a test ball, a drawn ring got 217 grid edges laid along it, against 39 without it. The lines carry over to the merged result. Mirror merges keep the seam as their start line.
- Not yet: Flow lines aren't saved with the project.

## 2026-11-27 — Flow starts from x = 0
- Plain (non-mirror) Flow and Quad flow merges of a model that straddles x = 0 start their grid from a row along it: both sides grow out from the middle and each follows its own shape. Mirror still forces exact symmetry.
- Quad flow keeps the row as one unbroken loop; triangle Flow keeps it in pieces (flips can't cut it, smoothing nudges it). Where the grid won't close with the line (2 of 5 test models, quads), it's laid again without it.

## 2026-11-27 — Quad flow (first cut)
- New SDF Pattern **Quad flow**: Flow on a square grid along a 4-way field. Each square is two tris sharing a hidden diagonal; leftover grid tris split into three quads round their middle, so the result is all quads bar a handful (7 of 8 test models, 1–3.5% poles).
- The wireframe hides the diagonals, and OBJ export writes each pair as one quad.
- Mirror: lays the +x half with a row on x = 0 and reflects it, quads and all; exact symmetry, and all 8 test models close (ico5-lumpy fails only unmirrored).
- Not yet: Levels after (levels come out as tris), project save (quads reload as tris).

## 2026-11-27 — Flow adaptive base (dev, off by default)
- Groundwork for Levels after on detailed models: Flow can refine its coarse grid where it strays off the surface, each new point placed halfway along the shortest path over the merged surface, so a point over a groove drops into it (`CHISEL_FLOW_ADAPT=rounds`). Off: on the orc the base holds, but the top level still crumples where the lips nearly touch, a gap narrower than one base triangle.
- Rebuild levels can wrap a Flow level from straight-chord midpoints instead of the smoothed surface (`CHISEL_REBUILD_LINWRAP`, off).
- Gap cut, bridge-proof sliver flips and an on-surface relax for the adaptive base (`CHISEL_FLOW_GAPCUT`, `CHISEL_FLOW_ADAPT_RELAX`, off). Parked: the orc's mouth corner went from 760 bad top-level tris to 86–140, still short of the remesher's 0, and the refined spots show as dense, pole-ringed patches.

## 2026-11-27 — Flow says when it steps aside
- When Flow does less than asked, the on-screen message says so: its grid couldn't hold the shape at the asked-for levels (rebuilt the usual way), it couldn't close the model (plain merge kept), or Surface Nets + mirror (Curvature nudge used). With Levels after, the note repeats on the "Rebuilt" message. Before, only the log knew.

## 2026-11-27 — Flow keeps tips and teeth
- Pattern Flow lays its grid 3.3 marching-cubes edges apart instead of 4: it now lands on the plain merge's triangle count at the same Detail (it came out a third short), and fang tips, teeth and ear tips keep their shape (on the orc an ear tip had torn 4 voxels off the surface; now 1.6 at worst, half a voxel or less on 99.9% of the surface). Poles unchanged (0.3–0.8% on the test models).
- Flow makes every triangle wind the same way as its neighbours; a small patch wound backwards faced inward and came out as 16 flipped triangles after the splits.

## 2026-11-27 — Flow with mirror
- Pattern Flow works on mirrored merges (Marching Cubes): the grid is laid on the +x half with one row along the x = 0 seam, then reflected, so both sides match point for point. On the test models: poles 0.4–0.8% (6–11% with the default pattern), pinched seam points down by about two thirds, watertight on all 8. Flow with the Surface Nets mirror still falls back to Curvature nudge.
- Levels after: a mirrored Flow grid is reflected before it becomes L0, so every level is symmetric. When the guard turns the grid down, the rebuild now uses the merge's own mirror choice, not the viewport's.
- Flow drops tris that come out twice (a lone tri the repair cut free, closed back-to-back by the hole fill); split, they made edges shared by four.
- Known: where the grid is coarser than a crevice (lip under a hooked fang), its hole fill can lie across the gap as a flat web, mirror or not. The log counts tris off the surface by more than half an edge.

## 2026-11-27 — Flow keeps its grain through Levels after
- SDF merge with Pattern Flow and "Levels after": Flow lays its grid wide enough to be L0, cleans that coarse grid, and Rebuild levels installs it as the base instead of remeshing, so every level carries the same rows (before, the rebuild brought back the old grain at every level).
- The Flow base is kept as laid, on the surface: fitting it to the top grew spikes at horn tips and the top came out identical either way. Rebuilds from a remeshed base still fit.
- Levels after with Flow hands over only the grid: the merge keeps its dense surface, which every level wraps onto (a split-up coarse grid as the target lost thin features whole).
- Guard: a Flow grid laid that coarse can span gaps narrower than a cell (between lips, round a hooked fang). If any of its tris strays more than half an edge off the surface, or the grid can't close, the rebuild remeshes the usual way.
- Flow untangles folds (tris facing inward where a feature is thinner than a cell): each corner moves to its neighbours' average and re-snaps.
- Flow now cleans its coarse grid before splitting it, so splits inherit clean topology: on the test models poles drop from 1.4% to 0.5% (6.5% with the default pattern).

## 2026-11-27 — SDF Pattern: Flow
- New Pattern **Flow**: instead of tidying the marching-cubes mesh, the merge lays a fresh triangle grid whose rows follow one smooth direction field round the whole model, then the usual flips and pole walk clear its leftover kinks. The grid is laid 4 marching-cubes edges apart and split twice, which keeps it regular and lands near the plain merge's triangle count.
- On the test models: a fifth of the poles (1.4% vs 6.5%), better-aligned rows, half the kinks, watertight on all 8, about 8% slower.
- Small holes the grid leaves are closed with a zigzag strip, not a fan round a middle point (fans made pimples once subdivided).
- Not with mirror yet: a mirrored merge with Flow picked uses Curvature nudge and says so in the log. If Flow can't close a model, the plain merge is kept.

## 2026-11-27 — SDF Pattern options: 6-way and Graph paper; thinner wireframe
- SDF prompt, Pattern row: **Curvature, 6-way** (rows follow the bends in 60° steps; the clean-up flips edges and walks poles toward the field) and **Graph paper** (rows along world X, Y, Z). Both experimental: on the test models neither beats the default, which stays Curvature nudge.
- Wireframe overlay (Y) is 2 px wide instead of 3 px at normal zoom; it still thickens as the model shrinks on screen.

## 2026-11-27 — SDF merge: fewer pinched poles on the mirror seam, fewer poles overall
- Mirrored merges: the clean-up now counts a seam vertex's defect at its true, doubled weight, so pinched 4s and 8s leave the seam as a 5 or 7 on each side; on the test models seam pinches drop from 347 to 120.
- The pole walk runs 90 rounds instead of 30 on results up to 1M vertices (16% fewer needless poles, more even triangles, under a second more on a typical merge); bigger results keep 30.

## 2026-11-25 — Browser: 64-bit build, up to 16 GB
- Web: the itch page carries two builds and loads the 64-bit one (Memory64, heap up to 16 GB) where the browser supports it (Chrome, Edge, Firefox); Safari and iOS keep the 32-bit one (4 GB). `?wasm32` in the URL forces the 32-bit build.
- Same fps as the 32-bit build (7.7M: 75/75, 30M: 64/61 orbit/stroke in Chrome); 7.7M -> 30.8M subdivides in 20 s instead of 24. The startup sphere reaches L11 (84M tris) in the browser, though past the graphics card's memory strokes slow down (Chrome) or stall (Firefox).
- Build: CMake option `CHISEL_WEB_MEMORY64` (`build-web64`); `pack-itch.sh` zips both builds and refuses two different versions.

## 2026-11-25 — Browser: sphere past 5M, SDF keeps its detail, honest memory checks
- The subdivision cap is L12 instead of L9: the startup sphere (L4) stopped at 5.2M tris; the memory checks decide now. At the cap a toast says so instead of a freeze notice for a switch that never ran.
- Web: the memory checks for level up/down and SDF count in 64 bits; past 4 GB the estimate wrapped round and "fit", so 59.4M aborted the page instead of being refused.
- Web: the safety copy before an SDF merge or remesh no longer bakes levels away to fit its 1M cap; over the cap the merge runs without a revert and the prompt says save first. A 21M sculpt used to reach the merge as its 330k L7.
- Web: SDF Detail goes up to 512 (was 320); the heap check refuses what won't fit.
- The Meshes and Retopo docks follow the window's right edge when it resizes (windowed -> fullscreen left them mid-screen); a dock dragged into the left half keeps its place.

## 2026-11-25 — SDF merge on a 62.9M sculpt: keeps its levels, reads its top, ~1 min
- A failed SDF merge says why for 12 s instead of 4.
- Desktop: the safety copy before an SDF merge or remesh no longer bakes subdiv levels away to fit a 1M-tri cap (the browser keeps the cap). A failed merge used to cost the top levels.
- The merge's GPU passes read each mesh at about one triangle per voxel, with the top levels' form projected into it; the keep-detail snap and the paint transfer read the full top level. 62.9M at R=512: the snap lands within 0.2% of a voxel of the sculpt.
- Desktop: each frame gives the merge 40 ms of GPU work instead of a fixed slice count, and a scene of 8M+ tris isn't redrawn during a merge. 62.9M at R=512: 22.5 min -> 54 s.
- Desktop: the SDF Detail steps go on past 512 to 640 and 768 (each grid ~1.8 GB at 768; the card's buffer limit still decides). 62.9M ball at R=640: 3.8M tris in 104 s, the snap within 0.1% of a voxel. The log prints the grid size and box of every merge.

## 2026-11-25 — SDF merge past 4.3 billion voxel-touches
- The distance splat runs in batches of under 2^31 voxel-touches instead of failing past 2^32 ("SDF splat overflow"). A 62.9M-tri ball at R=512 (6.8 billion touches, 4 batches) now merges; batched and single-pass results are byte-identical.
- Dev hook: `CHISEL_SPLAT_BATCH=<touches>` forces small batches.

## 2026-11-25 — Browser subdivides to 30.8M tris; level-ups use less memory

- Web: a 7.7M-tri model now subdivides to 30.8M tris in the browser (heap peak 3.6 GB under the 4 GB cap; it used to abort the page). Sculpting there runs 55–58 fps in Chrome.
- The topology cache no longer keeps a second copy of the live level's triangles and neighbour lists: the live mesh holds them and hands them back before it is rebuilt (~760 MB less at 30.8M, native too).
- Full mesh uploads stream positions, normals and mask through a 3 MB scratch instead of whole-mesh temporaries (~430 MB less at the level-up peak).
- Web: a level-up that would not fit the heap is refused with a toast instead of crashing; the estimate is calibrated against measured peaks and logged on every level-up.
- Web: an SDF merge that would not fit the heap is refused with a toast ("Go down a level first, or use the desktop app") instead of aborting the page; 30.8M needs ~1.9 GB more than is left.
- Web: a level switch to or from 8M+ tris first shows "the page will freeze for a while, please wait", then runs on the next frame, so the ~20 s build no longer looks like a hung tab.
- Dev hooks: `CHISEL_MEMTRACE=1` prints memory at each step of a level change; `CHISEL_AUTO_SAVE=<path>` saves after a `CHISEL_AUTO_LEVELS` run, which now answers the 30M+ prompt itself.

## 2026-11-25 — No more black streaks on dense models
- Stroke shading on the GPU skipped every triangle under a fixed size, so at ~60M tris thin slivers (the startup ball's pole meridians) and pinched creases lost their normals and drew black. It now uses every triangle, like the load path; tiny fans no longer get a zero normal either.

## 2026-11-24 — Clip brush: fast at millions of vertices

- The curve blend reads coarser samples the deeper a point sits, skips stretches of curve out of reach, and runs on every core on the desktop (one thread on the web). Bench (half a million points, outside of a C): 1987 ms → 433 ms on one thread; at 2M vertices a cut takes 20–200 ms on 24 threads. Landing places match the previous version to within a few pixels.

## 2026-11-24 — Clip brush: curves

- Clip now follows a freehand curve, smoothed, its ends run on to the window's edges; Alt held while dragging snaps to a straight line. The shading is the cut's own side test, so it shows exactly what will move.
- A cut point lands on a blend along the curve that widens with its depth past it, so the inside of a C folds evenly round the bend instead of tearing into walls across it.

## 2026-11-24 — Clip brush (L)

- New sculpt brush **Clip** (L, and in the brush column): drag a straight line and the shaded side is pushed flat onto it, straight into the screen, through the whole model. Ctrl cuts the other side. Mask and mirror are respected; one cut is one undo step. Vertices only move, so the edge is as crisp as the mesh is dense.

## 2026-11-23 — SDF merge: Mode / Pattern / Poles dropdowns; repeatable merges

- The merge dialog's Extractor row is now three dropdowns: **Mode** (Marching Cubes, Surface Nets), **Pattern** (Curvature nudge, Plain) and **Poles** (Walk & cancel, with an On/Off toggle). The shipped default in each reads "(default)". Keys S / G / P cycle them, O turns the pole clean-up off. Picks are remembered, Mode included; Reset settings restores them.
- New pattern **Plain**: the same relax without the curvature field. Over the 16-run suite it lands within about 1% of Curvature nudge on needless poles, a little ahead on triangle shape (hex +0.01–0.02), and its finishing step takes about 30% less time (9.5 s → 6.6 s summed over the suite).
- Poles Off leaves about 2.4 times the needless poles (predator 2121 → 4887 pairs).
- The extracted triangles are sorted before the weld, so merging the same model twice gives a byte-identical mesh. Before, the GPU's triangle order moved pole counts by up to 5% between runs.
- Dev hooks: `CHISEL_MERGE_MODE`, `CHISEL_MERGE_PATTERN`, `CHISEL_MERGE_POLES`, `CHISEL_MERGE_POLES_ON` (row indexes) for scripted merges.

## 2026-11-23 — SDF merge reports needless poles and grain

- Diagnostics: every SDF merge prints two `[sdf-pattern]` lines: poles past the minimum the shape forces (a closed shell must keep 6 × Euler characteristic units, 12 on a ball), and how well the triangle grid lines up (hex, agree, kinks). About 40 ms. Baseline at grid 128: 750–3100 needless 5/7 pairs per model against a floor of 6; up to 5% run-to-run spread from the GPU's triangle order.

## 2026-11-21 — Revert copy no longer strips other meshes for nothing; versioned release files

- Remesh / Rebuild levels on a scene too big for a revert copy used to bake other meshes' subdiv levels down anyway, then skip re-cascading them: their surface stayed at the old level over a stack at L0, and the next stroke wrote past the stack's arrays (heap corruption, crash inside the GL driver). It now bakes nothing when the cap can't be reached, as the prompt already said; a bake that stops short still re-cascades.
- Stroke tripwire: a mesh whose vertex count disagrees with its stack's current level refuses the stroke with a notice (`[stroke] REFUSED`) instead of writing into it.
- Release files carry the version: `Chisel-Weasel-vX.Y.Z-x86_64.AppImage`, `chisel-weasel-vX.Y.Z-windows-x64.zip` (holding `Chisel-Weasel-vX.Y.Z.exe`).
- Diagnostics: the remesh audit logs where its non-manifold, flipped and needle edges are; the GPU undo ring logs each grow; `CHISEL_GPU_MEM=1` lists live GPU buffers after each stroke.

## 2026-11-18 — GPU jobs past 65,535 workgroups: split into rows, refused if they can't be

- Every per-vertex / per-triangle kernel and every brush kernel now runs past 16.7M items (the old one-row cap on WebGPU and Intel GL): `gpu::dispatch_1d` folds a long count into rows, kernels rebuild the linear id, and the indirect args from `dirty_args` / `block_args` fold the same way. Big strokes at 31M verts no longer hit a dispatch-size crash; remesh above ~16.7M tris no longer reports "nothing to do".
- A dispatch too big for the device is skipped, logged once (`[gpu] dispatch REFUSED`) and counted instead of being sent; a toast says the GPU skipped part of the job.
- Remesh refuses up front when a mesh can't fit one GPU pass, and fails with the reason if its select pass was refused. The remesh failure toast now shows the reason.
- The device's per-dimension limit is captured at startup (native WebGPU 65,535 on purpose, matching the browser). Dev hook `CHISEL_MAX_GROUPS=N` fakes a small limit to exercise the folded path on small meshes.
- Shader rule added to `shaders/wgsl/CONVENTIONS.md`: never index by `gid.x` alone.

## 2026-11-18 — Object mode: five tools, gizmos, undo per mode

- Mode keys: 1 Sculpt · 2 Object · 3 Paint · 4 Retopo · 5 UV. Object mode replaces the Select button.
- Object dock: A Select (pick, drag moves, RMB scales, Q/E turn) · W Move gizmo · I Insert (shape tab, Q/E cycle, + appends a mesh file) · S Scale gizmo (per axis) · R Rotate rings (Shift = 5° steps). Ctrl+A selects all in Object mode.
- With Mirror off, moving one half of a symmetrized pair moves that half alone (with a notice); it can't cross the mirror plane.
- Undo is per mode: Ctrl+Z in Sculpt/Paint takes back strokes only, in Object mode moves/scales/turns and dock deletes/renames only. A stroke made before a turn comes off cleanly on the turned mesh; each mesh logs its transforms and old stroke positions are carried into the current pose. Ctrl+Z with nothing left in this mode says which mode has something.
- Strokes after a turn or an uneven scale on a subdivided mesh no longer vanish at the next level switch: the surface frames are rebuilt as soon as the gesture ends.
- The pose brush's hinge moves with its mesh under transforms.

## 2026-11-18 — Origin gizmo in Select mode; zoomed-out clipping

- Select mode shows the world origin: X / Y / Z in red / green / blue, positive axes only, a fixed 80 px on screen, over the model and under the panels.
- Zooming out on a large model no longer slices its back off: the depth range grows with the zoom (orthographic past distance ~33, perspective past 50); unchanged below that.

## 2026-11-18 — Select mode: Shift+Q / E turn in 5° steps

- Shift+Q / E turn the selection 5° per press (repeats while held), each press one undo step. Looking down an axis (within ~20°) the turn snaps to that exact world axis, so 18 presses make a clean 90°; a notice shows the running total. Plain Q / E still spin continuously.

## 2026-11-18 — STL import; Append greyed for .chisel

- Open and drag-and-drop read STL, binary or ASCII: corners welded by exact position, flat slivers dropped, normals recomputed. Z-up files are stood upright. Web file picker takes .stl too.
- STL export (sculpt and retopo) writes Z-up, so slicers stand it upright; it used to land on its side. Older Chisel STLs, written Y-up, still import the right way up.
- Open dialog: "Append to scene" is greyed and unticked while the file type is .chisel, with a tooltip saying only imports append; the tick comes back when a mesh type is chosen.

## 2026-11-17 — Level-down on huge models: a fraction of the memory, and the browser no longer dies

- Going down a level walks every level as positions only and borrows the cached topology instead of copying it, freeing each level as it passes. On a 14.8M-vert L6, natively: peak +3.8 GB -> +1.9 GB from cold, +0.2 GB warm; identical result.
- The level-down's undo copy keeps the displacements only; frames are rebuilt on undo (4x smaller: 849 -> 212 MB there). Undo comes back within float rounding of the frames instead of bit-exact.
- The cascade's frame rebuild borrows the topology too instead of copying it.
- Web: heap ceiling 2 GB -> 4 GB. A level-down that still won't fit is refused with a notice up front, instead of an allocation failure aborting the page.
- The level-down log line reports memory before, peak, an estimate and the undo copy size. Dev hooks: CHISEL_AUTO_SUBD=-n steps down, CHISEL_AUTO_UNDO=1 undoes and compares the top surface, CHISEL_AUTO_COLD=k measures a cold descent, CHISEL_AUTO_LEVELS="+-" plays a level sequence.

## 2026-11-17 — Clay at grazing angles no longer tears holes

- A crushed fan's zero normal was normalized into NaN in the screen buffers; the brush's disc average let NaN past its background test, and the whole dab's square went to NaN positions (holes in the app, verts at the origin on export), spreading through later dabs and smooths. Screen-buffer shaders (GL + WGSL) now write zero there, every plane-cache reader refuses non-finite values, and a dab with a non-finite anchor is skipped and logged.

## 2026-11-17 — Sliders: Q / E steps, faster [ ], a speed for the absolute pen

- With a slider key held (S, W, A, spacing), Q and E step its value down and up, 1.6x the size keys' step and a share of the current value; the drag carries on from there. Retopo's rings and density go one notch per press, and Q / E don't fire the wand or erase mid-drag.
- [ and ] step the size 2/3 further.
- Slider speed is now two settings: "slider speed" (mouse and relative pen, default 1x) and "pen slider speed" (pen in absolute mode, default 4.5x, up to 8x).

## 2026-11-17 — Slider drags: the ring follows an absolute pen, slider speed setting

- With a pen in absolute mode (Relative pen off), a slider drag (S, W, A, ...) moves the brush ring with the tip while the value changes; the readout stays where the drag began. On release the ring is already where the next stroke lands, instead of jumping there from the grab point.
- A relative pen (Chisel's Relative pen, or the tablet plugin's cursor lock) still holds the ring on the grab point; mouse drags are unchanged.
- The pointer no longer flashes for a frame when a slider drag ends.
- New in the burger menu, under speed falloff: "slider speed" (0.25x to 4x, default 1x) scales how far a drag moves every value slider, mouse and pen alike. Saved with the settings.

## 2026-11-17 — Rebuild subdiv levels

- New in the Settings menu, under Delete subdiv level: a level-count slider and "Rebuild subdiv levels", for a dense mesh with no levels under it (an import, or the result of a remesh or SDF merge).
- It remeshes down to a coarse base, subdivides back up, and shrinkwraps each new level onto the original along its normals; the base is then fitted so the top reproduces the surface. Paint is carried over.
- The SDF merge dialog has a "Levels after" row (key L): rebuild that many levels straight after the merge, keeping the merge's triangle count at the top.
- Small features don't survive at the lowest levels (a coarse cage can't hold an eyelid); they come back from the middle levels up.
- Remesher: an explicit coarser target now reworks the whole mesh, and a rebuild keeps iterating until it is within 1.2× of the triangle count it aims at.
- Undo is cleared by a rebuild; the rescue copy brings the old mesh back, as after a remesh.

## 2026-11-16 — v0.4.0: the app is now called Chisel Weasel

- Window title, dialogs, web page title, installed-app name, launcher, README and MANUAL say Chisel Weasel.
- Release files are now `Chisel-Weasel-x86_64.AppImage` and `chisel-weasel-windows-x64.zip`.
- Unchanged: the `.chisel` file format, the settings folder, the `chisel` program name and app id, the icon.

## 2026-11-16 — Linux AppImage: one build for X11 and Wayland

- The AppImage was X11 only (the CI image's GLFW 3.3), so on a Wayland desktop it ran through XWayland: no Relative pen, no Pen lift height, and pen slider drags that jumped. CI now builds a static GLFW 3.4, which carries both and picks at start-up: Wayland in a Wayland session, X11 elsewhere.
- A Wayland start that fails (old or missing libraries) retries on X11. `--x11` forces X11.
- The Wayland protocol glue is regenerated with the 1.18 scanner, so it builds on the CI image and runs on any libwayland. The protocol XML files sit beside it.
- The AppImage does not carry the Wayland client libraries where the host's would be shadowed (the host's Mesa shares them); a copy is used only on a host that has none.
- X11 window on a Wayland desktop: a pen can't be captured for a slider drag there, so every move read as the offset from the window centre and the size ran to its maximum. The drag now only hides the cursor, and with the relative pen plugin running it takes the plugin's cursor lock, as the Wayland window does.

## 2026-11-16 — Native Windows: pen path from the tablet's reports back, slimmed down

- Reverts the removal below. Without PenPath, a pen in the driver's Mouse mode fell back to the Windows pointer history. Its lookup sometimes missed and handed one frame the whole hover path since the last stroke (up to 63 points), drawn as a dotted line joining two strokes, seen when the next stroke started above the last one. PenPath had been building the tablet's path in Mouse mode as well, not only for the relative pen.
- PenPath is kept, on a diet: the scale is the one the WinTab context states, only each axis's direction is learned (sign of report step x pointer step over a few frames), no least-squares fit. Without a stated scale the pointer history is used as before.
- A frame with a single tablet report now also replaces the pointer history's path.

## 2026-11-16 — Native Windows: pen path from tablet reports removed

- The relative pen's stroke was rebuilt each frame from the tablet's own WinTab reports, with the scale from report units to pixels learned by a fit. The fit was fragile (a wrong lock after 0.3 s, 808 s to lock in another run) and never held with the driver in Mouse mode. The stroke now goes through the cursor, one point a frame; fast curves at low frame rates come out a little straighter.
- A plain pen is unchanged: it keeps Windows' pointer history.
- WinTab packets no longer carry positions. The Erase-button pan is decided on any pen report arriving, as before on positions.

## 2026-11-15 — Web: the pen's lower side button pans without Windows Ink (Chrome and Edge)

- With Windows Ink off the browser is handed a plain mouse, and the lower side button set to "Erase" in the tablet driver sends the page nothing at all, so the Erase pan only worked with Ink on. With the tablet connected (Menu > Pen pressure without Windows Ink) Chisel now reads the button from the tablet's own report and holds the middle button while it is down, whatever the driver maps it to.
- While it is held, wheel events are kept from the app (the driver's own Pan/Scroll would zoom), and so is the tip's press: touching down mid-pan starts no stroke.
- The Erase pan with Ink on is unchanged; both feed one middle button.
- The button pans even when the driver maps it to something else, which then happens as well.
- Firefox has no WebHID: there the pan still needs Ink on and the button on Erase.

## 2026-11-15 — Relative pen: checkbox shown greyed out on X11

- Burger menu > Relative pen was hidden on native Linux without the Wayland tablet protocol (X11, and the AppImage), where nothing is behind it. It now shows greyed out and unticked, with a tip pointing at the tablet driver's own relative mode. The saved setting is left alone.

## 2026-11-15 — Web: pen pressure without Windows Ink (Chrome and Edge)

- With Windows Ink off, or the tablet driver in Mouse mode, the browser is handed a plain mouse and no event carries pressure. Chisel can now read the pressure from the tablet's own USB reports (WebHID), next to the Wacom driver. Position and buttons stay the mouse's.
- Menu, under Relative pen: **Pen pressure without Windows Ink**. One click, pick the tablet in the browser's prompt; the browser remembers it, so later visits connect by themselves. Shown only in Chrome and Edge on Windows.
- Only the One by Wacom report layout is decoded (measured on 056A:037B: pressure 0..2047, wrapped in report id 220 next to the Wacom driver). Other tablets' reports are ignored.
- Not available in Firefox (no WebHID). Inside itch's frame it needs the frame to allow HID: unchecked.

## 2026-11-15 — Web on Windows: sticky stroke start, pen slider drags, keyboard focus

- Relative pen, Firefox on Windows: the cursor stuck at the start of a stroke. Windows holds back the pen's moves for a moment after every pen-down (mean 30 ms, up to 130 ms in the 2026-11-13 probe logs, Chrome and Firefox alike); a hold of over 100 ms read as a lift, so the stroke's first moves were dropped and 40 ms more went to settling. The rule Chrome already had (silence alone is no lift, only a hop of over 40 px after a pause re-anchors) now covers every browser on Windows. The hold itself is Windows' and is there with a plain pen too.
- Slider drags (S/W/A/E) with a plain pen: no pointer lock for a pen. A pen under a browser lock sends jumpy deltas; unlocked, the shell feeds its position steps, as it already did for the relative pen. The pen's own pointer wanders during the drag.
- Slider drags with a plain pen lifted and put down elsewhere mid-drag: the hop no longer goes into the slider (the web side of the entry below).
- Shell: the page takes keyboard focus on any press. On itch (v0.3.10, Chrome on Windows) Ctrl+D bookmarked and Alt-drag did not orbit; every key listener sits on the frame's window, which hears nothing without focus. Unverified as the cause.

## 2026-11-15 — Slider drags: a pen lifted mid-drag no longer jumps the slider

- Slider drags (S/W/A/E) with the pen lifted and put down elsewhere mid-drag, to reach further: the hop to the new spot went into the slider. The slider now moves only while the pen moves.
- Windows: the first report after WinTab says the pen left or came back only moves the drag's baseline, relative pen or not.
- Linux (Wayland): the drag only honoured an anchoring owed when it began; it now also owes one for a lift during it.
- Windows: a relative pen's slider drags go at the pen sensitivity, as on the web and on Linux. The false `POINTER DID NOT RETURN` line after each of them is gone.
- Dev: `[slider] pen lift mid-drag` log line, temporary.

## 2026-11-14 — Native Windows relative pen: Erase button pans, menu hover, pen path scale

- A pen side button set to Erase in the tablet driver pans, as the middle button. WinTab names the tool on every report (cursor 2 of each three is the eraser), so the eraser in range holds the middle button and the pen tip coming back, or everything leaving range, lets it go. No timing guess, unlike the web. A pen with a real eraser end pans the same way while that end hovers.
- Menus hovered at the pen tip, not at Chisel's cursor, whenever the tip was outside the window or had just come back in (ImGui's backend falls back to the OS pointer there). Chisel's cursor is now handed to ImGui every frame while the relative pen drives.
- `PenPath` takes the size of its scale from the WinTab context (1 px per unit here) and learns only the direction, from four frames of motion. The full fit took 7 s to lock in one run and 808 s in another. The fit still overrules a stated size it disagrees with and still drops the scale when the pointer stops following the reports.
- Dev: `[tablet] cursor`, `[tablet] eraser`, `[tablet] WinTab units` log lines, temporary.

## 2026-11-14 — Pen lift height: switch, always shown, settling after a return

- Burger menu > Pen lift height is now a checkbox (off by default) above the slider. Off, the pen is never let go by height, so the line can be set, or a too-low one undone, without the pen dropping out on the way to the slider.
- Checkbox and slider show wherever the Wayland tablet protocol is bound, before any pen has been near the tablet, so the mouse can set them. A pen that reports no height leaves them without effect (the tooltip says how to tell). The slider's "100% = off" position is gone.
- Stock kernel tablet driver: the cursor jumped after the pen came back into range or landed from above the line (36 jumps in one session, every one straight after a return, none mid-hover). With lift height on, for 8 reports after the anchoring a step over 40 px only anchors; counted in reports, no clock. The report that brings the tip down is judged too (quick taps out of a lift landed 100-250 px off), then the stroke owns every step.
- Slider drags (S/W/A/E) that begin right after a return honour the owed anchoring and the same settling: the pen's leftover travel had gone into the slider (brush size 35.7 -> 107.8 in one drag).
- Dev: `[relpen] settling` and `[relpen] slider drag` log lines, temporary.

## 2026-11-13 — Relative pen: Chrome on Windows; native Windows (unfinished)

- Web, Chrome and Edge on Windows: the cursor no longer snaps to the pen tip after every stroke. Chrome sends one mouse-type move at the tip after each pen-up, which read as the mouse taking over; a mouse event within 100 ms of a pen event is dropped while the relative pen drives.
- Web, same browsers: slow moves are no longer eaten. A pen held still sends nothing there, so 100 ms of silence is no lift: after a pause only a hop of more than 40 px re-anchors, with no settle window.
- Web, Windows, any browser: a pen side button set to Erase in the tablet driver pans, as the middle button. Chrome never hears the driver's Middle Click, and a hovering eraser carries no button bit in Chrome or Firefox; the pen swapping to the eraser tool and back (leave and re-enter within 5 to 14 ms) is the signal. A guess from timing: a pen that leaves range with the button held comes back as the plain pen.
- All three are behind a user-agent check; other browsers and systems are unchanged. Not built yet (written on the Windows box, tested as a patch to the v0.3.10 `chisel.js`).
- Native Windows, unfinished: Relative pen and pen sensitivity in the burger menu. The OS pointer stays under the tip, hidden, and its moves step Chisel's own cursor; it re-anchors when WinTab reports the pen entering or leaving range, never by the clock (clock rules read every long frame as a lift and cut a stroke into chords). Sliders hold the cursor on the grab point; the mouse taking over carries on from Chisel's cursor.
- Native Windows: WinTab packets carry position, and the pen's stroke path is rebuilt from them (`PenPath`, scale learned from the OS pointer). No denser than before for a plain pen: the pen reports about 130 times a second, 1.7 a frame at 75 fps.
- Measured: no stall inside strokes (1481 sculpt frames, worst 14.4 ms); the slow frames are level switches. Fast pen strokes come out in straight pieces at the pen's report rate; left as is.
- Dev: `[relpen] re-anchor` and `[penpath]` log lines, temporary.

## 2026-11-13 — Relative pen on native Linux (Wayland)

- Burger menu > Relative pen now also on native Linux under Wayland (shown only where the compositor's tablet protocol is bound): driver in absolute mode, Chisel steps its own cursor, sensitivity as on the web.
- Lifts come from the compositor's proximity events, no clock. The first report after a return repeats the spot the pen left, so the first two only anchor.
- Sliders drag at the pen's sensitivity and hold the cursor at the grab point; a pen returning after the mouse carries on from the mouse's spot; pointer and pen cursor hidden, ImGui draws the arrow over UI.
- Not in the AppImage (X11 build) or on X11 sessions yet. Windowed: a tip that leaves through the window edge can still jump on return; fullscreen is clean.
- Dev: `[relpen]` proximity / re-anchor / hop lines, temporary.
- Pen lift height (native Wayland, pens that report hover height): above the line the pen counts as gone and the cursor holds, absolute or relative; a relative pen carries on from there when it comes back down. Slider in the burger menu with a live height readout (the tablet reports steps, not mm: hold the pen at your height and read it). Off by default. Stock KDE has no such setting.
- Dev: `[lift]` lifted / landed lines with heights, temporary.

## 2026-11-13 — Relative pen (web)

- Burger menu > Relative pen (off by default): the pen moves Chisel's own cursor like a mouse, so the tablet driver can stay in Pen (absolute) mode and the browser still gets pressure. Lift the pen out of range and put it down elsewhere: the cursor carries on from where it was.
- Pen sensitivity (0.25x to 4x) scales its steps. Sliders hold the cursor at the grab point with no pointer lock; Chisel draws the arrow, the OS pointer stays hidden under the tip.
- A click only reaches Chisel while the tip is over its window (said in the tooltip): fullscreen, or map the tablet to the browser window.
- Chromium on Wayland draws its own pointer for the pen and ignores the page hiding it; Firefox hides it.
- Lifts in Chrome: it re-enters with a stale sample at the spot the pen left, which glued the cursor to the tip. A new pointerId now counts as a lift, and the first 40 ms back only re-anchor.
- Dev: `[relpen]` console lines (pointer type changes, re-anchors), temporary.

## 2026-11-13 — Windows round-trip fixes merged; one brush feel for mouse and pen

- Mouse and tablet profiles removed: one brush feel, one Max effect (a mouse dab is 0.6 of it). The device only picks the pressure source, and switching is silent (no toast). Settings move to `[brush]`, migrated from the old profile.
- Windows: pen side buttons come from WinTab instead of the driver's clicks (the driver dropped 7–14% of presses in Mouse mode).
- Windows sliders: the capture is taken after the poll, so stale queued moves no longer read as a size jump; the release settle is gone; with the pen driving (driver in Pen mode) the slider hides the cursor and reads deltas instead of capturing it, so it no longer snaps to 0 or 100.
- Ring cursor no longer swings or snaps after a stroke: the screen planes stay readable across the stroke-commit refresh (Windows GL lands them one per frame).
- Windows GL: screen-buffer readback through a staging buffer (about 3.2M verts/s, Linux range).
- Windows: borderless fullscreen; the pen is detected on proximity (WT_PROXIMITY), not on the first click.
- Web build linked again (a Windows-only probe sat inside a native-only block).

## 2026-11-12 — Second trip to 62.9M fits; level undo keeps mirror pairs; Windows round-trip fixes

- Crash fixed: up to 62.9M tris, down a level, up again ran out of graphics memory. Stroke, snapshot and cascade scratch past twice the biggest mesh is freed after a level switch, and a level too big for the GPU rebuild drops the cascade's tables first. 10 GB card: 2.35 GB held at 15.7M after the visit (was 4.8), the second 62.9M holds what the first did; both backends.
- Ctrl+Z on a level change kept the old level's mirror map: it went to the GPU at the wrong size and the sculpt was re-paired by position (on Windows 937k of 17.9M verts kept a twin). The rebuilt level's own map is used now; stepping down no longer re-pairs the base cage from projected positions either.
- A brush key pressed mid S/W/E/R drag no longer stamps the new brush's strength, hardness and spacing onto the old one.
- Back to Edit mode no longer re-sends the active mesh (adjacency, mirror map, buffers); an insert did it twice.
- Retopo Points: three points, then the first again, close a triangle.
- Drag and drop: the prompt offers Add (A) beside Replace for meshes, as a glass dialog in the modern skins.
- Export with maps ticked but nothing baked says it wrote geometry only.
- Log lines: `[export]` (what was written), `[insert]` preview/commit ms, `[window]` size, scale and fullscreen changes.
- Dev: `gpu-wedge-test.py` (root) takes `LEVEL_UNDO=1` for the Windows sequence.

## 2026-11-11 — Graphics memory setting; live GPU buffer ledger

- Crash: up to 62.9M tris, down a level, up again aborted on native WebGPU ("Not enough memory left"). Revisiting a stored level is rebuilt on the card (the GPU cascade), which keeps its own tables and scratch: about 1.6 GB extra at 15.7M tris, about 6 GB at 62.9M.
- Settings > Graphics memory: 2 / 4 / 6 / 8 / 10 / 12 / 16 GB, default 4. No API reports it (WebGPU hides it, GL is per vendor), so the user says. Table `kMemoryRows` in `include/gpu/gpu.h`; only the 10 GB row is measured, the rest are extrapolated from it.
- The GPU cascade runs only up to the table's size for that card (37M tris at 10 GB); past it the CPU replay does the same job (13 s at 62.9M, against 30 s for a first build).
- The skull prompt's line comes from the same table (93M tris at 10 GB, 32M at the default 4) instead of a fixed 30M, and names the setting.
- Dev: `CHISEL_GPU_MEM=1` prints every live GPU buffer summed per creating source line after each level switch (`include/gpu/gpu_memtrace.h`; `create_buffer` records its call site).
- Still open: the second trip up to 62.9M runs out of memory even on the CPU replay. Grow-only working buffers stay sized for the biggest level visited (4.8 GB held at 15.7M after a visit, 1.3 GB fresh).

## 2026-11-11 — 63M triangles fit: the pick pass lost its flat copy of the mesh

- The pick buffers (depth, normal, triangle id, barycentrics, drawn at pen-down) used a flat, de-indexed copy of the whole mesh: 48 B/tri, refilled by a compute pass over every triangle at each pen-down and stroke commit. At 62.9M tris that was 6.8 GB.
- Now the pass has no vertex buffers. Its vertex stage reads the working index list, positions and normals by corner number (same pattern as the textured draw); triangle id and barycentrics come from the corner number. The copy, its four buffers and the expand kernel (GLSL + WGSL) are deleted.
- Measured on an Arc B570 (10 GB), fresh sphere at 62.9M tris: graphics memory 14 GB -> 6 GB, nothing spilled to system RAM; mesh draw 650 ms -> 17 ms a frame; strokes land. At 15.7M tris: 3.5 GB -> 1.8 GB.
- Native WebGPU reaches 62.9M too (it aborted on that copy's 2.26 GB buffer), so its size guards go back to 12 B/tri, which is now the real biggest buffer.
- Triangle ids are whole numbers end to end; they used to pass through a float, exact only up to 16.7M.

## 2026-11-11 — 63M triangles: skull prompt, sliced draws, WebGPU guard

- Ctrl+D from 15.7M to 62.9M tris could reset the graphics driver (Intel xe, 640 ms per GPU job). Measured: the level switch is innocent; the per-frame mesh draw was one job of 500 to 670 ms.
- Why it is that slow: the level needs about 14 GB of graphics memory on a 10 GB card (8.6 GB on the card, 5.4 GB spilled to system RAM). About 6.8 GB of it is the flat copy of the mesh the pick buffers draw from. Not fixed here.
- Going up a level past 30M tris now asks first: "Subdivision Levels Critical", Proceed? Y (Yolo) / N (Nope), with a flashing skull, in every skin.
- GL: whole-mesh draws (`gpu::draw_sliced`, `gpu::draw_indexed_sliced`) go out in runs of 4M tris with a flush between, so no single job nears the limit. Same frame time (about 650 ms at 62.9M), no reset. WebGPU draws in one go: a render pass is one submission.
- WebGPU: the subdivide and remesh size guards count the biggest real buffer (36 B/tri, the flat pick copy) instead of 12 B/tri, so 62.9M is refused with the usual toast instead of aborting on a 2.26 GB buffer.
- Dev: `CHISEL_LEVELTRACE=1` prints CPU time and GPU wait for each step of a level switch and the six frames after it; `CHISEL_DRAW_SLICE_MTRIS=<n>` sets the run length (0 = one draw).

## 2026-11-11 — New file browser for every native dialog

- One dialog (`src/file_browser.cpp`, an ImGuiFileDialog subclass) for Open, Save, Export, UV exports, Brush Alpha and the folder pick.
- Places pane: Home, Desktop, Documents, Downloads, Pictures (by their real names on Linux), drives, bookmarks (+ adds the folder you're in), recent folders. Right-click removes a row; Reset brings removed Places/Drives back. Kept in `places.txt` beside the settings.
- Back / forward / up (Alt+arrows), an address bar of clickable folders (click its empty end or Ctrl+L to type a path), new folder, search; icons per file type, no `[Dir]`/`[File]` tags.
- Dialogs open in the folder last used. Burger menu > Default folder sets the fallback (built-in: Desktop/chisel-sculpts); only a picked one gets a Places row.
- The name field has the keyboard as the dialog opens. Typing lights the first file that starts with those letters; the rest of its name shows in grey and Tab fills it in (the name only, not the extension). Open: Enter opens the lit file. Save: Enter saves exactly what was typed.
- `+` next to OK in save/export dialogs: saves the next numbered copy (`_001`, `_002`), same numbering as Save +, now one shared function (`next_incremental_path`).
- Folders sort on top and `..` stays the first row under every sort. Esc closes the dialog even while typing a name.

## 2026-11-11 — Slider release returns the cursor on the native WebGPU build (Wayland)

- After a size/strength/hardness drag the cursor reappeared at the **previous** drag's start, to the pixel, on the native WebGPU build only; GL was fine.
- Cause: the compositor (KWin) keeps every pointer-warp target as the window's lock hint and applies it when the next lock ends. Vulkan frames queue in the compositor, so the unlock lands a frame late and the release-time warp arrives while the pointer is still locked: it moves nothing and becomes the next release's target. GL frames don't queue.
- Fix: the drag start is requested right after the capture (`slider_hint_start`, `src/input.cpp`), so the hint held at release is the right one.
- Same mechanism as the 2026-10-27 jump after an orbit edge wrap: the wrap's warp left its target behind.
- Scripted check (virtual mouse and keyboard, protocol trace): before, WebGPU 1 of 6 drags returned, GL 6 of 6; after, 12 of 12 on both, across normal drags, key taps, 20 ms drags and drags straight after an orbit wrap.

## 2026-11-10 — File dialogs remember their sort, hide dot-files

- Sort order now survives restarts: the file list's table id was hashed from a memory address that moves every launch, so `imgui.ini` never matched it (and gained an orphan `[Table]` entry per run). Fixed id in the vendored dialog; all dialogs share one remembered sort.
- First run starts on Date, newest first; one click on Date gives newest first (was two).
- Every dialog (Open, Save, Export, UV exports, Brush Alpha) hides dot-files and dot-folders.

## 2026-11-10 — Pen-down hitch at 16M tris gone (native, both backends)

*Measured on the native wgpu build, Arc B570, Mesa anv: frame log over real strokes, plus a self-running copy benchmark.*

- Every stroke at L7 (7 864 322 verts, 15.7M tris) opened with a ~110 ms frame; at L6 (4M tris) there was none, and mid-stroke L7 held 13.3 ms. A new pen-down probe put all of it in two whole-mesh buffer copies: the stroke's normals snapshot and the undo positions snapshot, 54 ms of CPU each, with the GPU done in about 1 ms.
- The cost follows the copy's exact byte count, not the amount of data. 90 MiB: 0.02 ms. 90 MiB + 24 bytes (this mesh's array): 52 ms. 45 MiB + 12 bytes: 52 ms. 80 MiB + 24: 0.03 ms. Same on a blank buffer in an empty scene, so it is not memory pressure or mesh state. The driver's rule is unknown; the time is spent recording or submitting the command.
- Fix: the WebGPU backend's one copy routine (`encode_copy`, both `copy_buffer` overloads) sends a body that is a whole number of 64 KiB and a tail under 64 KiB. Benchmark: 52 ms -> 0.02 ms. Real strokes at L7: first frame 110 ms -> 13.5 ms, 13 strokes in a row.
- GL had the same hitch (first frames of 107-181 ms at L7 in a frame log), so `gl_backend.cpp` splits its copies the same way (`copy_split`). After the fix GL was judged by feel only, over 44 strokes at L7: better, no frame log taken.
- **Still there:** the first stroke after arriving at a level opens with a one-off ~200 ms frame (was ~325). The probe puts it in the first dab, before render; not split further.
- **Not checked:** other vertex counts (only this one size was known bad), the web build (Chrome on the same driver would likely have hit it; not rebuilt or run), other GPUs. The copy benchmark never ran on GL.
- Dev hooks, inert unless set: `CHISEL_PENDOWN=1` times the first three frames of each stroke step by step, draining the GPU after each, so it slows strokes and is not for feel tests. `CHISEL_COPY_TEST=<level>` (with `CHISEL_COPY_TEST_MB` / `_EXTRA` for a blank buffer) times copies at a range of sizes and exits. `CHISEL_AUTO_SUBD` drops requests that land while a level is still building, so reaching L7 by script needed a manual Ctrl+D.

## 2026-11-10 — Smooth brush keeps poles even

*Checked by hand on the native GL build: smoothing over poles after an SDF remesh, wireframe on.*

- Smoothing after an SDF remesh made the poles show again. The brush moved each vert toward the plain average of its neighbours, the same rule the SDF relax dropped today: it packs the tris at 5-edge verts tight and spreads those at 7-edge verts.
- `smooth_apply` (both twins) now weighs each neighbour by the surface it owns, squared, as `relax_to_field` does. On an even mesh the weights are equal and it is the plain average, so the brush is unchanged there.
- Rule simulated over a whole remeshed model (tilted plate, mirrored), as a stroke can't be driven headless. Share of surface owned by 5-edge verts, as remeshed 0.69: old rule 0.50 after 9 passes and 0.46 after 30; new rule 0.68 and 0.67. Tri area spread at poles, as remeshed 0.14: old 0.33 and 0.40; new 0.16 and 0.19.
- It holds an even layout; easing an already pinched mesh back out was not measured.
- Cost not measured: a smoothed vert now reads its neighbours' tris as well, about a dozen times the reads per vert per pass. If big brushes on dense meshes or the web build feel it, the fix is a per-vert area buffer.
- GL compiles; `tools/check-wgsl.py` 74/74 clean under Tint. Web build not rebuilt or run in a browser yet.
- **Not changed:** the pen-up autosmooth (`stroke_smooth_apply`) still uses the plain average, one gentle pass, so it still tightens poles slightly. Retopo Smooth's odd verts use the plain average too (the likely cause of islands tightening toward their centre); not touched yet.
- **Tried and dropped:** weights from a vert's own tris only (no neighbour rings, much cheaper). Area squared got about two thirds of the way; higher powers went unstable.

## 2026-11-10 — SDF remesh: triangles at poles match the rest in size

*Checked by hand on the native GL build: wireframe, then brushes on the remeshed result.*

- The relax averaged a vert's neighbours evenly, which packed the tris at 5-edge verts tight and spread those at 7-edge verts wide: they owned 0.56x and 1.42x the average surface, where equal-area tris would give 0.83x and 1.17x.
- The last relax (`relax_to_field`, `even_area`) now weighs each neighbour by the surface it owns, squared, for 8 passes. A vert is drawn toward neighbours with too much surface and lets go of those with too little.
- Headless, grid 128, eight models plain and mirrored (predator shown): 5-edge verts 0.56x -> 0.76x, 7-edge verts 1.42x -> 1.16x; tri area spread (CV) at poles 0.34 -> 0.12, elsewhere 0.16 -> 0.10.
- Trade-off: worst-1% triangle angle 39 -> 34 degrees (it was 31 before the pole walk). Watertightness and drift from source are the same on and off. Cost: a few tens of ms.
- No brush code changed. A dab now catches a similar number of verts at a pole as elsewhere, but a 5-edge vert still averages five neighbours, not six, so the smooth brush can still differ there.
- Not on the Surface Nets mirror path, as with the pole walk.
- **Tried and dropped:** plain (unsquared) surface weights and the area-weighted centre of a vert's own tris both stopped about halfway; pushing each tri straight toward the mean area blew up under the Jacobi update.
- Dev hook: `CHISEL_EVEN_ITERS` (0 = old neighbour average). The headless A/B runs used `xvfb-run` with `WAYLAND_DISPLAY` unset: no window, software GL, about 7 s a run.

## 2026-11-10 — SDF remesh: fewer poles

*Wireframe checked by hand on the native GL build.*

- A pole is a vert without exactly six edges. The SDF remesh left about a quarter of all verts as poles, nearly all of them needless 5-edge/7-edge pairs side by side.
- New pass after the valence flips (`reduce_poles`, `sdf.cpp`): a pair can be moved one step by a flip that costs nothing, and two pairs that meet cancel. Pairs walk on a coin toss for up to 30 rounds; a vert takes one flip per round and its neighbourhood is re-relaxed onto the field before the next. Vertex count never changes.
- Headless, grid 128, pass off vs on: predator 23.5% -> 10.4% poles, trollface 25.2% -> 10.9%, tilted uv48 25.1% -> 8.3%, wedge 22.5% -> 7.7%, tilted plate 9.4% -> 5.2%. Worst-1% triangle angle rises from about 30 to about 38 degrees. Mirror merges gain the same.
- Watertightness is the same on and off over eight models, plain and mirrored. Three runs fail either way: `cube-insert` and `ico5-lumpy` unmirrored (92 and 4 non-manifold edges), `blade-thin` mirrored (merge refused).
- Cost: the finishing step takes about half as long again (predator: whole merge 1.1 s -> 1.35 s), and it grows with vert count.
- Not on the Surface Nets mirror path, whose left/right pairing is by position.
- **Tried and dropped:** steering the walk toward flat ground (Hessian curvature) and toward opposite poles (a screened potential). Both ended with more poles than the coin toss, so leftover poles are fewer but not better placed.
- **Why it stops near 8%:** marching cubes lays the surface out in patches whose triangle rows run different ways, and the remaining poles are the borders between patches. Removing those means re-laying the verts along one direction field (the Instant Meshes approach). Not started.
- Dev hooks: `CHISEL_POLE_ROUNDS` (0 = off), `CHISEL_POLE_P` (coin, 0.5), `CHISEL_POLE_Q` (stretch cap, 2.5). Console: `[sdf-flow] poles N -> M of V verts`.

## 2026-11-10 — Retopo: Points (V)

- Points tool in retopo mode (V, rail button after Contours): click four points on the model and they become a quad.
- A built vertex under the pointer (orange dot) is used instead of a new one, so quads join onto islands; islands a quad touches merge.
- Any click order works: a crossed order is put back in order, and the quad faces outward. Each quad is one undo step.
- Mirror: a twin quad on the other side; points dropped within a few pixels of the middle snap onto it and are shared.
- Click a placed point again to drop it; Ctrl+Z drops the last one first. A quad that would lie over another is refused, and only the 4th point is dropped.

## 2026-11-09 — Autosave, File menu, recovery after a crash

- Autosave (desktop): after a minute with hands off, or after 5 minutes of unsaved work at the next pause. The main thread only copies the scene; a background thread writes it.
- One file per session in the settings folder's autosave/, replaced in one step each time, so a crash mid-write keeps the last copy. The newest 3 ended sessions are kept; a real save deletes the session's file.
- After a crash or an unsaved close, the app still starts normally; the work waits under File > Recover. Recovered work opens untitled.
- File menu on the project name, top left: New, Recents, Recover, Save, About, Exit. The browser gets New, Save and About.
- New asks Save & New / Discard / Cancel when there's unsaved work. Esc in the browser now asks the same, instead of a Quit that did nothing.
- The status dock's title row reads "Chisel" and the release (v0.3.8); the file name lives on the File button. About keeps the full build string.
- Modern skin only for the menu and title row; the other skins are listed as owed.
- Saving now checks the final flush, so a full disk reports a failed save.

## 2026-11-09 — Paint mode: Stipple (R), Blend (G), D for the brush

- Stipple in Paint mode: colour stamps with random spin, size and opacity, and Scatter. Its own knobs, under the colour wheel on right-click and in the tool dock.
- Two colours (with Scatter on): copies alternate main and second colour, half each.
- Blend: a directional blur. Colour is taken only from behind the stroke, so it drags the way you move. Mirror smears both sides outward. On Density it smooths.
- Smooth mixes colours further: two passes per dab instead of one.
- D in Paint mode goes back to the plain brush from the bucket, picker, Stipple or Blend.
- Sculpt Stipple added to the shortcut card.

## 2026-11-08 — Stipple brush (R)

- New sculpt brush for fine detail: each dab is a Draw stamp of the current alpha, landed on pen-down, with random spin, size and depth per stamp.
- Scatter turns one dab into several smaller copies spread over the brush ring, so the Round dot alone makes a pore field.
- Options on right-click (every skin) and in the tool options dock (Modern, DOS). Saved with the settings.
- Strength is per stamp: Stipple skips the spacing compensation and the speed falloff. A frame lays at most 256 scattered stamps.

## 2026-11-08 — Retopo's Export opens the export window

- Export on the Polygon Layers dock no longer saves an OBJ beside the project without asking. It opens the same Model and Textures window as UV mode: GLB, OBJ or STL, with any baked maps.
- The two docks' export buttons now share one size and the same lighter icon: UV mode's is 10% smaller, retopo's grew to match.

## 2026-11-06 — SDF merge: Close holes, closed holes take their colour from the rim

- Close holes in the merge prompt (H): Normal, More or Most sets how wide a gap a paper-thin model's wrap seals. Solid models ignore it.
- A closed hole's patch fades in from the colours around its rim, using small cells of free texture space, instead of showing flat copies. Patches covering over a tenth of the mesh are left alone: that's a mirror merge's missing side, not a hole.
- A few stray specks with no colour source no longer send the whole texture through the repack, which shrank it to as little as 79%.
- Triangles across a texture seam stay inside the source triangle they read, so they stop reaching into empty texture.
- `CHISEL_AUTO_QUIT` now ends a scripted merge, as it does a scripted remesh.

## 2026-11-06 — Remesh follows Mirror X, and thin films keep their rims

- With Mirror off the remesher works on the whole surface and replaces nothing, so lopsided models survive it. With Mirror on it still makes -X a copy of +X. The dialog says which one you're about to get.
- Merging edges no longer pulls the rims of paper-thin films inward, which grew tiny tunnels into big holes. Film models come out with more triangles because of it (rubble: 564k, was 309k); sculpts barely change.

## 2026-11-06 — Debug instances skip the first-run card and the quit prompt

- With `CHISEL_DEBUG=1` or a `CHISEL_DEBUG` build, the shortcut card stays closed, and Esc or the title-bar X quit at once, even with unsaved changes.

## 2026-11-04 — SDF merge: grid 512, and big grids no longer kill the GPU

- Detail gains a top step at 512 on native, with a skull in the prompt's brackets. Large solid models can still hit the clean "lower merge resolution" refusal there.
- Big grid copies go in 64 MB pieces and the distance and extraction passes spread across frames: one long GPU job could get the engine reset, which ended the merge with no geometry or a hang.
- Wrapped merges skip the sign pass, which they never used. The same mesh comes out about twice as fast.

## 2026-11-04 — SDF merge: Detail control, grid up to 384

- The prompt's Resolution number is now Detail: the triangles to expect, with the source's count, the grid size and, after one merge, a time estimate.
- [ and ] step through 64, 90, 128, 180, 256, 320 and 384. The web stops at 320, or lower if the browser's buffers can't hold the grid.
- A wrapped merge uses a narrower distance band at high resolution, which cuts most of its GPU work.

## 2026-11-04 — SDF merge wraps thin-film models

- Some AI-generated GLBs are closed films about 0.1% of the model's size thick, far under a voxel, so the grid saw no inside and they vanished. They now come out as one sealed shell, texture and normal map included.
- The merge checks the source first: a quarter or more of the surface with a back layer right behind it, or a truly open sheet, gets wrapped. The notification says "thin skin: wrapped". Solid models take the old path unchanged.
- The sealed shell then settles back to half a voxel off the source, so bumps don't swell and shapes don't go blobby. Holes and creases narrower than about 2.5 voxels stay closed, so more resolution keeps more shape. Subtract doesn't wrap, and the choice is per merge, not per mesh.

## 2026-11-04 — SDF merge and remesh keep the normal map

- SDF merge used to drop the normal map every time. One image now stays with its map; a merge that repacks textures builds a normal atlas with the same layout as the colour one, flat where a part has no map.
- New vertices take the source's smooth normals at their closest point, as a map only reads right on the normals it was baked against. Remesh does the same.

## 2026-11-04 — Normal bake reads an imported normal map

- Baking from an imported model now includes its normal map and file normals, as the viewport shows them, so a low-poly export bakes with its detail instead of nearly flat.
- Hiding or fading the Texture row does the same to the map in the bake.

## 2026-11-04 — GLB import reads the normal map

- A GLB's normal map now comes in with its colour map and shows in the viewport on both backends; the Texture row fades it too and reads "+ normal".
- The file's normals stay while a vertex hasn't moved, as the map only reads right on them; a moved vertex gets fresh ones and the map keeps following the surface.
- Saves keep the map in a new optional chunk, which older builds skip.

## 2026-11-04 — Unwrap: holes keep their shape, unevenness spreads out

- Holes inside an island (eye sockets, nostrils) keep their true outline: each is filled with a hidden fan for the solve, then dropped. Plain slits stay free to open.
- Triangles far from their true shape weigh more each round, so the strain spreads over all the edges instead of crunching one loop.
- On a saved head with two holes: holes from 25% and 44% of true area to 106% each, worst squash 0.22 to 0.52, the folded triangle gone; an unwrap takes about twice as long.

## 2026-11-04 — Seam brush: real ring, Size slider, only what's in view

- The ring now draws in UV mode, like the other brushes: seam red (white while unmarking), sized by S, a small circle in place of the crosshair.
- The Seams panel gets a Size slider, and the bottom Size track works in UV in the 2000s skin.
- The brush no longer reaches through the model: an edge needs a face looking at us, and parts with the sculpt in front don't count.
- An edge is marked or unmarked once 60% of it has been under the ring, added up over the stroke; off-window parts don't count against it.
- Edges running off the window can now be brushed; the chalk ring on the snapped vertex shows only for a Shift+Ctrl path.

## 2026-11-03 — UV seams: mark with a brush, cut with C, weld with W

- Seams come in two steps: the brush marks edges (yellow), **C** cuts the marked into seams and unwraps; the rail gets the brush, Cut and Weld buttons.
- The brush is a ring (S sizes it): every edge whose middle passes under it is marked, Ctrl+drag unmarks; a fast drag skips nothing.
- Double-click marks a loop, Shift+Ctrl+click the shortest path from the last point; mirror marks the twin.
- Existing seams can be marked too (yellow, red rim) and **W** welds them back into plain edges.
- A click off the model drops the marks, one Ctrl+Z away; marks are saved in the project.
- Fixed: two quick strokes no longer count as a double-click (the stray loops across a stroke).

## 2026-11-03 — Meshes dock: fold triangle, title bar moves it

- Like the paint layers window: the triangle on the left folds the list, the rest of the title bar drags the dock (it used to fold on any click and move only from its margins).

## 2026-11-03 — Docs for v0.3.8

- MANUAL: new UV mode (9) section (seams, unwrap, atlas, bake maps, exports); Meshes panel; retopo per mesh, lasso grid, -HI/-LO export names; GLB in the import/export table.
- README: UV unwrap and bake, Meshes panel, GLB in and out.

## 2026-11-03 — UV exports: UV map picture, model + textures, GLB

- The UV dock's export button writes the UV map as a PNG (`<mesh>-UVmap_1024.png`): size, wire thickness, islands filled or just the outline.
- New **Color ID** bake map, from the sculpt's paint layer named `ColorID` (flat colours, no blending); it can ride along with the UV map as `<mesh>-ColorID_<size>.png`.
- **Export model and textures** (big button, dock's bottom right) replaces the bake's Save maps: GLB, OBJ (+ MTL) or STL, with each baked map ticked on or off.
- GLB export: the retopo meshes with UVs, smooth normals, and the colour and normal maps embedded in one material; every selected mesh goes out together (atlas).
- On web both windows download straight away, the UV map named for you.

## 2026-11-03 — Pose brush is back, as a hinge (K)

- Draw along a limb, joint to tip: an anchor (ring) and a lever (dot) sit in the middle of it. Drag the lever and everything past the anchor swings round it, keeping its length.
- Hardness sets how soft the bend is across the anchor; the cut leans to the joint's own angle on an already bent limb.
- Only the limb connected through the anchor moves: an arm lying along the body keeps to its own tube, and UV-seam splits on imported models count as joined.
- Drag the anchor to move it alone; a new line replaces the hinge; Delete clears it; Shift smooths; Ctrl+Z puts the lever back with the bend; Mirror bends the twin.
- Back in both docks, the help card, shortcuts and the manual. The old sphere rig is gone.

## 2026-11-03 — Brackets on the meshes you work on, wire corners

- With Viewfinder corners on, retopo mode brackets the active mesh's retopo in its colour (no outline: the wire shows it); UV mode still marks every mesh the square shows.
- Sculpt mode brackets the active mesh, Select mode every selected one, in their colours, only while two or more meshes are on screen; both drop the fixed window corners.
- The wire judges front and back by its faces, not its corners' averaged normals: a rim or box corner seen from a little above no longer goes faint.

## 2026-11-03 — Overlay wire on the GPU

- Retopo wire, face fills, seams and edge loops, and the UV mode outline, now draw with the Y wireframe's line shader, each line with its own colour, width and depth pull.
- They are hidden by the scene's real depth (every mesh, not just the active sculpt's snapshot), and stay correct while the camera moves.
- The UV outline drops its own CPU depth buffer.
- Fix (GL): clearing an offscreen target's depth now forces depth writes on; with the overlay drawn last, the pick buffer kept stale depth after an orbit and presses on a retopo mesh orbited instead of grabbing.

## 2026-11-03 — UV: colour by mesh, marks in the 3D view

- Each mesh has one colour; its islands are lighter and darker shades of it, in the square, the island list and on the model. A strip of it marks each Meshes row.
- With Viewfinder corners on, every mesh the square shows gets corner brackets and its outline in the 3D view, in its colour.
- The outline is the low's silhouette and open borders, cut where another shown low or its own front hides it.
- A line slider under Viewfinder corners sets the marks' width (remembered).

## 2026-11-02 — Bake: atlas across meshes

- Bake takes every mesh the UV panel shows (active + Ctrl+clicked) into one set of maps, each low's rays reaching only its own sculpt.
- One sculpt at a time (tree built, used, freed), one edge dilation over the lot; the bar counts the meshes.
- The maps are kept once and shared by every member: preview and Save reach them from any of them.
- Preview swaps every member's sculpt for its low wearing the atlas; Save names the PNGs `<mesh>-atlas-*`.
- Islands of two meshes overlapping in the texture are reported: Re-pack them together and bake again.

## 2026-11-02 — UV: scale islands, Padding, undo for layouts

- Big view: right-drag scales the picked islands round their middle, as Select mode scales meshes.
- Big view: zooming grows the view to the window's height first, then zooms the layout inside it.
- Padding slider (2–16 px, at the bake size) in the active mesh's fold-out; each island's outline shows it as a band; letting go re-packs, or shrinks hand-arranged islands where they are.
- Move, turn and scale keep the padding band inside the square.
- The packer's grid is 2 px a cell up to 2K (4 px at 4K), so each Padding step packs apart.
- Unwrap, re-pack and hand moves of islands can be undone, in the big view too.
- Padding is remembered across restarts; the readout's % used follows a scale or a shrink.

## 2026-11-02 — Retopo: steadier cursor, snap and knife icon

- Cut, Wand and Contours' cursor dot faces the screen at an even weight instead of tilting with the surface.
- Cut's snap vertex shows as a diamond (filled where a cut started) and holds on until another is clearly nearer.
- The Cut dock icon is a solid knife, tip at half past seven; outline icons that close on their start no longer skew at that corner.

## 2026-11-02 — Retopo: Contours (T)

- New Contours tool (T in mode 0, its own dock button): drag along a limb and rings wrap it square to the line, bridged into a tube; each ring is the sculpt's own cross-section, aimed down the limb's axis so bent limbs stay square.
- While it's open: wheel = rings (down to 2), Ctrl+wheel = lines round it; a panel by the pointer shows both with - / + chips. One undo step; with mirror an arm gets its twin.
- Rings that slip off the limb (into the torso at a joint, round a hole) are dropped.

## 2026-10-31 — Textured GLB import

- Open or drop .glb / .gltf (web: .glb): one mesh per object, -HI / -LO pair up as with OBJ, vertices welded so the sculpt doesn't tear at UV seams. Compressed (Draco / meshopt) files are turned away with a message.
- The base colour texture comes along and shows on the sculpt, lit like the clay; paint tints it, hiding paint hides it. It stays put across subdivision levels. Textures past 4K (2K on web) are halved.
- Bake: a textured sculpt's colour map is its paint over its texture, sampled where each ray lands.
- Colour picker (C) picks the texture's colour on a textured mesh; Ctrl picks the paint alone. Hold and drag to preview in a swatch by the cursor, release to take it.
- Saving keeps the texture and UVs in the .chisel file; older builds open it untextured.
- Paint mode's Layers panel shows a Texture row under the layers: eye and opacity fade it in the viewport, the bake and the picker, saved with the file.
- Remesh and SDF merge keep the texture. Merging several textures (or texture + clay) packs what's still visible into one image up to 4K (2K on web); clay parts stay white under their paint.

## 2026-10-30 — UV: atlas across meshes, islands moved by hand

- The UV panel lists the meshes: click shows one's layout, Ctrl+click adds it to the square; the active mesh's arrow folds out its islands. The list scrolls past four rows and sits above Bake. Islands are no longer renamed.
- Unwrap and Re-pack act on every mesh in the square: two or more share one texture (an atlas), each island at its real size so texel density matches. Re-pack keeps islands as they are; the readout warns when meshes overlap.
- Big view: Unwrap and Re-pack under the square; drag moves islands, Ctrl+click picks several, Q / E turn them (Shift: exact quarter turns). One undo step each.
- The vendored xatlas library is gone.

## 2026-10-30 — UV: our own island packer

- Unwrap packs islands by shape, biggest first, turning them a quarter turn when that fits better (never mirrored); small islands tuck into the gaps.
- Islands keep their proportions: the old packer's sheet came out rectangular and was squeezed into the square, stretching every island ~15% one way.
- "% used" is now the islands' real area, so it can read lower than before for the same layout; many-island unwraps fill noticeably more of the square.

## 2026-10-30 — Mesh layers: retopo follows its mesh, merges keep retopos, delete can be undone

- Select-mode move, scale and spin carry the mesh's retopo along, its undo history too; undoing the move takes it back.
- SDF merge joins every merged mesh's retopo into the result, with mirror twins and seams; if more than one had UVs they're dropped and the toast asks for a re-unwrap. Reverting the merge gives each mesh its own back.
- Ctrl+Z brings back a deleted mesh (sculpt, retopo, history) or an old name, from any mode. A deleted mesh is held for 3 strokes with a countdown toast, then freed.

## 2026-10-30 — Mesh layers: a Meshes panel, each mesh with its own retopo

- Meshes panel (Sculpt and Select): eye, name, trash per mesh; click = active, Ctrl+click = add to selection, double-click = rename, trash = two clicks.
- Hidden meshes aren't drawn or pickable.
- Retopo belongs to a mesh: Build, bake and UV act on the active mesh's low. Old files hand theirs to the active mesh.
- Saves carry each mesh's name, eye and retopo (no format bump; older readers still get the active mesh's retopo).
- Export (Ctrl+E) lists every mesh's -HI and -LO, the selected meshes pre-ticked. OBJ: one file, one object each; PLY / STL: one file each.
- OBJ import: each `o` object becomes its own mesh, named after it; the camera frames the whole file.
- A `<mesh>-LO` next to its `<mesh>-HI` comes back as that mesh's retopo: faces as written, mirror twins re-paired, UVs with their islands and seams. Build strokes don't survive an OBJ.

## 2026-10-29 — Retopo: capped tube mouths fill, lasso grids stay on one piece

- A piece's longest rim was always its outer edge, so a cylinder wrapped and capped at one end left its mouth unfillable; now it's a hole when the sculpt across its middle faces out through it (Fill, Wand, the wash).
- Wand lasso grid: only the sculpt piece most of the lasso lands on counts; a stroke slipping off a mirrored insert onto its twin behind made one outline across both, mirrored through the middle.

## 2026-10-28 — Slider release ignores a stale pointer report

- Wayland: ~13 ms after a slider release the compositor can report the previous slider's drag start; reports far from the return spot are now dropped until the return lands (half the releases in a session hit it).
- Log: `[slider] return warp ... never landed` if a return times out.

## 2026-10-28 — Retopo: wand lasso on bare sculpt fills it with a grid

- A wand lasso round sculpt with no retopo inside makes a new island of quads: a ring along the outline, a grid in the rest, snapped onto the surface.
- The mouse wheel re-makes it denser or sparser (~15% a notch) until the next click or edit; the whole grid is one undo step.
- Corners go where the outline turns most, split so the inside quads come out near square; sharp corners are mitred, narrow shapes skip the ring.
- Mirror on with the lasso on one side: the twin comes along. With an island copied, right-click Paste takes the grid's place.
- Mirror on with the lasso across the middle: the grid is made on one half with the middle line as a grid side, then mirrored; both halves share the middle vertices, so it's one symmetric grid. Crossing more than once each way is refused.
- Headless: `unused-tools-vault/retopo-grid-test/` (circles, an oval cap on a ball, a 2:1 rectangle, a long oval, the mirror twin, grids across the middle).

## 2026-10-27 — Remesh progress bar

- The remesh runs one pass per frame on a copy of the mesh and swaps it in at the end, so the window keeps drawing and the panel shows a real percentage (bar in the modern skins, % in Classic).
- Strokes, level switches and undo wait until it finishes. Headless output is byte-identical to the one-frame remesh.

## 2026-10-27 — Remesh: more even triangle sizes

- The remesh smoothing pulls each vert toward the area-weighted centre of its tris, so big and small tris no longer sit side by side. Plain averaging stays on sharp rings and within 1.5 edges of the mirror seam.
- Wolfie: tri-size spread 0.19 -> 0.13, edges within ±20% of the median 94% -> 98%. Harness (124 runs): flipped 0, non-manifold 0, seam slivers 18 -> 10, valence-3 30 -> 12, 5% faster.

## 2026-10-27 — Remesh: no more pyramids, stretched areas densify

- Valence-3 verts (a vert inside a tri wired to its corners, the "flattened pyramid") are removed after each collapse, and flips no longer create them.
- Long skinny tris in a stretched area can split again: the split's 15° gate now only refuses making a tri worse than it already is (strict 15° kept near the mirror seam and pins).
- The seam tidy-up's doubled tris (fins) are swept before the reflection.
- Drift readout says its max is capped by the search and counts faces facing away from the original.
- Dev hook `CHISEL_REMESH_SRC_DUMP=<obj>` writes the mesh going in. Harness (124 runs): valence-3 2650 -> 30, flipped 10 -> 0, seam slivers 56 -> 18, same speed.

## 2026-10-27 — Sliders no longer yank the pointer back to an edge wrap

- Wayland: after an orbit wrapped the pointer, releasing a W/A/S slider could put it back at the edge the wrap left from. A slider release now warps the pointer to the drag start explicitly; a wrap still in flight is re-aimed there.
- Logs: `[slider] after release ...` (first pointer report off the drag start) and `[wrap] warp ... never landed`, kept while the cause is pinned down.

## 2026-10-27 — Remesh: mirror seam fix ("triangles within triangles")

- The seam tidy-up before the mirror checks its result; a tri folded over its neighbour is rolled back and its verts held still.
- Thin blades on the seam (crests, mohawks) keep a sliver of thickness instead of being flattened into the plane, so no edge ends up with four tris.
- Headless: `remesh-seam-harness/` (31 shapes x 4 details; non-manifold 44 -> 0).

## 2026-10-27 — UV mode: bake the sculpt into normal + colour maps

- Bake section in the UV panel: Normal and Colour maps, 512 to 4K, Reach (how far either side of the retopo mesh it looks), Green down for engines that read normal maps flipped.
- One ray per texel from the retopo mesh to the nearest outward-facing sculpt; tangents in MikkTSpace (`external/mikktspace`, zlib), so other apps decode the map the same way.
- Runs a slice a frame with a progress bar and Stop; leaving UV mode stops it.
- Preview: the retopo mesh wearing the maps in place of the sculpt, with no wire, tints, seams or loops over it; seams show only while a seam stroke is under the pen.
- Save writes `<name>-retopo-normal.png` / `-color.png` (`stb_image_write`, public domain); downloads on web.
- OBJ export writes the retopo mesh's smooth normals (`vn`), the ones the bake used.
- Headless: `unused-tools-vault/bake-test/`.

## 2026-10-26 — UV mode (key 9): unwrap the retopo mesh along painted seams

- Branch `uv-unwrap`. Drag on the model paints seams vertex to vertex (Ctrl erases, mirror paints the twin); one stroke is one undo step; Clear seams in the panel.
- Unwrap cuts along the painted seams and the mesh's own borders, nowhere else; each island is flattened conformally (LSCM), then evened out as-rigid-as-possible so domes don't come out lopsided.
- xatlas (MIT, `external/xatlas`) only packs the islands into the square; its turns are off (they mirrored islands), ours are true rotations.
- Panel: the layout in a square, double-click for a big centred view (scroll zooms, middle-drag pans, Esc or a click outside flies it back).
- Islands as layers under it: hover tints the island on the model, click opens its share of the square and texel density, double-click renames; an island that folds over says so.
- Saved in `.chisel` (optional RTSM seams + RTUV layout chunks, older readers skip them); OBJ export writes the UVs (`vt`).
- Headless: `unused-tools-vault/uv-unwrap-test/` (seams open, a loop makes 2 islands, save round trip, `symmetry_probe.cpp` for left/right scale).

## 2026-10-26 — v0.3.7 released: retopology mode
GitHub release (AppImage + Windows zip) and itch on all three channels (html5, linux, windows); web build checked in Chromium first, no shader or validation errors. README and MANUAL gained the Retopology section.

## 2026-10-26 — Retopo: copy an island, paste it onto another part of the sculpt

- Wand right-click: Copy island (the piece under the pointer) / Paste island (greyed until there's a copy and a target).
- With a copy held, a wand lasso round bare sculpt marks where it goes (cyan outline); a lasso over built quads still cleans up.
- The paste fits by pose: the sculpt under the copy and inside the lasso are measured alike (centre, axis, spread), the piece moves, tilts and scales across, snaps on, gets four Smooth passes. Across x = 0 from its source it's mirrored, not turned; mirror on adds its twin.
- A panel by the pointer re-makes it live: Scale, Twist, Offset (along the axis). The whole paste is one undo step.
- Clipboard is session-only. Smooth's step is now `relax_dir`, shared with the paste.
- Headless: `unused-tools-vault/retopo-paste-test/` (ring off one cone onto a bigger tilted one, and onto its mirror).

## 2026-10-26 — Retopo: joined strips space their rows evenly

- A strip whose ends join an island (or whose side zips) re-spaces its rows evenly along each column, between the joined vertices, then snaps back onto the sculpt: no more tight middle with stretched end quads. Live with the Rings/Density sliders; strips that join nothing build as before.
- Headless: `unused-tools-vault/retopo-even-test/` (longest/shortest quad 1.01–1.11, was 1.58–2.33).

## 2026-10-26 — Retopo: seam lock, no faces over faces from edge to vertex

- Mirror on: Grab and Smooth stop a vertex on x = 0 instead of carrying it across; its twin stays its reflection, outline pairs that meet there weld into one seam vertex.
- Edge to vertex never lays a face over another: a quad whose far side runs the way an existing face does is skipped (another fitting quad is used), and an option whose wedge or twin would overlap isn't offered. This was the doubled wedge (an edge joined to a corner of its own mirror twin).
- Headless: `unused-tools-vault/retopo-seamlock-test/` (both fail on the old code).

## 2026-10-26 — Retopo mode (key 0) merged into main

- Branch `retopo-mode` joins main on top of the main.cpp split; logic stays in `retopo.cpp` + `retopo_input.cpp`, entries below are its history.
- main.cpp keeps the per-frame `retopo_frame` call and export; the hooks went where the split put their neighbours: save/open → `app_files.cpp`, F framing → `app_ops.cpp`, Ctrl+I / Ctrl+A on the retopo mask → `app_idle.cpp`, ring cursor + panel → `app_render.cpp`.
- The quit prompt is back on the window's X and counts unsaved retopo work.

## 2026-10-26 — v0.3.6 released
GitHub release (AppImage + Windows zip) and itch on all three channels (html5, linux, windows); web build checked in Chromium first, no shader or validation errors.

## 2026-10-26 — main.cpp split into files (pure moves)

*User smoke-tested on GL, native wgpu and web: sculpt, undo/redo across levels, paint, bucket, picker, remesh, SDF merge, save/reopen, OBJ/PLY import and export, quit prompt.*

- Browser glue (page callbacks, download, pickers, DOM listeners) → `web_bridge.cpp`.
- WebGPU startup (surface, adapter, device) → `gpu/wgpu_surface.cpp` as `wgpu_init()`.
- File work (open/import, save, save-as, incremental, export, both dialog sets, dev auto-import) → `app_files.cpp`.
- One-shot ops (C picker, fill bucket, level switch, delete level, focus/snap views, remesh, SDF merge) + their shared helpers → `app_ops.cpp`.
- Drawing (cursor visibility, scene pass, overlays, button islands, panels, ImGui pass, present) → `app_render.cpp`.
- IDLE update (camera drags, Select-mode move/scale/spin, mask ops, undo/redo, one-shots) → `app_idle.cpp`; user-tested on GL.
- `App` (`app.h`) holds references to main()'s locals so moved code reads unchanged; main.cpp 5487 → 2349 lines.
## 2026-10-25 — Retopo mode: mask, symmetrize, corner bridge

*User-tested on a full head retopo.*

- Mask (M): freezes vertices against Grab, Smooth and Erase; Ctrl unmasks, Shift softens its edge; saved with the project.
- Symmetrize (panel): keep +X or -X, rebuild the other half as its mirror; drops faces laid over faces.
- A line round an inside corner bridges as a triangle fan, its near-miss corner welded.
- The wire no longer clips when zoomed in; F frames the last-worked area.

## 2026-10-25 — Retopo mode: seam strokes, mirrored fills, overlap alarm

- Mirror on: a stroke drawn down x = 0 is forced onto it — a vertex rail on the seam plus its twin; a hook that turns back is cut.
- Fill and the wand's Fewest faces now fill a hole's mirror twin too, and never fill a gap twice.
- `[retopo-audit]` in the log names faces laid over faces, once per change.
- The wire stays bright on surfaces seen edge-on.

## 2026-10-25 — Retopo mode: one snap reach

Cut's vertex snap, edge picks and loop/path clicks now reach 14 px, the same as Draw's orange dot (Cut was 8 px).

## 2026-10-25 — Retopo mode: housekeeping

No behaviour change (every headless retopo test's output byte-identical before and after): the join, weld and snap tolerances now sit in one named "Reach" block atop `retopo.cpp`, and six copies of the face-winding check, two of the open-space check and the line pen-up resets became one helper each.

## 2026-10-25 — Retopo mode: edge to vertex, wand lasso cleanup, strips zip across the seam, no bow-ties

*Edge to vertex user-tested ("works, confirmed"). The rest headless-tested only:
`unused-tools-vault/retopo-lasso-test/`, `retopo-zip-test/` (mouth_beside),
`retopo-bridge-turn-test/` (on-edge starts), `retopo-notch-test/edge_vertex_test.cpp`.*
A Draw line from a lit outline edge to a lit outline vertex (or back) joins them: the
vertex brings both its outline neighbours, so the edge's two corners meet three
vertices as a quad and a triangle; the wand's menu offers it flipped or as the quad
alone. **Wand drag = lasso:** inside it, vertices that missed their weld (closer than a
third of their edges) merge at their middle, faces left degenerate or doubled go, edges
re-derive from the faces, 3–4-sided holes get a face, and pieces now joined become one;
one undo step. A strip across the seam (built as a half plus its twin) never zipped
onto an island beside it; now it does, its seam spoke welding only to the island's own
seam vertex. Bridges grown off an edge put a bow-tie quad in about two of five short
lines once Draw's snap started them exactly on the edge (the heading came from a sample
on the edge itself); the heading is now read half a quad in, and every spoke is
swapped back if its ends would cross the rails. New strokes are 1 ring, and the
next-stroke setting goes back to 1 after each stroke.

## 2026-10-25 — Retopo mode: Draw snaps to vertices, a line across a notch closes it

*User-tested: a notch off the seam closed wall to wall, 16 quads with its twin. Also
headless (`unused-tools-vault/retopo-notch-test/`): a seam Π, a line across its mouth,
mirror off, an off-seam pair, and two lines that must not count.* Draw now shows what a
line will start or end on: an orange dot on a vertex, else the edge in bold blue (14 px
reach), and the line's ends land exactly there. Hitting a vertex used to take several
tries, and each miss built a bridge off an edge instead. A line from one outline vertex
to another of the same outline, across open space, closes the notch between them: its
walls carry on as legs while they head out of the notch, a flat mouth joins their feet
with new vertices, and the line runs through as a spine (the wand's menu opens beside
it). Across the seam the halves are exact twins; off it the twin notch fills too. The
first case of `retopo-closing-rules.md` in the CHISEL root.

## 2026-10-25 — Retopo mode: loose bridge strips no longer twist on a J

*Headless-tested only (`unused-tools-vault/retopo-bridge-turn-test/`): a J out of a
ring, hooks from 1.2 down to 0.3 strip-widths, 2 to 4 flipped quads each before, none
after.* A strip grown out of an island's edge whose line turned back on itself (a J) put
a twisted quad in the hook. Each spoke leaned toward the start edge's direction along the
whole strip, flipped to agree with it; once the line had turned past a right angle that
swapped the spoke's ends between the rails. Spokes now follow the line's own left,
leaning to an end edge only within a couple of quads of it, and on a bend tighter than the
strip is wide the inside end is pulled in rather than stepping back past the last spoke.
Present since bridges came in (2026-10-23).

## 2026-10-25 — Retopo mode: Fewest faces, Grid without ring, spines across a hole

*User-tested in part: Fewest faces and Grid no ring on a near-symmetric seam hole
("going great"), the spine drawn top to bottom ("kinda works"). The spine's wand menu
is headless-tested only (`unused-tools-vault/retopo-wand-test/`): the user's hole traced
from a screenshot, spines seam to seam, off-seam and lopsided, all closed and manifold.*
Three new wand options and a gesture. **Fewest faces** fills a hole with triangles and
quads of its own rim vertices only, choosing among every way to cut it: each face costs
one, a triangle a bit more (more toward the hole's middle, so they end up at its ends),
slivers and long thin kites priced out; across the seam the cut is symmetric. On the
user's tall hole it gives rows with a triangle and two quads at each end (8 faces where
the grid made 56); on a mouth-shaped one, columns. **Grid, no ring** is Fill's grid
without the ring of quads it lays inside rims of 12 sides or more. A hole across x = 0
whose vertices have no exact mirror twins (a donut drawn over the seam in one stroke) now
counts as a seam hole when its reflection lands within 3/4 of an edge of itself, so it
gets the ladders too. **Spine**: in Draw, press on a hole's rim vertex, draw through the
hole and let go on another vertex of the same rim: the line becomes a run of edges, and
quads grow from it to the rim on both sides (its end faces take two rim edges, so they're
quads; a lopsided rim folds the extra into triangles against it). From seam vertex to
seam vertex it lies on x = 0 and is its own twin. Its fill goes up at once with the wand's
menu beside it ("Your line", "Your line, tris at its ends", then the hole's usual
options): clicking away keeps what's shown, Esc takes it back.

## 2026-10-25 — Retopo mode: Wand (Q), pick how a hole is filled

*Partly user-tested: one 24-side hole across x = 0 offered all five fills, Columns kept.
Staggered, Rows, Grid via the wand, Esc / click-away and Ctrl+Z after a keep: not yet.*
A new dock tool. Click inside a hole and a menu pops up by the pen with every way to fill
it, each with its count of quads and triangles; hovering one puts it on the model, a
click keeps it (one undo step), Esc or a click elsewhere leaves the hole as it was. The
options are all worked out at the click, so hovering is a swap, not a rebuild. With
mirror, a hole across x = 0 gets ladders made only of new edges between its own rim
vertices: **Columns** (the two seam points joined, then pairs outward along both
halves; a triangle each side when a half's count is even, one in the middle when the
rim's is odd), two **staggered** Columns (one half started a step on, which moves the
triangles to the middle or away entirely), and **Rows** (every vertex to its twin across
the seam). Even rims also get Fill's grid. So an odd hole across the seam, which Fill
leaves open, can now be closed with one triangle in the middle. Undo, Build, Fill,
Export, a tool switch or a save first puts back the hole as it was.

## 2026-10-24 — Retopo mode: strips drawn beside an island zip onto it

*Partly user-tested: in the app 2 of 3 strips drawn along an edited island's edge
zipped, 1 didn't (cause not yet known, now logged). Headless tests pass
(`unused-tools-vault/retopo-zip-test/`): parallel strips touching, with a gap,
overlapping, denser or sparser, mirror on, drawn on an edited island's edge; far apart
stays separate; head-on end joins unchanged.* At Build, a strip whose long side runs
within ~3/4 of a quad of an earlier island's outline zips onto it: over that stretch its
spokes are re-laid one per island edge vertex, sharing them, so the island's loops run
on into the strip. Redone every Build, so the strip keeps its sliders. One side per
strip. A stroke that starts on an edited island but runs mostly (60%) along its edge is
now such a strip, slid off the island so its band's edge meets the island's, instead of
a bridge. Strip ends now only join an edge they run into, not one running along the
strip (that laid the end spoke down a neighbour's side).

## 2026-10-24 — Retopo mode: Del dissolves picked edges

*User-tested; also checked headlessly on a quad grid (`unused-tools-vault/retopo-dissolve-test/`).*
With edges picked, Del removes them and merges the faces either side into one; the picked
edges' vertices left with only two edges go too, so a dissolved row's cross edges run
straight through. A run that stops mid-mesh leaves a five-sided face where it ends. Mirror
takes the twin row. Outline edges are refused with a toast for now. One undo step. Del
still never touches the sculpt in this mode.

## 2026-10-24 — Retopo mode: Shift+Ctrl+click picks the shortest edge path

*User-tested.* In Draw, Shift+Ctrl+click an edge to add the shortest run of edges from the
last edge picked (double-click or the previous Shift+Ctrl+click) to it; it becomes the
next run's start. Both ends on one outline: the run follows the outline the short way
round, so Extrude can grow just that stretch. Elsewhere it takes the shortest way across
the quads. With nothing to carry on from, it starts a fresh pick. Mirror adds the twins.
Extrude now also takes a press within half an edge's screen length of the pick (12 px at
least), judged where the pen went down: before, most presses on a short run of big quads
missed it and drew a one-quad bridge instead.

## 2026-10-23 — Retopo mode: saved in the .chisel file

*File layer self-tested headlessly (round trip bitwise, damaged section, pre-retopo
reader), then on 55 real sculpts (paint layers, an 11-mesh scene, 655k-vertex meshes,
saves back to June): every copy with retopo added loads with the sculpt identical and the
retopo bit for bit, and the pre-retopo reader gives identical results on all 55. Tests in
`unused-tools-vault/retopo-save-test/`. Save/Open in the app
user-tested.* Strokes (path, settings,
name, eye, edited) and the built low-poly (positions, normals, faces of any size, island
owners, mirror twins) go in an optional **RTPO** chunk after the entities, with its own
format byte; no file VERSION bump. The low-poly is saved as it is, never rebuilt from the
strokes on load, so a later change to Build can't change an old file. Edges, outlines and
holes are worked out again on load. Undo history isn't saved. Builds from before this
skip the chunk and load the sculpt; a damaged chunk costs the retopo, never the sculpt.
Opening a project replaces the session's retopo (none in the file = none). Closing with
unsaved retopo work now asks, like sculpting does (`RetopoState::rev`).

## 2026-10-23 — Retopo mode: build on release, quick sliders by the pen, rings 2, density to 2x

*User-tested.* A donut or strip is built the moment the pen lifts (quiet: no toast, no
extra undo step, one Ctrl+Z takes stroke and quads); Space / Build stay for rebuilding
after sculpting. The new stroke's Size / Rings / Density float in a small panel beside
where the pen let go: not a popup (a popup eats the next click outside it, which is the
next stroke), so a press elsewhere closes it and still draws; right-click's menu takes
over, a changed selection closes it. Rings default 2 (was 4). Density runs 0.1x to 2x
(was 1x) on every control: island sliders, tool dock, hold W, HUD.

## 2026-10-23 — Retopo mode: extrude a picked loop by drawing out of it

*User-tested.* In Draw, a stroke that starts on a double-clicked outline loop (thin green
line) grows it: every vertex walks outward across the surface, away from the faces the
loop borders, as far as the line's end got out (sideways wobble ignored). One new loop for
a short line, more rows for a long one so the quads stay about square; same vertex count.
The new outer loop stays picked, so the next stroke carries on. From a hole's inner rim it
grows into the hole. Mirror: twin loops grow twins, a loop across x = 0 grows symmetric.
Freezes the island; one undo step. Inner loops are refused (toast).

## 2026-10-23 — Retopo mode: hole finder and Fill (H)

*User-tested ("worked pretty well"); the ring was not caught in a kept log.*

**Finder:** every closed outline is found with the rest of the topology (no per-frame
cost); in each connected piece the longest is its outer edge, any other is a hole. Holes
get a wash, green for an even count of sides (all-quad fillable), amber for odd; the dock
readout counts them. **Fill:** H or the dock's Fill chip fills the double-clicked outline
loops (outer edges too), else every hole; odd rims are left open with a toast. Rims of 12+
sides get a ring of quads walked across the surface just inside, then an m x n grid whose
corners sit where the loop turns most. The inside is **aimed down the opening's area
normal** onto the first surface facing back (a socket's floor, a bulging eyeball), not
snapped to the nearest surface, which piled every vertex onto the socket wall; the relax
only slides along the surface. Mirror: a hole's twin gets the reflected fill, a hole across
x = 0 a symmetric one. The islands round a hole merge and freeze. One undo step.

## 2026-10-23 — Retopo mode: double-click picks edge loops

*User-tested.* In Draw, double-click a built edge: its loop goes green. Inner edges run
straight through four-quad crossings and stop at poles, triangles and the outline; an
outline edge follows the outline round. Ctrl adds or drops a loop, mirror brings the twin,
a plain click clears.

## 2026-10-23 — Retopo mode: filled faces, wire through the sculpt, F frames the island at work

*Built live with the user at the keyboard. Fill seen working; the fold fix and the new F not yet tested.*

**Fill:** built faces get a faint pale-blue wash under the wire (yellow for the hovered
row, orange for the selection, dimmer while another row is hovered). Plain translucent
triangles, no anti-aliased fringe; Erase's big merged n-gons take the concave fill.
**Wire through the sculpt:** edges behind another part of the sculpt (facing us but
deeper than the depth buffer), or facing away but only a few quads behind the surface in
front of them (an ear's inner fold, under a lip), now draw thin and dark instead of
vanishing, never filled. The far side of the model stays hidden. Still camera only, as
before. **F in retopo mode** frames the connected piece of faces nearest the last press of
any retopo tool (only this side of a mirrored pair; a mouth across x = 0 is one piece), or
an unbuilt stroke if that's nearer; other modes keep the last-brush-stroke focus.

## 2026-10-23 — Retopo mode: Merge islands, and Draw bridges between edited islands

*Built live with the user at the keyboard. Merge user-tested; bridges built, not yet tested.*

**Merge:** with two or more edited islands selected (Ctrl+click), the Polygon Layers
footer's **Merge** chip goes live (greyed out otherwise, its tooltip says why), and a
right-click on one of them opens a menu with Merge. The oldest island keeps its name,
row and selection; the others' faces, edges and vertices become its. Nothing moves or
welds. One undo step.

**Bridges:** a Draw stroke that starts on an edited island is a bridge, drawn as a thin
blue line instead of a band. At pen-up it's built straight away: one strip, one quad
wide, from the border edge the line first crosses out of to the border edge it last
crosses into on the island it ends on (another one, or the same). Its ends are those
edges' own vertices, its width eases from one edge's length to the other's, and it's cut
into steps the size of the quads on those edges. The islands and the bridge become one
island. Ending on empty sculpt grows a loose strip out of the edge instead; ending on a
fresh (unedited) island is refused with a toast. Mirror: a twin bridge, or, between an
island and its own twin, a bridge that is its own twin (spokes paired across x = 0). A
click without a drag still just selects.

## 2026-10-23 — Retopo mode: Ctrl + Erase deletes whole faces

*Built live with the user at the keyboard; user-tested.*

Hold Ctrl with the eraser (E): the face under the ring's centre (else the one whose middle
is nearest it inside the ring) is outlined red; a click deletes it, outline faces too,
which edge erasing can't reach. Ctrl+drag takes one more each time the pointer moves on.
Vertices only that face used go with it; mirror deletes the twin face; one undo step per
drag; Ctrl+click with the eraser no longer toggles the island's selection. The hover
lookups (the red face, Cut's vertex ring) now run after the frame's edits: taken before,
a delete renumbered the faces and the outline jumped across the model for a frame.

## 2026-10-23 — Retopo mode: Cut snaps to vertices at its ends

*Built live with the user at the keyboard; user-tested.*

With the knife out, a built vertex within 8 px of the pointer gets a green ring. A cut
that **starts or ends** on a lit vertex (a filled dot marks a snapped start) runs from that
vertex itself: the face it leaves splits along a chord from the corner to the first cut
point, no new vertex beside it, and the support runs leave that face alone (triangles and
poles allowed, user's call). Start and end on two corners of one face and it splits along
the chord between them, handy across the eraser's big faces. Passing near a vertex
mid-line doesn't snap: only the ends, and only that close. Mirror snaps the twin.
Log line gains a vertex-end count.

## 2026-10-23 — Retopo mode: Erase (E), faces of any size

*Built live with the user at the keyboard; user-tested.*

- **Erase** on **E** (mode 0 only; E stays Next alpha elsewhere), rail button under Cut with
  a tipped-eraser icon (DOS pixel version too), red ring, Size with S. A round brush: each
  dab takes the one inner edge whose middle is nearest the ring's centre (inside the
  ring), at the press and each time the pointer moves on; holding still takes nothing more.
  The two faces either side become one, of any size. An end left as a point on a straight
  line (within ~30°) dissolves, so erasing a whole support line gives the quads back; a
  line left poking into the new face is folded away. The island's outline isn't erasable
  (that would delete faces, not join them). Mirror erases the twin. Freezes what it
  touches; a drag is one undo step.
- **Faces of any size.** `RetopoMesh` stores polygons (`faces` + `face_off` +
  `face_owner`) instead of 4-index quads; triangles are 3 corners now, not a, b, c, c.
  Picking uses an even-odd test (merged faces needn't be convex), welds' bridge distance
  fans each face, export writes every face as it is. Cut splits big faces too but only
  keeps quads and triangles to quads (no support edges run through a big face).
- Readouts say "faces"; the dock's export tip is plain "Export OBJ".

## 2026-10-23 — Retopo mode: real undo

*Built live with the user at the keyboard; user-tested.*

Ctrl+Z / Ctrl+Shift+Z in mode 0 now walk **everything**: strokes, Build, slider drags (one
step per drag), Grab, Smooth, Cut, trash and Clear. Never the sculpt. One history for all
islands, not one each: welds, bridges and cuts share vertices between islands, so undoing
one alone could tear its neighbour. Each step is a whole copy of retopo (strokes + quads),
~100 KB for a typical session, in CPU memory: 64 steps / 64 MB cap. The GPU undo isn't
involved; retopo never lives on the GPU. A Grab or Smooth press that moves nothing isn't a
step. Eyes and selection aren't history: undo leaves them as they are. Replaces the
stroke-only undo and Cut's one-level stopgap; the dock button is plain "Undo" now.

## 2026-10-23 — Retopo mode: Cut slices the built quads

*Built live with the user at the keyboard; user-tested.*

The knife (C) now cuts. Every built edge the line crosses, on the side facing you (not
hidden, not behind the sculpt), gets a new vertex **pulled toward the edge's middle**: it
keeps a quarter of its offset, so crossing at 1/5 lands near 0.43 and a hand-drawn line
gives a straight loop. Every face around a cut edge splits, **into quads**: straight
across = two; a clipped corner = three round a new turning vertex; crossed four times =
four round a middle. A face only splits cleanly into quads when its outline has an even
count, so a line that stops inside a quad gets a **support edge** run on through the middle
of the far side, face after face, to the island's border (or round to meet the cut):
quads all the way, no dead-end triangle. Nothing is left hanging on an edge.
Mirror cuts the twin as an exact reflection (a seam-crossing edge is cut on x = 0). A cut
freezes what it touches. **Ctrl+Z takes back the last cut** before it walks strokes (one
level; any later stroke, Build, Grab, Smooth or trash drops it). Faces may now be
triangles (stored a, b, c, c; only older cut paths made them): topology skips the repeated
corner, OBJ export writes them as triangles. Freezing moved out of `after_edit` into
`freeze_touched`, shared with Cut.

## 2026-10-23 — Retopo mode: Cut tool (placeholder)

*Built live with the user at the keyboard. A shell: what a cut does isn't decided yet.*

New tool on **C** (mode 0 only; C stays Crease / the colour picker elsewhere), on the rail
between Draw and Grab, with the user's bougatsa-knife icon (tip left; DOS pixel version
too). Dragging lays a thin line on the surface, no band; the cursor is a small green ring
and the tool dock shows "Cut" with a hint instead of Size. On pen-up the line goes.
Draw and Cut now share one surface sampler (`retopo_surface_at`).

## 2026-10-23 — Retopo mode: next stroke in the tool dock, eyes that hide, green cursor

*Built live with the user at the keyboard.*

- **Next stroke** is planned in the tool dock (bottom left), under Draw polygon strips:
  **S Size**, **A Rings**, **W Density**. Holding A or W and dragging steps them (a ring per
  40 px, a tenth of density per 50 px) with the usual readout; in mode 0 those keys used to
  move strength and hardness, which retopo doesn't use. A new stroke takes them and
  Size x1.0 (its band is the brush Size as drawn). The "Next stroke" sliders left
  Polygon Layers, and island sliders no longer rewrite what the next stroke gets.
- **Width is Size** everywhere in mode 0. Island sliders and the footnote follow the tool
  dock's order: Size, Rings, Density (`S: 1.0x | R: 3 | D: 0.6x`), the footnote 12 px and
  centred under the name; the dock starts 24 px wider to fit it.
- **The eye works:** white while shown, grey once hidden. A hidden island's band and
  wireframe leave the model, and picking, Grab, Smooth and welds pass it by; hovering its
  row still lights it. Build and Export still take it. Edited islands' eyes work too.
- **Matrix-green cursor** (`#00FF41`) in mode 0: ring, shadow, centre cross and the Size bar.

## 2026-10-23 — Retopo mode: the bar becomes the Polygon Layers dock

*Built live with the user at the keyboard; layout also checked on screenshots.*

- **Right-hand dock** in place of the bottom bar (c075114), like paint mode's layers: rows
  newest on top, eye / name + kind / trash. The first selected row opens to its Rings /
  Density / Width ("Sets all N selected" for several); nothing selected, the sliders sit
  under the list as "Next stroke". Footer: Build, Clear, Undo / Strokes, Wire, Export /
  readout.
- **Polygon Layers:** movable (drag the title or any empty part), resizable (edges,
  corner); the list fills the height and scrolls, the footer stays put; kept on screen.
  Position and size aren't remembered across restarts.
- **Closed rows** carry their settings as a grey footnote, `R: 3 | D: 0.6x | W: 1.0x`.
  Rows are 46 px, content inset 5 px from the outline.
- **First edit collapses the row:** the moment an island freezes, its open row closes; the
  sliders jiggle and squash away (0.28 s), then the footnote opens from its middle (0.22 s).
  Edited rows never reopen. DOS, Y2K and motion-off just switch.

## 2026-10-23 — Retopo mode: Smooth keeps loop spacing even

*User-tested: still "not quite right yet" (user); flat-donut simulation below.*

The neighbour average pulled every loop toward the inside of its bend; with the borders only
sliding, a donut's middle loops crept into the hole, and that bunched shape was where it
settled. A four-neighbour vertex now pairs its neighbours by direction (along the loop,
across the band) and slides along each pair's line toward its midpoint, like the border
slide, so even spacing is the resting state. Simulated: loop gaps stay 0.25 each at 20 and
600 dabs (were 0.12 → 0.40). Odd valence (welds) still averages. Tried and dropped: Taubin
smoothing, which only delays the same end state.

## 2026-10-23 — Retopo mode: right-click no longer opens the paint colour wheel

The brush stays Paint underneath mode 0 and the wheel only checked the brush; it now also
needs the sculpt/paint mode (so insert and select don't get it either). *Found and tried live.*

## 2026-10-23 — Retopo mode: mirror welds mouths

With mirror on, a stroke across x = 0 is cut there; its longer side builds plus its twin,
sharing the seam spokes (self-paired, held on x = 0): one symmetric, welded piece. User-tested.

## 2026-10-23 — Retopo mode: mirror by vertex pairs, bridges

*User-tested.*

- **Mirror pairs.** A twin is now the original's exact reflection, paired vertex by vertex
  (`RetopoMesh::mirror`). Grab / Smooth move what's under the ring and set each twin to
  its reflection (both under the ring: they meet halfway); welds mirror; a vertex welded
  onto its own twin becomes one seam vertex at x = 0. Replaces reflecting world positions,
  which drifted (user: "doesn't work").
- **Bridges.** Build makes donuts first, then strips in drawing order. A strip end on (or
  just short of) an island already built is cut back to its outer edge and its end spoke
  takes over the island's best-aligned run of edge vertices: shared vertices and edges,
  no T-junction. The island keeps its shape. Twins bridge through the pair map.
- Joined islands freeze as a group (editing one would otherwise let the next Build
  rebuild a neighbour out from under the shared vertices).

## 2026-10-23 — Retopo mode: per-island settings, selection, right-click menu

*User-tested.*

- **Rings 1–8** (quads across the band, odd counts too: no centre loop), **Density
  0.1x–1x** (quads along it), new **Width 0.1x–2x** (scales the band as drawn, to rescue a
  good path drawn with too fat a brush). Labels "Rings: n" etc.; three stacked sliders.
- **Per island:** each stroke keeps its own rings / density / width (a new one takes the
  bar's last values). Sliders act on the **selection** only and rebuild at once, quietly;
  only the moved setting is written, so a multi-selection keeps its other differences.
  Nothing selected = they set the next stroke. Edited (frozen) selection greys them out.
- **Selection:** click an island on the model (built quads, or an unbuilt band; mirror
  twins count) or its name in the bar; Ctrl+click adds / removes; click on nothing
  clears; a freshly drawn stroke is selected. Edited and editable islands never share a
  selection. Shown as orange wire, white band centreline, accent outline on the chip.
- **Right-click** an editable island: the same three sliders in a menu at the pointer.

## 2026-10-22 — Retopo mode: frozen islands, edge welding, density slider

*User-tested.*

- **Frozen.** The first grab that moves a stroke's quads, the first smooth that touches
  them, or a weld freezes that stroke: Build keeps its quads as they are (rings and density
  no longer reach it), the band stops drawing, Grab and Smooth still edit it. In the bar
  its name goes white and its eye greys out. Trash / Ctrl+Z drop a stroke's quads at once.
- **Welding.** While grabbing or smoothing, an outer-edge vertex that comes within 0.4 of
  its shortest edge of another outer-edge vertex (another island, or a far part of its
  own) folds into it; duplicate edges merge, both strokes freeze. Inner vertices never
  weld, nor do vertices within two edges of each other. Export skips folded-away vertices.
- **Density** slider under rings: quads along a band, 0.5x–3x of square. Both sliders are
  shorter (0.64), stacked; the bar grows upward to fit.
- Fixed before commit: Build cleared the result before keeping the frozen quads, so every
  edited island vanished on the next Build.
- Known: mirror for Grab/Smooth tests reflected world positions, which doesn't work (user);
  it should run on vertex pairs. See `retopo-handoff.md` in the working root.

## 2026-10-22 — Retopo mode: Smooth and Grab on the built quads

*User-tested.* Both work on the result, and both snap every vertex back onto the sculpt.

- **Smooth** (Shift, double Shift locks; dock tile): tangential relax. Interior vertices
  move toward their neighbours along the surface, border vertices slide only along the
  border (a strip keeps its width, a donut its hole), corners stay pinned.
- **Grab** (G, dock tile): the press takes what's under the ring with a soft falloff, the
  drag carries it, converted to world at each vertex's own depth.
- Mirror X on: the reflection under the ring moves too, mirrored, so twins stay twins.
- Tool Options shows Size only; Smooth runs at a fixed strength for now. The rings
  control is a slider again, in the skin's colours with the value centred.
- Build regenerates from the strokes, so it discards smoothing and grabs: edit last.

## 2026-10-22 — Retopo mode: own dock, the bar in the skin's style, Space builds

*User-tested.* Mode 0's dock replaces the brushes with one pencil, "Draw polygon strips"
(D, mode 0 only); Tool Options shows just Size. The bar is always up in mode 0 and is
drawn with the skin's own panel, chips and icons (eye / name / trash per stroke, a
- rings + stepper). Space now builds instead of toggling the bar. Y2K and classic still
show the sculpt brushes in mode 0.

## 2026-10-22 — Retopo mode (key 0): sketch donuts and strips, Build quads

*Branch `retopo-mode`. User saw eye donuts build live; hover/rename/wheel not yet hand-tested.*

- **Key 0** (far end of the number row, so a missed 4 never lands here). Own key scope:
  sculpt and paint keys do nothing in it; Ctrl+Z walks the stroke list, Delete is off.
- **Strokes are fat lines** at the brush ring's width (pen pressure thins them). Back where
  it started = donut, else strip. Vector data in world space, not paint.
- **Space** toggles a floating bar, bottom centre: the stroke list (hover lights the stroke
  and its quads, double-click renames, trash deletes), Build, rings (wheel steps it),
  stroke/wire toggles, Export OBJ (real quads).
- **Build** walks spokes across the surface with re-snapping, so loops follow an eye socket;
  spokes on the inside of a bend are capped so a small eye can't fold. Mirror X builds
  twins. Result is a separate CPU mesh, never fed to the sculpt.

## 2026-10-22 — Pose brush hidden, parked until v0.4.x

Gone from both docks, the K key, the help card, the shortcuts list and the manual; the code
stays in and builds. The two entries below aren't reachable in this build.

## 2026-10-22 — Pose brush: bones hug the skin, mirror fixed, tips come along

*Built GL, wgpu and web; shader gate 70/70. Committed before the user's hand test (their call).*

- **Skin envelope instead of a capsule.** At pen-down each bone measures the limb around it:
  12 slices along it x 16 directions around, the nearest surface facing away from the axis.
  The bone holds what lies inside that cross-section, whatever its shape (hardness = how
  soft the edge is), up to twice its spheres' radius.
- **Connected only.** A vertex inside the envelope only moves if it is reached through the
  surface from the bone's own skin, so the next finger or the other leg poking into the
  envelope stays put.
- **Tips ride the last sphere.** Dragging the free end of a chain cuts the model square to
  its bone; the piece past the cut that hangs off this limb all comes along. Not a tip (and
  only a ~3-radius carry) if it runs past twice the bone length, spreads wider than 2.5x the
  limb at the cut, or touches another sphere.
- **Mirror tore the mesh; fixed.** The pair-map sink handles each pair once, assuming both
  sides moved (true for Move); the pose bound one side, so half the pairs averaged and half
  didn't. With mirror on the rig reflected in x = 0 now binds the other side too.
- Binding happens on the CPU once per grab and uploads compact; `pose_capture` is gone,
  `pose_apply` reads per-vertex weights (own + mirrored, four moving bones max).

## 2026-10-22 — Pose brush

*Built GL, wgpu and web; shader gate 71/71. Hand-tested by the user on the desktop.*

- **New brush, K.** Drag on the model to lay two linked spheres; each lands in the middle
  of the volume under the cursor (a ray through the mesh, half-way between where it enters
  and leaves), sized to that thickness. Ctrl+drag a sphere grows a new one off it.
- **Dragging a sphere bends the mesh.** Its linked neighbours stay pinned; every bone
  touching it swings about its other sphere and stretches with the drag, carrying what it
  reaches. Each bone holds a capsule between its two spheres, fully inside the spheres'
  radii and fading out past them (hardness sets how far); a vertex takes the weighted
  average of its bones' moves, so the anchored bones hold the joint region. Only the
  grabbed set takes part. Rides Move's capture-once spine: undo, symmetry, levels and
  normals unchanged. Two new kernels, `pose_capture` and `pose_apply` (both languages).
- **Editing the rig**: wheel or [ ] over a sphere sizes it, Shift+drag moves it alone,
  right-click removes it, Delete clears the rig after a Y/N prompt. In this brush held
  Shift is not Smooth; the double-tap lock still is.
- Spheres draw through the mesh and only while Pose is in hand; the hovered set lights up
  and the hovered sphere shows its reach. Ctrl+Z on a bend also restores the sphere.
- Not yet: the rig isn't saved in the project file; adding or removing spheres isn't on
  the undo stack; 32 bones per linked set.

## 2026-10-21 — Clay lays a thicker layer
Each stroke builds or carves about a third more (layer thickness 0.12 → 0.16 of the radius). User-tested.

## 2026-10-21 — Paint hardness: wider range, holds at speed

*Built GL, wgpu and web; shader gate 69/69. Hand-tested by the user on the desktop.*

- **Hardness spans further.** 0% now fades from the brush centre (it held solid out to 15%),
  and 100% is a crisp core out to 87% of the radius with a short rim (was 70%). The top of
  the slider is steep, so the last stretch is where the edge tightens.
- **Speed falloff no longer drains paint hardness.** It used to scale hardness down while
  moving, so 100% never arrived mid-stroke. For paint it now widens the soft rim instead:
  full stays full, lower settings still feather a little on fast strokes. Sculpt brushes
  are unchanged.
- Worth knowing: the alpha stamp (Soft, Ring...) multiplies over hardness and is shared by
  Draw, Mask and Paint, so a Soft stamp picked for sculpting makes paint fuzzy at any
  hardness. Round = hardness alone.

## 2026-10-21 — Unselected colour picker; Clay Melt moves to Brush properties

*Built GL, wgpu and web; shader gate 69/69. Hand-tested by the user on the desktop.*

- **Burger menu → Unselected colour...** opens a colour wheel (with a hex field) for the
  tint on deselected objects, live as you drag and saved with the settings. The tint
  multiplies the shading, so meshes read a little darker than the swatch. It rides the
  matcap uniform block's three spare floats, so the layout is unchanged.
- The default tint is now a neutral light grey, `#A5A5A5`, instead of the dark bordeaux.
  The merge dialog and the manual say "unselected" instead of "red".
- **Clay's Melt** left the options dock (all skins) for the Brush properties window, under
  a Clay heading, as a 0–100% slider.

## 2026-10-21 — Speed falloff: running start

*Built GL and wgpu. Hand-tested by the user on the desktop.*

- A stroke now starts at the speed the hand already had while hovering, instead of from
  standstill at full strength, so a crease pressed mid-sweep no longer begins with a heavy
  blob. A pause before pressing still gives a full-strength start. Orbit, pan and slider
  drags don't count, and cursor warps are ignored.

## 2026-10-21 — Brush properties window

*Built GL, wgpu and web. Hand-tested by the user on the desktop.*

- **Burger menu → Brush properties...** opens a window framed like Key bindings. It holds
  the knobs a brush has beyond the four meters, starting with Crease's Dot and Build, which
  left the options dock. Changes apply as you drag and save with the other settings; Esc or
  Close shuts it, and shortcuts are off while it is open.

## 2026-10-21 — Crease: Dot and Build

*Built GL, wgpu and web; shader gate 69/69. Hand-tested by the user on the desktop, who set
the defaults.*

- **Dot** (default 60%): 0% is the groove along the stroke, 100% makes every dab a round
  pit, and in between each dab is an oval. The pinch blends the same way, onto the line or
  onto the dab centre. It rides in the crease kernel's old facing-threshold slot, so the
  uniform block layout is unchanged.
- **Build** (default 10%, 0 = off): while the brush rests mid-stroke it keeps dabbing where
  the last dab landed, up to 20 a second at 100%. A click-and-hold sinks a pit. A long
  pause adds at most one dab per frame, so nothing bursts.

## 2026-10-21 — Crease: rolls into the surface, deeper, follows turns

*Built GL, wgpu and web; shader gate 69/69. Hand-tested by the user on the desktop (shape
and depth).*

- **Depth profile flat at the rim**: `(1-x)^2 (1 + x + 2x^2)` replaces the straight
  `(1-x)` flank, which met the surface at an angle and left a visible edge line. The centre
  keeps its V (slope -1) and the narrow `(1-x)^10` tip; hardness still narrows it.
- **Pinch eases off at the rim too**: pull `x(1-x)^2`, scaled 27/16 so its peak matches the
  old pull. Still order-preserving (per-dab fraction at most 0.59 < 1).
- **Deeper**: depth constant 0.48 → 0.60.
- **Follows turns**: the squeeze axis now comes from a chord over the last ~0.6 R of the
  path instead of a 0.15 running average of single steps, which trailed a turn by ~1.4 R.
  Where the path folds back (a scribble) the chord is skipped and the axis holds, so the
  scribble fix stands.

## 2026-10-21 — Modern skin: buttons react to the pointer

*Built GL, wgpu and web. Hand-tested by the user on the desktop.*

- **Hover**: the tile grows a little (1.06x) and its icon to 1.15x.
- **Selected tool or mode** (left rail): the icon holds at 1.25x and gives a short sideways
  wobble when it becomes active, by click or by shortcut.
- **Tool options dock**: chips, colour swatches, sliders and the checkbox grow to 1.15x
  while hovered or dragged (their drawn vertices are scaled; the hit area stays put).
- All on springs, played at 0.85x the original duration. Classic, DOS and Y2K skins
  unchanged.

## 2026-10-21 — Individual brush sizes: off by default again

A fresh install (or Reset) starts with one shared brush size; existing settings keep their choice.

## 2026-10-21 — v0.3.5 — Browser: the ring stays put after a slider drag

*Built web; hand-tested by the user in Chromium and Firefox on the desktop.*

- **After a size/strength/hardness drag, the ring carries on from where it rested** instead
  of jumping a whole drag's distance. v0.3.4's fix for this didn't hold.
- Cause (traced): when Chromium releases the pointer lock, its first pointer event reports
  where the hand *would* have taken the pointer, with zero movement; the real pointer lands
  back on the grab point one event later. That ghost is now held on the grab point.
- Firefox on Linux has no lock, so the pointer really does move: there the next position
  gets an offset that continues from the grab point. The offset clears at the canvas edge,
  over menus and panels (so clicks land under the visible arrow), and for pens and fingers.

## 2026-10-21 — v0.3.5 — Speed falloff thins fast strokes a little

*Built GL, wgpu and web; hand-tested by the user on the desktop.*

- With speed falloff on, a fast mouse or finger stroke now also gets slightly thinner, at a
  tenth of the rate its strength drops, and never below 80% of the brush size. Slow strokes
  keep their size. Dab spacing follows the thinner stroke, so it stays gap-free.

## 2026-10-20 — v0.3.4 — Speed falloff: fast strokes land lighter

*Built GL, wgpu and web. Hand-tested by the user on the desktop.*

- **New "speed falloff" slider** in the menu, under max effect (one shared value, 0% = off,
  the default). With a mouse or finger, the faster the stroke the lighter it lands, and a
  little softer (hardness drops at half the rate). Slow strokes keep full strength. A pen
  uses its real pressure instead; Move and Limb ignore it.

## 2026-10-20 — v0.3.4 — Crease cuts a sharp V

*Built GL, wgpu and web; shader gate 69/69. Hand-tested by the user on native wgpu (mouse),
including the wide-V and scribble changes.*

- **A V-shaped cut with a sharp point, not a flat-bottomed trough.** The profile is now
  shaped across the stroke line instead of around each dab's centre, so overlapping dabs
  no longer blur it round. Nearly straight flanks plus a narrow extra cut at the tip;
  Hardness narrows the V (it used to widen a flat plateau). Somewhat deeper than before.
- **The pinch gathers the flanks** into a tight band, pulling hardest half-way out, so the
  tip has vertices to be sharp with. It still only contracts toward the line, so
  neighbours can't fold over each other.
- **Scribbling over a spot no longer breaks the normals.** The squeeze direction averages
  over more dabs, and the pull eases off while a stroke moves sideways to it (a scribble's
  turnarounds), instead of dragging the same verts somewhere new on every pass.

## 2026-10-20 — v0.3.4 — Browser: size/strength/hardness drags move smoothly again

*Built web; hand-tested by the user in Firefox and Chromium on Linux (KDE Wayland).*

- **Firefox no longer snaps the value to 0 or 100.** Under the pointer lock it reported
  every other move as the pointer's distance from the grab point (-1, +153, -1, +152, ...).
  Firefox on desktop Linux now skips the lock, and the slider reads the real pointer
  position step instead. Its pointer stays where the drag left it, since a browser can't
  move it back.
- **Chromium keeps the lock**, so the pointer returns to the spot where the drag began.
  The one-frame flash of the ring out at the dragged-to spot on release is gone.

## 2026-10-20 — v0.3.3 — Layers panel: double-click to rename, drag to reorder

*Built GL, wgpu and web. The user's first hand test found a bug (renaming one layer also
renamed Base, and Base couldn't be selected); fixed, and the retest passed.*

- **Double-click a layer's name to rename it.** Enter or clicking away keeps the new name,
  Esc drops it, an empty name keeps the old one. Shortcuts don't fire while typing.
- **Drag a layer row onto another to move it there.** A line on the target's edge shows
  whether it lands above or below. Neither the rename nor the move is undoable yet.

## 2026-10-20 — v0.3.3 — Edge wrap moves the pointer on Wayland; no wrap in the browser

*Built GL, wgpu and web; hand-tested by the user on native wgpu (Wayland, KWin 6.8, mouse):
"perfect wraps all around".*

- **Wayland wraps the way X11 does: the pointer jumps to the far edge.** KWin (and any
  compositor offering `wp_pointer_warp_v1`) lets an app move the pointer inside its own
  window during a drag. Chisel's own pointer lock is gone, and with it the hand-back on
  release, the hold between strokes and the staircase they caused. A compositor without
  the protocol gets no wrap: drags stop at the edge.
- **The browser no longer wraps.** It can't move the pointer, and capturing it put the
  pointer back wherever the capture began. Slider drags still capture, as before.

## 2026-10-20 — v0.3.3 — Short strokes land where you aim

*Built GL and wgpu; hand-tested by the user on native wgpu (Wayland, mouse): "felt better".
Web build not exercised; only the stroke-end fix reaches it.*

- **Side-by-side strokes no longer creep down the screen.** On Wayland, every mouse drag
  grabbed the pointer from its first frame so it could wrap at the window edge. Letting go
  handed the pointer back short of the return trip, so a row of quick `|||` strokes started
  lower each time and the frozen arrow flashed between them. Logged per stroke: with the
  grab, start heights ran 315 → 841 px over seven strokes; without it they stay within a
  ~100 px band. The grab now only happens when a drag comes within 64 px of an edge (more
  when moving fast, so a flick still gets caught before it crosses). Strokes in the middle
  of the window never take it. Edge wrap itself is unchanged.
- **A stroke reaches the point where you let go.** The release frame finished the stroke
  before drawing that frame's motion, so the last stretch was dropped: ~15 px a release,
  up to 82 px on a quick flick (106 releases measured). It now draws up to the exact
  release point (not beyond, so the move back up isn't drawn) and finishes the stroke one
  frame later.

## 2026-10-20 — v0.3.3 — Shader checks in CI

- **Every WGSL shader now goes through the browser's compiler on each push.**
  `tools/check-wgsl.py` hands all 69 (the kernel files plus the render shaders inside
  `src/`) to headless Chrome's WebGPU and fails on anything Tint rejects. The native build's
  WGSL compiler is more lenient than the browser's, and that gap shipped dead brushes twice;
  the check catches both of those bugs when they're put back in. Runs locally in ~5 s.
- **The GL compute test works again and covers every GLSL kernel.** It had drifted: the mask
  kernel gained its block-list and brush-alpha inputs and a 64-wide workgroup, so the test
  fed it a stale layout and failed. It now matches, and it compiles all 53 `.comp` files
  instead of just the 5 SDF ones. The new **Shader Checks** workflow runs both on software
  GPUs.
- Dropped an unused GL header from `brush.cpp`.

## 2026-10-19 — v0.3.2 — Fill bucket stops at paint

*Built GL, wgpu and web. Off-screen test passed (a soft-edged painted line walls a fill,
hard and soft, nothing crosses it). Hand-tested by the user on native: "perfect".*

- **Existing paint walls the fill, like the mask.** Paint that differs clearly from the
  colour you click (about 15%) stops the bucket, read from what you see, so line work on
  its own layer walls a fill on another. Everything the mask edge does carries over:
  Hardness melts the fill into the stroke, repeat fills creep into it, Ctrl+Z steps back.
  **Stop at paint** in the paint options (on by default) turns it off to fill straight
  over paint.

## 2026-10-19 — v0.3.2 — Fill bucket: Hardness is the edge on the mask, repeat fills creep, B key

*Built GL, wgpu and web. Off-screen tests of the edge weights passed (hard wall, soft mask,
repeat fills at full and half strength). Hand-tested by the user on native: "works well".*

- **Hardness is back on the bucket**, now as the fill's edge where it meets the mask. High:
  a hard clash right along the mask line. Low: the fill melts across the line over up to
  one brush radius, a little way into the masked area, instead of leaving a jagged gap.
  The ring shows the width before you click.
- **Repeat fills creep.** Filling the same spot again with the same paint pushes the soft
  edge further across the mask, about half its width per click, keeping the same smooth
  slope (no rims). Ctrl+Z steps it back; any other edit in between starts it over. At full
  Hardness there is nothing to creep.
- **The bucket's key is B** in paint mode. Autosmooth is sculpt-only now, so F is Focus
  everywhere again.

## 2026-10-18/19 — v0.3.2 — Fill bucket with patterns and gradients, paint mode's own dock and shortcuts

*Built GL, wgpu and web (`27453da` through `5d2b92d`). Off-screen self-tests passed: mask
walls hard and soft, masked click, separate pieces, erase and its undo values, gradient
ends, two-colour blend, pattern period, rotation, click-anchored projection, seamless tiles,
strength. On the phone (Android Chrome, GitHub Pages builds) the user tried the fill,
patterns and gradient: "everything works from what i can see". The bucket's own Size and
Strength and the greyed Hardness came after and haven't been on the phone yet. The desktop
checklist (`fill-bucket-tests.md`) is still open.*

- **Fill bucket.** `F` in paint mode, or its dock button. Click the model and it fills the
  unmasked area you clicked, on the active layer, with the paint colour. **Ctrl+click
  erases** that area. The mask is the wall: a vertex masked 50% or more stops the fill, and
  a soft mask edge stays soft on the filled side. Separate pieces of a model fill
  separately. One Ctrl+Z undoes the whole fill. Mirror X doesn't apply to it yet.
- **Fill patterns.** The bucket has its own swatch beside its button, like a brush's alpha,
  opening a strip of patterns: Solid, Gradient, Stripes, Checks, Grid, Dots, Zigzag (drawn
  in code, seamless). A pattern paints with both colours: black parts get the main colour,
  white parts the secondary. Ctrl erases through it instead: black parts are erased, white
  parts left alone. With no UVs to hang it on, it's projected from three directions and
  blended by which way the surface faces. The directions are the click's: the main one
  looks straight down onto the spot you clicked, upright as you see it, so the pattern
  spreads out from there undistorted and the blending only happens out at the rim, where
  the surface turns away. Detail is limited by vertex spacing: fine patterns need a high
  level.
- **The bucket has its own brush feel**, separate from the paint brush. **Size** is the
  pattern's repeat: one tile across the brush ring, which shows while a pattern is picked.
  **Strength** is how strongly the whole fill lands over what's there. Hardness has no
  job on the bucket, so it shows greyed out while the bucket is armed. **Rotate** sits in
  the paint options.
- **Gradient fill.** Pick Gradient, then drag across the model: the clicked area runs from
  the main colour at the press to the secondary at the release, in the direction you
  dragged. With Ctrl it erases at the press and fades back to untouched by the release. A
  line shows the drag. Released off the model, the far end sits level with the press,
  facing you.
- **Paint mode has its own dock**: Paint, Fill Bucket, Colour Picker, then Smooth and Mask.
  Mask lives there because masking is how you fence off what the bucket fills; picking it
  keeps you in paint mode. In every skin (Classic keeps its old layout, keys still work).
- **Each mode has its own shortcuts.** Sculpt brush keys work in sculpt mode, paint tool
  keys (`F` bucket, `C` picker) in paint mode; view, file, mask and brush-feel keys work
  everywhere. A mode's own key wins a shared letter, so `F` is Focus except in paint mode.
  The colour picker is now its own rebindable shortcut instead of borrowing Crease's key,
  and the Key bindings window only warns about a clash where both keys would be live.

## 2026-10-18 — v0.3.2 — Paint smooth on layers: visible again, and no more gigabyte readbacks

*Built GL, wgpu and web. Tested by the user on native WebGPU at level 8 with layers: small
smooth strokes blur again; the log shows no arena fallbacks and at most 7 MB read back per
stroke (was 1.1 GB).*

- **Smoothing on a layer could silently stop showing.** After a paint or smooth dab, the
  layers are re-blended only over the vertices the dab listed. A dab that ran out of list
  space changed colours the list didn't name, and those stayed on screen unblended. Such
  dabs now re-blend the whole mesh (one cheap pass, and rare). Latent since layers shipped.
- **Smoothing nothing made every later dab huge.** Paint-smoothing a spot the active layer
  doesn't cover changes nothing. After 32 such dabs, the size estimate read its all-zero
  history as "no history" and reserved, then read back, the whole mesh on every dab: about
  1.1 GB of readback for one small stroke at level 8, with the list ring full and growing.
  An all-zero history now means "small".

## 2026-10-18 — v0.3.2 — Native WebGPU: a missed frame no longer kills the app

- When the compositor doesn't hand over a frame in time (seen on KWin as status 3,
  Timeout), Chisel drew into nothing and the graphics layer aborted the app. That frame now
  goes to a spare offscreen image and isn't shown, and nothing is presented without a frame.
  Native WebGPU only; GL and the browser never hit it. Stress-tested by the user at ~4M
  tris with no crash (the timeout itself didn't recur in the logged run).

## 2026-10-18 — v0.3.2 — PLY export stands upright in Blender

- PLY files are now written Z-up, the way Blender reads them, so an export no longer lands
  lying on its back. Chisel marks its own PLYs and turns them back on import; other PLYs
  and older Chisel exports import as before. Tested by the user in Blender, with new and old files.

## 2026-10-18 — v0.3.2 — Paint layers survive saving

*Built GL, wgpu and web. A scratch round-trip test passed (every layer field and pixel
exact, with and without subdivision levels; a damaged or stripped layer section loads
flattened). Hand-tested by the user: a 3-layer save/quit/reload with Multiply and clip,
painting and level changes after the load, models without levels, mixed scenes, old files,
and the browser.*

- **Saving keeps every layer**: order, names, visibility, opacity, blend mode, clip and
  the active layer.
- **Older Chisel versions still open these files**, showing the blended picture as one
  layer. The file format version didn't change: the blended picture stays where it always
  was, and the layers ride in an extra section that older readers skip. A damaged layer
  section loads the model flattened rather than failing.
- Models without layers save byte-for-byte as before. Models with layers cost a little
  more, since the layer you're painting on is also stored on its own.

## 2026-10-18 — v0.3.2 — SDF merge: no more colour fringe at joins

- Merging a coarse model into a dense one left a ragged band of the dense one's colour
  around the join. Paint now comes from the closest surface that's still on the outside
  of the result, not the closest vertex, which a buried or across-the-crease neighbour
  could win. Tested by the user on native.

## 2026-10-17 — v0.3.2 — Paint layers (branch `paint-layers`)

*Built GL, wgpu and web; shaders clean on GL, naga and Tint. GPU and CPU composites
are compared vertex by vertex. They're identical at full opacity; below it about 0.1% of
verts differ by 1/255, which is float rounding at the 8-bit boundary, not a logic error.
Hand-tested by the user on native: the panel, blending, clip, tools, undo, merge, every
level operation, remesh, single-model SDF, undo after remesh, the per-row trash can,
two-model SDF merge plus its undo (layers come back), save and reload (one flattened
layer, as expected) and PLY export (colours carried; Blender's PLY importer assumes
Z-up, so set Up Axis: Y). Browser (Chromium/WebGPU): layers, save/load and the
rest re-checked by the user; the Tint shader gate is clean (39 pipelines, no WGSL errors).*

- **Layers for vertex paint**, kept minimal. A **Layers panel** in
  paint mode lists layers top first, with an eye and click-to-select per row. Below the
  list are the active layer's **blend mode** (Normal, Multiply; more get added as one case
  each), **opacity**, **Clip to layer below**, and **+ / Up / Down / Merge visible**. Each
  row ends in its own **trash can**, kept away from **+** so a stray click can't cost a
  layer (deleting isn't undoable yet). Up to 16 layers.
- **No mask layer type.** A mask is an ordinary layer with a blend mode. Clip (a
  clipping mask) confines it to where the layer under it is painted. The sculpting mask is
  unrelated and unchanged.
- **Merge visible**: shown layers merge onto transparent, so unpainted
  areas stay unpainted, and hidden layers are kept.
- **Erase (Ctrl) on a layer now goes transparent** and shows what's underneath. On the
  bottom layer it still looks like erasing to white.
- **Paint undo knows its layer**: Ctrl+Z switches back to the layer a stroke was painted
  on. Adding, deleting, moving and merging layers isn't undoable yet.
- The eyedropper picks the blended colour you see. Layers work at every subdivision level.
- **Old files load unchanged** as a single Base layer.
- **Layers survive** level switches, subdividing up, dropping a level, remesh (mirror
  included), SDF of a single model and the pre-remesh rescue undo. An SDF merge of
  several models flattens to one layer and says so in the console. PLY export writes
  the blended result.
- **Fixed: black polka dots after subdividing.** The helper that colours new in-between
  vertices forced them opaque, a leftover from when all paint was opaque, so a layer's
  soft edges and erased patches came out as solid black dots. It now averages coverage
  too, and opaque paint averages exactly as before.
- **Not yet:** saving flattens layers to the blended result (the file format comes next).
- How: layers store premultiplied RGBA with alpha as coverage. Only the active layer is
  stored in full (it's `Mesh::color`, so every existing paint path still works on it);
  the others keep only the vertices they cover, so a 2%-painted layer at 10M verts is
  1.5 MB, not 38 MB. A new `color_composite` kernel re-blends each dab's touched verts on
  the GPU without readback. `CHISEL_PAINT_PARITY=1` (native) checks it against the CPU
  composite after every layer edit.

## 2026-10-13 — v0.3.2 — Phone layout: brush button starts grown, Ctrl/Shift flank the model

*Built on the taptop and deployed to the GitHub Pages phone build the same day; brought
to main 2026-10-18. Tested in headless Chrome with touch emulation at UI scale 50 % and
100 % (button placement, first-tap strip, brush panel growth hides the buttons). Since then in everyday use on the phone through the GitHub Pages build: "works pretty
damn well" (user, 2026-10-18).*

- **The touch brush button is drawn at its grown size (1.5x) from the start**, so the
  first tap opens the brush strip instead of only growing the button. The other docks
  keep tap-to-grow.
- **Ctrl on the left edge, Shift on the right**, side by side just above the bottom docks
  (the higher of the brush panel's rest top and the status panel's top), up to 102 px.
  On a short screen with no room there (100 % on a landscape phone) they drop to just
  under the brush button instead, sized to the gap before the brush panel. Hidden while
  a dock is grown or a popup (strip, menu) is open, since page buttons sit above the
  canvas and would cover it.
- **The status panel never moves**: pinned bottom-right and drawn behind the other docks,
  which may cover it. It used to lift above the brush panel when they met.
- **The brush settings panel grows over everything** — opaque and on top — instead of
  pushing the options panel and status panel aside; they and the buttons read its rest
  size. Beside the rail, it now clears the brush button's real (1.5x) width.

## 2026-10-13 — v0.3.2 — Touch input wakes the idle frame skip

*Built GL and web. The taptop wrote a near-identical copy the same day; main keeps this
one. The copy is what the GitHub Pages build runs, and it works on the phone (user,
2026-10-18); this exact version reaches the phone with the next deploy.*

- The idle skip wakes on ImGui's event queue, but pinch zoom / two-finger pan, the
  on-screen Ctrl/Shift buttons and the switch into touch mode arrive from the page
  through `chisel_touch_*`, outside that queue. Each now sets `wake_requested`, and a
  two-finger gesture in progress counts as busy, so a pinch started after a second of
  stillness moves the camera at once, and a latched modifier or a layout change is drawn
  straight away.

## 2026-10-12 — v0.3.2 — Phone: UI scale setting, bigger Ctrl/Shift

*Built GL and web. Tested in headless Chrome with touch emulation (layout size, backing
and tap mapping at 50 %). Since then in everyday use on the phone through the GitHub Pages build: "works pretty
damn well" (user, 2026-10-18).*

- **Menu > Appearance > UI scale** (web, 40–150 %, default 100): the whole page drawn
  smaller or larger, like Chrome's page zoom but stored with the other settings, so it
  survives cleared site data and a fresh install. At 50 % the app lays out at twice the
  window size and renders twice the pixels, then the page shrinks it to fit. Applies in
  touch mode only and is greyed out until a finger has touched the screen; desktop stays
  at 100. The slider applies on release, since rescaling mid-drag would move it out
  from under the finger.
  - A phone (coarse pointer) now starts in touch mode, so the saved scale holds from
    the first frame after a reload instead of waiting for a tap; the page applies it
    before the app loads, so there's no jump.
  - How: the canvas and the modifier buttons sit in a `#stage` laid out at 1/scale and
    CSS-scaled back down; the DOM pointer feed and the pinch pan divide client pixels by
    the same factor.
- **Ctrl/Shift buttons 102 px** (from 64), the biggest targets on screen, still capped
  by the height under the brush button. The brush panel clears their column. Labels and
  corners scale with the button.

## 2026-10-12 — v0.3.2 — Phone: every dock grows on tap; installable offline PWA

*Built GL and web. Dock growth tested in headless Chrome with touch emulation (grow,
second tap presses, outside tap shrinks, layout holds still). The PWA was installed and
run on the phone, save/load included, and picks up new builds by itself. Since then in everyday use on the phone through the GitHub Pages build: "works pretty
damn well" (user, 2026-10-18).*

- **Tap-to-grow for all docks in touch mode**, the way the brush panel already works: the
  file bar, the command bar, the modes dock and the touch brush button. The first tap
  only grows the dock and its buttons ignore it; once grown its buttons work; a tap
  anywhere else shrinks it, and that tap never reaches the model. Desktop is unchanged.
- **Grown size**: 2x (the brush button 1.5x, it is already 64 px), capped so the dock
  stays on screen — the command bar is wider than a landscape phone at 2x, so it stops
  at what fits.
- **A grown dock is opaque and on top**, so it reads cleanly over the docks it covers.
  Anything laid out off a dock (the modes under the file bar, the rail under the modes,
  the modifier buttons under the rail) keeps using its resting size, so growing one
  never shoves the others around.
- While a popup is open (the menu, the brush strip, the first-launch card) the docks
  keep their size; the tap that closes the popup doesn't shrink them.
- `[dock] … grow / shrink` lines in the log, like the strip's.
- **Installable PWA**: `packaging/web/pack-pwa.sh` builds a folder with a manifest, icons
  and a cache-first service worker, served at https://t4pan.github.io/chisel/. Installed
  from Chrome on Android it launches fullscreen and runs offline. A new build shows an
  "Update ready — save first" pill (Reload / Later); it never reloads on its own. The
  service worker only registers top-level on a secure origin, so the itch build is
  unaffected.

## 2026-10-12 — v0.3.2 — Phone layout: modifier buttons, collapsible brush strip, tap-to-grow panel

*Built GL and web. Modifier buttons, the brush strip and the panel position were
user-tested live on the phone. The tap-to-grow panel, the landscape drag-offset fix and
the fullscreen tap fix were committed before a phone test (the laptop went down mid-test). Since then in everyday use on the phone through the GitHub Pages build: "works pretty
damn well" (user, 2026-10-18).*

- **Touch mode.** The page flips into it at the first finger and back out at the first
  real mouse move, so a touchscreen laptop follows whatever was used last. Everything
  below is gated on it, so desktop is unchanged. `CHISEL_TOUCH_UI=1` forces it on native
  builds, for layout work.
- **On-screen Ctrl (invert) and Shift (smooth)**, stacked down the left edge under the
  brush button. Hold one for a held key, or tap quickly to latch it on until the next
  tap. They are page elements laid over the canvas, not ImGui, so a thumb on them never
  reaches the canvas. GLFW keeps treating the sculpting finger as the mouse, and the
  pinch tracker doesn't count the thumb. The app sets their position and size from its
  layout, and they hide while the brush strip is open. The cursor now follows the first
  finger on the *canvas*, not the page's primary pointer, which is the thumb whenever a
  button is already held.
- **The brush rail collapses to one 64 px button** showing the current brush; nine
  buttons ran off the bottom of a landscape phone. Press and drag down and a strip of
  every brush, with names, drops out. The row under the finger lights up and lifting
  picks it. Holding near the strip's ends scrolls it. A plain tap leaves the strip open:
  drag to scroll, tap a brush to pick, tap elsewhere to close. Hit-testing is done by
  hand, because opening the popup takes ImGui's active item away mid-gesture.
- **The brush settings panel** is narrower at rest (150 px, 208 in DOS). A tap doubles it
  (meters, text and width) for finger-sized adjusting, and a tap elsewhere shrinks it
  back. That closing tap is captured, so it never drops a dab, and the tap that opens it
  doesn't set a value. It keeps its normal place beside the rail.
- Fixed: in landscape the strip highlighted the wrong row while dragging. The edge
  scroll overshot the end of the list, and the row was read before the overshoot was
  clamped.
- Fixed: tapping the brush button in fullscreen was treated as a drag. A finger never
  sends `mouseenter`, so ImGui's GLFW backend thought the cursor was outside the window
  and polled `glfwGetCursorPos` every frame. Those coordinates drift about 20 px in
  fullscreen and overwrote the accurate DOM-fed position. The web build now marks the
  cursor inside once and drops ImGui's enter/leave callback. This may also sharpen every
  other UI tap in fullscreen.
- LAN dev aid: served from the test server's port (8642, never itch), the page relays its
  console and touch pointer events back to `~/CHISEL/.lan-https/serve.py`, so phone logs
  show up on the laptop. `[strip]` printfs log the picker's transitions.

## 2026-10-12 — v0.3.2 — Fullscreen button on the web; canvas fits mobile Chrome

*Built GL and web. The bottom-bar fix was confirmed by the user on the phone; the
fullscreen button in its final spot was committed before a phone test.*

- A fullscreen button sits just before the burger in every skin (Modern/DOS top bar,
  bottom of the 2000s column, Classic corner island), web only. It and Tab now do real
  browser fullscreen (`requestFullscreen`, Android nav bar hidden); the web Tab used to
  toggle a window decoration the browser ignores. The icon reads the browser's state
  every frame, so leaving via Esc or Android's back gesture flips it back. New
  `UiFullscreen`/`UiFullscreenExit` icons, vector and 16x16 DOS pixel art.
- The canvas is `100dvh` tall, not `100vh`. Mobile Chrome's 100vh is the height with
  the address bar retracted, so while the bar showed the canvas overran the screen and
  the bottom panels sat under Android's back/home bar.

## 2026-10-12 — v0.3.2 — Touch controls for phones: pinch zoom, two-finger pan

*Built GL and web; all of it tested by the user on a Moto g84 (Chrome, 1.3M tris).*

- Two fingers pinch to zoom and slide to pan, as one gesture: a pinch can turn into a
  pan mid-motion. Both are 1:1, so the model stays under the fingers. Pan is rescaled
  from the middle-drag rate, which ran about twice the finger on a phone-sized view.
- Emscripten's GLFW turns only the first finger into a click, so that finger has
  already started a stroke or orbit when the second lands. If the second lands within
  300 ms, the stub is taken back: the orbit is undone, and the stroke is undone only if
  it actually pushed an entry, so the stroke before it is never eaten. Until every
  finger lifts, the leftover finger does nothing.
- A gesture counts as camera movement, so the screen buffers aren't re-rendered every
  frame during it (it cost a full extra MRT pass per frame and made pan crawl).
- A finger has no hover, so stroke-vs-orbit was decided by where the last finger
  lifted. A single touch now re-reads the plane cache at the press point on its first
  frame and re-latches before anything moves.
- Desktop mouse and pen input is unchanged.

## 2026-10-11 — v0.3.2 — Folds shade cleanly again: Max normals get a sliver guard

*Built GL, native WebGPU and web; GL and native WebGPU shaders compile clean. Tested by
the user on the web build (Firefox) with `monstabrain_001`: folds that showed broken
shading load clean. Chrome/Tint gate clean (desktop, 2026-10-12). Merged to main.*

- Since v0.2.10 vertex normals use Nelson Max weighting, which scales a face's say by
  ~1/(edge length)^2. Where vertices cross over in a fold, the crushed slivers have tiny
  edges, so one wrong-facing sliver could outvote a vertex's whole ring and flip its
  shading. Area weighting (pre-v0.2.10) gave slivers almost no say, which hid bad
  geometry. Each vertex now sums both in the same pass: where they agree (all clean
  geometry, the UV sphere included) Max wins outright; past 15 deg of disagreement the
  result smoothsteps to the area normal, fully by 35 deg.
- A plain edge-length floor was considered and rejected: any floor that leaves the UV
  sphere's legitimately short pole edges alone still lets a crushed sliver carry ~25x a
  normal face's weight.
- `cascade_normals` (the level-switch shader, WGSL + GLSL) was never moved to Max in
  v0.2.10 and still area-weighted. So a level switch shaded the forgiving way and the
  next stroke the strict way — which is why a Shift+D → Ctrl+D round trip seemed to fix
  broken folds until you sculpted again. All six sites now match: `recompute_normals`,
  `recompute_normals_partial`, and the `compute_normals` + `cascade_normals` shader pairs.

## 2026-10-10 — v0.3.2 — Idle frames are skipped: an untouched model costs almost nothing

*Built GL, native WebGPU and web; measured by the user on the web build (Firefox,
taptop). The "nothing freezes" checklist (springs, tooltips, held-key rotation, toasts,
remesh progress) is still owed. Merged to main 2026-10-12.*

- Chisel used to repaint the whole scene and UI on every screen refresh, even with
  nothing changing. Now each frame first asks whether anything happened: new input
  (ImGui's event queue sees every key, button, wheel and pointer event on both targets),
  a resize, pen samples, a held key or button, a stroke or its pen-up cleanup, remesh /
  voxel merge, a toast still counting down, a pending screen-buffer refresh, a text
  field with a caret, a file drop or web import. If nothing did, drawing continues for
  one more second, then stops. That tail covers what keeps moving after input stops
  (button springs, tooltip delays, the cursor ring's LERP, a flag a finishing job
  chains into) without a trigger per animation.
- A skipped frame presents nothing: the browser keeps showing the last canvas; native
  sleeps in `glfwWaitEventsTimeout(0.1)` instead of spinning. Settings still autosave
  while idle. Benchmark mode never skips.
- The first frame after an idle stretch clamps ImGui's DeltaTime to one frame: ImGui
  measures it from the last *drawn* frame, so the gap would otherwise count down a toast
  raised by the waking keypress before it was ever shown. The FPS readout holds its
  last real value until a full drawn second.
- Measured with `gpuwatch` (a new taptop tool that reads the graphics clock, because
  amdgpu's busy % reads 100% at the 200 MHz floor on this Raven APU): idle Firefox
  went from ~115% of a core to 5% (max 11%), graphics clock idle 100% of the time,
  temps 55°C → 41°C. Sculpting costs the same as before.

## 2026-10-10 — v0.3.2 — Native WebGPU builds against GLFW 3.3 again

- The Wayland surface path called `glfwGetPlatform` (GLFW 3.4+) unguarded in
  `main.cpp` and `wgpu_window.cpp`, so `build-wgpu` failed on distro GLFW 3.3
  (Mint/Ubuntu 24.04). Same version guard the rest of the code uses; 3.3 takes X11.


## 2026-10-08 — v0.3.2 — Edge wrap puts the pointer back where the ring is (Wayland)

*Built GL, native WebGPU and web; tested by the user on native Linux (KWin 6.7, mouse).*

- After a wrapped drag the pointer used to reappear beside the edge it first crossed
  (worse in a window than fullscreen). GLFW's Wayland pointer lock never sends the
  lock's position hint, so the pointer can only come back where it was frozen. Chisel
  now takes its own lock (pointer-constraints + relative-pointer, in `tablet.cpp`) on
  the drag's first frame, while the pointer is still over the window, and on release
  hints the ring's position, so KWin warps the pointer there. Sliders keep GLFW's lock:
  for them, back-where-it-started is the point.
- While that lock holds, absolute pointer reports are ignored and no wrap fires until
  KWin confirms the lock. Without this a stray report reset Chisel's cursor to the
  frozen pointer: the pointer landed back at the stroke start and Move jumped.
  The lock also outlives the release by 3 frames, re-sending the hint each one. Which
  of the two fixed the landing spot was never isolated; the delay costs ~50 ms.
- The two locks never overlap (that would be a protocol error that kills the
  connection): a slider capture ends the wrap lock first, and the wrap lock won't start
  while a slider holds GLFW's. Falls back to GLFW's capture if the compositor lacks the
  protocols. Browser behaviour is unchanged: it returns the pointer where the lock began.

## 2026-10-08 — v0.3.2 — Springy motion obeys its checkbox on the web

- The web build also deferred to the OS "reduced motion" setting, and a KDE animation
  speed of "instant" reaches Chrome as exactly that, so the springs were off with the
  box ticked. The checkbox alone decides now, on every platform.

## 2026-10-08 — v0.3.2 — Thinner ring at low strength

- Ring weight at 0% strength is 0.70x of the old line (was 0.95x); 50% and up unchanged.

## 2026-10-08 — v0.3.1 — Editable brush dock; ring weight follows strength

- Size / Strength / Hardness / Spacing rows in the Modern and DOS dock are click/drag
  sliders. A drag tracks the pointer exactly, a click springs; during an S/W/A/O hold
  the bar waits and springs on release.
- The size bar takes the cursor ring's hardness colour.
- Ring thickness follows strength (0.95x / 1.15x / 1.4x of the old line at 0 / 50 /
  100%); hardness only tints it, and its inner ring is gone.

## 2026-10-08 — v0.3.1 — Edge wrap works on Wayland and web

- Mouse drags (brushes, orbit, pan, zoom, object move/scale) wrap around the window
  edge on Wayland and in the browser too. Neither can warp the cursor, so the first
  wrap captures the pointer and carries on from its motion; the old fake warp made Move
  drags lurch. Pens don't wrap.

## 2026-10-08 — v0.3.1 — Closing only asks when there's unsaved work

- Title-bar X, logout or `kill` close at once when no mesh has changed since the last
  save or load; otherwise the quit dialog comes up and the taskbar entry flashes
  (KWin won't let it raise itself on Wayland). ESC still always asks.

## 2026-10-08 — v0.3.1 — Icon refresh

- Changed the app icon a bit (navy outline).

## 2026-10-08 — v0.3.1 — Reset asks first; file dialogs open centred; autosmooth off by default

*Built GL and native WebGPU; tested by the user on native Linux.*

- **Menu → Reset settings asks Y/N** ("Reset settings to defaults..."). Skinned
  dialog, centred, with **Cancel** as the highlighted default and Reset in alert red.
  Classic gets a bitmap line. It follows the drop-level confirm pattern:
  `reset_confirm_pending` sits in every modal guard (keys, drops, spin keys, cursor,
  sculpt), and Y sets `reset_settings_requested`, which main turns into
  `settings_reset`.
- **Native file dialogs open centred** (Open, Save, Export, Load Brush Alpha), via
  `display_file_dialog`. The position is set only while that key's dialog is open,
  with `ImGuiCond_Appearing`, so a dragged one stays put until it next opens. Web uses
  the browser picker and modals that were already centred.
- **Autosmooth now defaults to off.** A saved setting still wins, so existing users
  keep theirs until they toggle B or use Reset.

## 2026-10-08 — v0.3.1 — Quit asks first (title-bar X, logout, SIGTERM) with Save & Quit; Q/E step alphas; new Inflate + Pinch icons

*Built GL and native WebGPU; tested by the user on native Linux. Windows not yet run:
handoff `~/Projects/CHISEL/windows-ui-quit-handoff.md` (copy on SHARED).*

- **Quit dialog in the skin's own style** (Modern, DOS, 2000s; Classic keeps its
  bitmap line), everything centred: **Save & Quit** (S, primary), **Quit** (Y, red),
  **Cancel** (N / Esc). Save & Quit sets `quit_after_save`: a project with a file saves
  and closes; an Untitled one gets the Save window and closes once that save lands.
  Cancelling the Save window or a failed save drops the flag, and you are back in the
  app. Classic's line now reads "Quit? Y / N / S = save first".
- **Closing never skips the dialog.** The window-close callback (title-bar X, Alt+F4, a
  desktop's close request at logout) clears GLFW's close flag and raises the dialog.
  Only the dialog's Quit / Save & Quit close for real. Linux native also catches
  **SIGTERM / SIGHUP**: a flag the frame loop turns into the dialog, restoring a
  minimised window and requesting attention. It is checked before the minimised-frame
  early-out. SIGINT is left as the terminal's hard stop. systemd still SIGKILLs at its
  stop timeout, so a `systemctl poweroff` can only be delayed, not refused. Windows
  shutdown (WM_QUERYENDSESSION) is not handled yet.
- **Q / E step through the alphas** on Draw and Mask (toast names the one you land on),
  wrapped by the main loop, which owns the library. Paint still swaps colours, Select
  still spins. Every other brush, Smooth and Insert: nothing. The old brush cycling is
  gone; the bindings keep their stored ids, only their labels changed to Previous / Next
  alpha. Help card and MANUAL updated.
- **Picker strip alphas are bigger:** the bare stamp at 38 px in the 44 px slot, so the
  purple selection is a 3 px ring. The retract overlay draws them the same way.
- **New Inflate icon** (a round form with a smaller one swelling from its shoulder, from
  the user's sketch) and **new Pinch icon** (a filled waisted bar with arrows into the
  waist), in both the vector set and DOS's pixel set. Icon fills now use ImGui's
  concave filler. A path that closes onto its own start drops the repeated point first,
  or the ear-clipper sees a zero-area ear.
- **Shortcuts button removed** from the top-right dock (Modern / DOS): Menu → Key
  bindings lists and edits every key. The card still opens once on a first launch.

## 2026-10-08 — v0.3.1 — Modern skin: left-column layout, mode dock, alpha swatch, stacked readouts

*Built GL and native WebGPU; tested by the user on native. Modern and DOS share this
code; 2000s and Classic have their own layouts and are untouched.*

- **One left column.** The file bar (name, saved state, Save / copy / Open / Export)
  moved to the top-left corner. Below it, the **modes (1–4) are their own horizontal
  dock**, then the brush rail, then the brush readout, all flush on the same left edge.
  Mode tooltips open below the buttons. The rail is ~150 px shorter for it.
- **Brush readout is a vertical stack again**, headed "Draw - Tool Options" (the brush
  name in the title colour, the rest muted). Size / Strength / Hardness / Spacing are
  one row each: key badge, name, value, full-width bar. It sits under the rail, and
  goes back beside it on a window too short for both. The fit is judged on the tallest
  rail and readout seen at that window height, so switching brushes can't make it
  hop. Insert and Select stack their controls in the same slot.
- **Clay / Paint options** sit bottom-aligned just right of the readout. They used to
  stack on top of it, which would now run into the rail.
- **Status panel (bottom right) reworked:** name + unsaved with fps opposite, then
  Tris, Verts, Level ("6 of 9") and Normals (Interpolated / Flat) as label-value rows,
  then Mirror and Autosmooth chips. Its narrow-window "step up" check now counts the
  tool options too.
- **Brush alpha left the rail.** Closed, it is the bare stamp (black included, no
  frame), 88% of a button, hanging a little below the button of the brush it serves
  (Draw, Mask, or Paint in the mode dock). Its left edge is tucked under the dock:
  drawn on the background list so the dock paints over it, click target on the part
  that shows. Tip: "Brush Alpha". Clicked, a strip of all alphas widens out of the
  dock edge, with names on the swatch tips. After a pick (or a click away) it retracts
  the same way. ImGui closes a popup on the spot, so the retract is redrawn from the
  last frame's geometry on the foreground list. Critically damped, so the frame never
  outruns its contents.
- **Alpha previews are antialiased.** Each of the 16×16 cells stays flat and blends
  into its neighbour over 40% of a cell: crisp steps without jaggies. Full bilinear
  was tried first and read as blur. DOS keeps hard pixels.
- **Shortcut keys in the dock corners are easier to read:** Plex Mono Medium 11 px at
  90% (was Regular 9 px at 70%). DOS stays at its 8 px cell (16 would cover the icon),
  drawn white and doubled 1 px apart for weight.

## 2026-10-08 — v0.3.1 — Menu tooltips in the skin's own chip; opaque dropdown; shorter Sphere tooltip

*Built GL and native WebGPU; tested by the user on native.*

- **Burger-menu tooltips use the skin's chip, like the brush dock.** They were ImGui's
  stock tooltip at the cursor, which in a long menu covered the next control. All 19
  (settings + Appearance) now go through `ui_skin_menu_tip()`: the dock's chip, parked
  to the LEFT of the menu at the hovered item's height (every skin docks the menu on
  the right). Classic keeps ImGui's tooltip, as its own islands do. The DOS chip was
  built for brush names: yellow capitals, cut at 63 chars, one line high. It gained a
  `body` mode for notes: normal case, white, as many lines as the text needs.

- **The Sphere dropdown in the burger menu was see-through.** The skinned menus (Modern,
  Y2K, DOS) set ImGui's popup background to transparent and paint their own panel
  underneath. A dropdown is a popup too, so it inherited the transparency and its list
  floated over the menu with no backing. Classic was close to solid but not quite (94%).
  `ui_skin_push_dropdown_bg()` now gives a dropdown the skin's own popup colour at full
  opacity. The colour is read at frame start, before any popup pushes over it. Any
  future dropdown in a skinned popup needs the same wrapper.
- **Sphere tooltip cut to "Takes effect on next launch".** The old one was a paragraph.
  The relaunch note is the one thing nobody would guess: Insert picks the new sphere up
  at once, but the opening ball only changes on the next launch.

## 2026-10-06 — v0.3.1 — Web: mouse wheel scrolls UI windows; Key bindings window in columns

*Built GL, native WebGPU and web; tested by the user in the browser and on native.*

- **The mouse wheel never scrolled an ImGui window in the browser.** On web, ImGui's GLFW
  backend drops GLFW scroll events on purpose and reads the wheel from its own canvas
  hook, which only `ImGui_ImplGlfw_InstallEmscriptenCallbacks` registers. We can't call
  that one, since it also takes over canvas resizing (the shell and main loop own that).
  `input_web_feed_imgui_wheel` registers just its wheel handler. Camera zoom still comes
  from GLFW's own listener. Found because the Key bindings list was the first window
  tall enough to need scrolling.
- **Key bindings window lays out in columns** so every key fits on screen at once. It
  picks the fewest columns that fit the window height (capped by the width), never
  splits a group, and balances the columns. "Fixed" is the last block. It only
  scrolls if the window is too small even at the widest layout.

## 2026-10-06 — v0.3.1 — Pen cursor visible over the title bar; Linux starts maximized

*Built GL and native WebGPU; tested by the user on native Wayland (Plasma) with the pen.
Native-only: the web build doesn't compile either path.*

- **Pen cursor went invisible over Chisel's title bar** (KDE Plasma, native Wayland,
  OTD relative pen). A tablet tool has its own cursor, which only the client sets, and
  KWin (6.7.5, `tablet_input.cpp`) never resets it when the pen crosses onto a
  server-side decoration — it does for the mouse. Chisel hides the pen cursor over the
  canvas (it draws its ring), so "hidden" carried onto the title bar and the invisible
  resize borders. A `set_cursor` sent after the pen has left is ignored, so a leave
  handler can't fix it: `wl_apply_cursor` now shows the arrow within **40 px of any
  window edge**, and re-checks on every pen motion, not once per frame, so a fast flick
  can't cross before the arrow is up. Slider drags (cursor locked) and fullscreen are
  left alone. Other apps escape this only because they show an arrow near their edges
  anyway. Worth an upstream KWin bug.
- **The window hung under the Plasma taskbar at startup.** Chisel opened at the full
  screen size without maximizing, so with the title bar added it was taller than the
  space above the panel. The Windows build already asked for a real maximize for the
  same reason; Linux now does too. GNOME hid this by auto-maximizing screen-sized
  windows; KWin doesn't. Tab into fullscreen and back restores cleanly.

## 2026-10-06 — v0.3.1 — Remesh and SDF-merge prompts become real dialogs per skin

*Built GL, native WebGPU and web; the user checked the look on native, then ran the
browser round (reported all good).*

- **Modern, DOS and 2000s** draw the remesh and merge prompts as modal dialogs in their
  own style: glass panel + violet main button / black CGA box + Turbo-style shadowed
  buttons / brushed gray + gloss tiles. **Classic** keeps its bitmap prompts. The
  modal dims the viewport and keeps clicks off the model.
- Every button shows its key (Remesh **Y**, Cancel **N**, Mirror merge **M**,
  Subtract **-**) and calls `press_dialog_key`, the same path the keypress takes, so
  clicking and typing can't drift apart. The merge dialog also has −/+ for the
  resolution, the extractor as two options with the current one lit, and the Adaptive
  toggle when there's density paint. Each button has a one-line hover tip.
- Both carry the undo line (green / amber / red: what Ctrl+Z can take back).
- **SDF merge progress** is a panel with a real progress bar.
- **"Remeshing..." had never shown, in any skin**: the remesh starts and finishes
  inside one frame, so the flag was cleared before anything drew. The remesh now
  waits one frame after Y, so the panel appears before the app pauses.

## 2026-10-06 — v0.3.1 — Rebindable keys (Key bindings window) + fullscreen moves to Tab

*Built GL, native WebGPU and web; full test recipe passed on native (layout fix after the
first look) and the user ran it in Chromium and Firefox. Tab doesn't toggle fullscreen in
the browser: use the itch page's fullscreen button or F11 (the user's call, fine as is).*

- **Fullscreen is Tab now; Space is unbound.**
- **Burger menu → Key bindings…** opens a centred window listing every shortcut, grouped
  like the shortcut card. Click a key, press the new one (Ctrl/Shift/Alt combos work).
  Picking a key another action already has shows a warning; **Continue** swaps the two,
  so nothing silently loses its key. **X** clears a binding, shown as `???`. **Save**
  applies and persists; **Exit** (or Esc) drops the changes with no prompt.
- **One table drives everything.** `key_callback`'s hard-coded switch is replaced by a
  `KeyAction` table in `input.h`. The shortcut card, every skin's tooltips and key
  letters (Classic, Modern, DOS, 2000s), and the "Ctrl+Z reverts" messages all read
  their labels from it, so a rebind never leaves a stale hint. Select mode's spin keys
  follow Previous/Next brush.
- **Matching:** a binding fires when its key is pressed with at least its modifiers,
  and the binding with the most modifiers wins. Shift+D still means "Subdivision down"
  while D is Draw, and holding Shift for smooth still lets plain brush keys through,
  as before.
- **Fixed on purpose:** dialog answers (Y/N, Esc, the merge dialog's M S D - [ ]) and
  the Shift/Ctrl hold and double-tap gestures; the window lists them greyed out. Esc,
  `` ` `` and the debug keys (F9 F10 F12, PgUp/PgDn) are refused as bindings.
- **Saved** as `key.<id>=<key>:<mods>`, and only for bindings that differ from the
  default, so a later default change still reaches untouched keys. **Reset settings
  to defaults** restores the factory keys too.
- **Web:** the page keeps the browser off bound Ctrl/Alt combos and F-keys, and off
  every key while the window is listening, so Ctrl+D can be captured instead of
  bookmarking the page.

## 2026-10-06 — v0.3.1 — New app icon + taskbar icon on Wayland

*Confirmed by the user on the desktop (KDE Wayland), native build + AppImage, after a
re-login.*

- **New icon.** The skull is replaced by the user's new artwork (a 512 px master, scaled to
  256 px for `assets/chisel-icon.png`, then lightened slightly with levels).
  `include/icon_data.h` is regenerated from it with `xxd -i`, so the window icon baked
  into the binary matches the AppImage/menu icon.
- **Wayland taskbar/titlebar icon.** KWin was showing its generic "W" icon for Chisel
  windows. Wayland ignores `glfwSetWindowIcon`; the compositor looks the icon up by
  matching the window's **app_id** to a `.desktop` file name, and GLFW never set one. The
  native build now sets `GLFW_WAYLAND_APP_ID` to `chisel`, which matches the
  `chisel.desktop` that the AppImage's `AppRun` installs. X11 still uses the embedded
  icon as before.

## 2026-10-04 — v0.3.1 — UI skins confirmed on Linux and web

The three new skins (modern, DOS, 2000s) were built and screenshot-checked on Windows
(see the 10-03 entries below). The user has since run all of them on the native Linux
build and in the web build: they work on both, with nothing to fix. The only change still
to come is moving some of the new skins' buttons around.

## 2026-10-03 — v0.3.0 — 2000s skin (docked shelves, gloss, orange)

*Built and screenshot-checked on Windows (Intel Arc), GL; native WebGPU built and run.*

**Menu → Appearance → 2000s** is the handoff's board E: an homage to the docked-shelf 3D
apps of the early 2000s, with no copied layout or branding. Unlike DOS, it has its own
layout (`draw_y2k_ui` in `ui_skin.cpp`):
- **Top shelf:** a title strip (CHISEL, version, file name + `*`, a drag hint), then the
  mode switcher in an inset well, four Size/Strength/Hardness/Spacing sliders you can
  click or drag right there, and an Autosmooth checkbox. The sliders write through to
  the per-brush settings the same way the hold-key drag does.
- **Left shelf:** a big orange current-tool tile, the brushes in a two-column grid of
  glossy two-tone tiles, the alpha (opens the shared alpha picker), and the tool's
  options (Clay melt, Paint colour/density, Insert shapes, Select hints).
- **Right shelf:** labelled command tiles (Undo, Redo, Divide, Lower, Merge, Mirror X,
  Paint, Save, Save +, Open, Export, Keys, Menu). They shrink to fit short windows; the
  menu opens out of the shelf.
- **Bottom bar:** Tris, Verts, Level N of M, Mirror (amber when on), Normals, fps.
- **Other details:** an inset bevel around the viewport, pale-yellow tooltips, and a
  brushed-gray ImGui style.
- **Type:** Verdana where the OS has it (it isn't redistributable, so it's loaded from the
  system, not embedded), else DejaVu Sans, else Plex. The web build gets Plex.

The 3D view still renders full-window behind the shelves; it isn't shrunk to the space
between them.

## 2026-10-03 — v0.3.0 — DOS skin (CGA + bitmap font)

*Built and screenshot-checked on Windows (Intel Arc), GL and native WebGPU.*

**Menu → Appearance → DOS** is the handoff's board D as a third skin. It uses the same
layout and code as the modern skin, with a CGA theme swapped in:
- **Type:** Chisel's own 8×8 font (`assets/fonts/ChiselBitmap.ttf`, built from
  `text_overlay.cpp`'s `font_data[]`) at 16 px. Corner keys and the triangle count use
  8 px. Bold is drawn twice, 2 px apart, like the HUD. Plex Mono is merged underneath for
  glyphs outside ASCII 32–122.
- **Icons:** the 16×16 one-bit set from the pack, drawn 2× as pixel runs
  (`draw_pixel_icon`). Inflate is redrawn as a dome, matching the vector set.
- **Panels:** black with a 2 px light-gray frame and a hard 8 px shadow. No blur, no
  springs, square corners.
- **Colours:** light cyan for the active tool, light magenta for Mirror, yellow for
  names, light green for numbers, light red `*` while unsaved. Tooltips are blue boxes
  with a white frame and a yellow name.
- **ImGui widgets** (the menu, dialogs, the file browser) get a matching CGA style.

The skin setting is now `ui_skin` (0 modern, 1 classic, 2 DOS). A stored `ui_classic=1`
from the earlier build still loads as Classic.

When the brush readout and the status line can't share the bottom row (a narrow window,
or DOS's wide cells), the status line now steps up above the readout's row in either
skin.

## 2026-10-03 — v0.3.0 — Modern UI skin (glass panels, icon rail)

*Built and screenshot-checked on Windows (Intel Arc) for both the GL and native WebGPU
builds. Cherry-picked onto main on Linux: all three targets build, the web build's blur
shaders pass Chromium's Tint with no WebGPU errors, and the user looked it over on Linux
GL ("looks pretty good"). Reduced motion follows the OS only on Windows and the web; on
Linux it's the in-app toggle.*

**New default skin**, from the 2026-10 UI review (board F, with board G's appearance
options). Everything sits on the screen edges and the middle stays empty:
- **Left rail:** modes 1–4, the brushes with their keys in the corner, Smooth and Mask,
  then the current alpha (click it for the alpha picker). Tooltips give name + key.
- **Top-left:** file name (+ "unsaved" until first save), Save, Save copy, Open, Export.
- **Top-right:** Undo/Redo, the subdivision stepper (level / highest, triangle count),
  SDF merge, Mirror X, paint visibility, shortcuts, menu.
- **Bottom-left:** brush readout (Size/Strength/Hardness/Spacing, key, value, bar); Insert
  shows the shape picker there, and Paint and Clay get a tool-options strip above it.
- **Bottom-right:** one status line — verts, mirror mode, autosmooth, fps.
- Type is IBM Plex Sans/Mono (OFL, `assets/fonts/`, embedded at build time by
  `cmake/embed_fonts.cmake`). Icons are the handoff's 24 px stroke set, drawn as vector
  paths (`ui_icons.cpp`), so there's no atlas texture and nothing backend-specific.
  Inflate was redrawn as a dome with an arrow, because the sun-with-rays clashed with the
  lighting slider's sun.

**Menu → Appearance:** *Panel material* from Clear glass (0) to Solid (100), default 45;
*Springy motion* (press squash, menu pop, bar easing; also off when the OS asks for
reduced motion); *Viewfinder corners*; and *Classic*, which brings back the old islands
and bitmap HUD unchanged. All persist in `settings.cfg`.

**Frosted glass** (`ui_backdrop.cpp`): before the ImGui pass, the frame is copied, shrunk
to quarter size with a 4×4 box filter and blurred with a two-pass Gaussian. Panels draw
their part of the result under the tint. GL blits the default framebuffer; WebGPU copies
the swapchain texture, which is now configured with CopySrc when the surface offers it
(if it doesn't, the panels are tinted only). At Solid nothing runs.

Not changed: the brush cursor (the handoff suggests a single-colour ring; today's tint
encodes hardness), and the Y/N confirm dialogs, which still use the bitmap font.


## 2026-10-03 — v0.3.0 — Windows round two merged: freezes, mouse corners, resize crash, Mask button

*Fixed on the Windows side (Arc B570, branch `chisel-windows`), cherry-picked onto main
on Linux; the three UI skins built there were left out on purpose. All three targets
build. User-tested GL on Linux ("ridiculously snappy"). Write-ups:
`windows-small-brush-results.md`, `windows-gl-freeze-results.md`,
`windows-webgpu-resize-results.md`.*

**Windows GL froze for ~240 ms after every orbit, view snap and pen-up.** The screen
read-back behind the cursor (depth, normal, triangle id) was a synchronous
`glReadPixels`, and on Intel's Windows driver that path runs at 177 MB/s. On Windows it's
now asynchronous through a pack buffer, as on WebGPU. Buffer read-backs copy out by
mapping instead of `glGetBufferSubData`, which reads at ~15 MB/s on that driver.

**Linux GL keeps the synchronous read, and that's deliberate.** First merged as-is, the
async read made Linux feel "cranky" right after pen-up: on Mesa the planes landed 60–80
ms late, and for those 5–6 frames the sculpt-vs-orbit press latch and the cursor normal
ran on stale data. Mesa's synchronous read is 14.5 ms and lands the same frame. Measured
with `tools/glbench --readback` on both OSes (Linux numbers: `linux-glbench-results.md`
in the working root).

**Fast mouse strokes came out as corners on Windows.** Windows hands GLFW one mouse
position per frame where X11/Wayland hand over every one, so the stroke path was
sparse. Native Windows now pulls the full history from `GetMouseMovePointsEx` (~6.6
positions a frame from a 500 Hz mouse). The itch build was never affected: browsers
already deliver the full rate.

**Native WebGPU crashed on un-maximize (any resize can hit it).** ImGui sized itself
after the event poll, the swapchain before it, so on a resize frame the scissor
overshot the surface and wgpu-native aborted. ImGui's display size is now clamped to the
configured surface. Windows also gets: start maximized, a one-time swapchain rebuild
on "suboptimal" (cures black triangles on Intel Vulkan), and `CHISEL_WGPU_BACKEND`.

**A crash's last words now reach the log.** The `~` console's capture pipe swallowed
whatever a dying frame printed; it now drains to the real stdout from terminate/abort
handlers.

**The Mask brush had no button.** The brush loop still counted 8 after Clay made it 9.

**`tools/glbench`**: the standalone GL micro-benchmark behind all of the above. On
Windows, per-dab parameter uploads cost 72 µs vs 11 µs with a persistent-mapped ring; on
Linux they're already 12 µs. That ring isn't built yet, and if it is, Windows-only.

## 2026-10-03 — v0.3.0 — GL 4.3 context; driver error reports on in every GL build

*User-confirmed on native GL (Linux, Mesa 26.2 on the Arc B570). A throwaway test made
deliberate GL errors through the same callback: each distinct message printed, and a
repeated one was muted after 3. The app itself prints no `[GL]` lines at startup in
either mode.*

**The GL window asks for a 4.3 core context instead of 3.3.** Every compute kernel is
`#version 430`, which a 3.3 context only ran through extensions, outside the spec. 4.3
makes compute, SSBOs and KHR_debug core. A driver without 4.3 gets the 3.3 window as
before, with a `[gl]` line, and the GPU brush paths gate off the usual way.

**The driver's own error reports are on in every native GL build, not just
`CHISEL_DEBUG` ones** (`chisel_debug.h`). Nobody tests Chisel on NVIDIA, and on a GPU
nobody tests, the driver saying "that's an error / that's undefined" is the next best
thing. The default level only reports errors, undefined behaviour, portability and
deprecation, asynchronously, so a healthy run prints nothing and costs nothing.
`CHISEL_GL_DEBUG=1` adds performance and other messages, makes output synchronous, and
asks for a debug context. Each distinct message prints at most 3 times. The cap is keyed
on the message text, not the id: Mesa reuses id 1 for unrelated errors, and the first
version's id cap hid a second, different error behind the first.

## 2026-10-02 — v0.2.25 — Chisel runs on Windows again (Intel Arc)

*Found and fixed on a Windows dual-boot of the dev desktop (Arc B570, Intel GL driver
32.0.101.9033). Merged into main on Linux 2026-10-03: all three targets build, every GL
kernel compiles under Mesa with no packing warnings, and the user hand-tested GL
sculpting on Linux. Full write-up: `windows-perf-handoff.md`.*

**v0.2.24 crashed at launch on every Windows machine.** `debug_console::init` called
`setvbuf(stdout, nullptr, _IOLBF, 0)`. glibc accepts a size of 0; the MS CRT treats it as
an invalid parameter and kills the process before the first log line. Now `_IONBF` on
`_WIN32`. The bug arrived with the `~` console, which is why v0.2.20 ran and v0.2.24
didn't.

**On the Windows GL build most compute kernels were dead.** Intel's Windows driver allows
16 SSBO bindings (the spec only promises 8), and our binding ids go up to ~50, so any
kernel that declared a high id failed to compile. Brushes, cascade and remesh fell back
to the CPU or did nothing. `gl_backend.cpp` now packs each kernel's SSBO bindings into
slots 0..n-1 at compile time and binds through that map. This happens on Linux too, so
the shaders stay the same. A kernel that declares an SSBO its layout doesn't list now
prints a `[gpu] warning`, so it gets noticed instead of reading a stale slot.

**Native WebGPU gets a Win32 surface** (`wgpu_window.cpp`, `main.cpp`). It was X11/Wayland
only.

**`CHISEL_PERF` frame-time recorder** (`bench.cpp`) plus `tools/perf.ps1` to run it on
Windows.

**Still open:** on Windows GL every pen-up, press and level switch freezes one frame for
~250 ms. That is the synchronous pick-plane `glReadPixels`, and Intel's Windows driver
does it at ~160 MB/s. WebGPU does the same read asynchronously and stays smooth.

## 2026-09-28 — v0.2.25 — Slider drags lock the pen cursor (with OTD Relative Pen Mode)

*Hand-tested by the user on the native GL build: "sweet af". The log shows 9 pen drags,
each one locked and released on request.*

**A pen slider drag now behaves like a mouse one: the cursor freezes, the drag has no
screen-edge limit, and on release the ring is where the drag began.** The tablet protocol
has no pointer lock and no warp (see the entry below), so this can't come from the
compositor. It comes from the OTD "Relative Pen Mode" plugin
(`~/Projects/otd-relative-pen`, commit 2abca73). On request the plugin stops moving the
pen's hidden position, so KWin's relative mode keeps the cursor still, and sends the
motion to the app over `$XDG_RUNTIME_DIR/otd-relative-pen.sock` (SOCK_SEQPACKET) instead.
The contract is in `~/Projects/CHISEL/otd-relative-pen-plugin.md`.

`tablet.cpp` is the client:
- **A drag starting with the pen over the window sends `lock`.** Both edges of a drag are
  detected per frame from GLFW's cursor mode, because a key starts and ends the drag and a
  pen held still sends no motion. Mouse drags never ask: the pen has to be in proximity.
- **One running sum drives the slider.** Wayland motion is added until `locked` arrives
  (a few ms), then the plugin's `motion dx dy`. It is replayed as GLFW's virtual position
  plus the sum, the same thing the mouse lock produces.
- **`denied` or an unsolicited `unlocked`** (pen lifted, 60 s cap, feature switched off
  in OTD) → the drag carries on from Wayland motion, as before.
- **The connection opens lazily at the first pen drag and stays open.** No socket means
  no plugin: the drag works as before and the cursor travels. A daemon restart just
  closes it, and closing is also how the plugin releases a lock, so nothing can stay
  frozen.

## 2026-09-28 — v0.2.25 — The pen works on native Wayland (tablet protocol)

*Hand-tested by the user on both native builds, GL and WebGPU (KDE Wayland, KWin 6.7.5,
One by Wacom through OpenTabletDriver's "Relative Pen Mode" plugin): the ring follows the
pen, pressure "feels right", toolbar and slider drags work. The slider-warning gate below
is built, not hand-tested.*

**Under a real pen device, native Chisel on Wayland got no pen input at all.** The user's
new OTD plugin keeps relative ("mouse") motion but presents a real virtual pen instead of a
virtual mouse, so other drawing apps and browsers get proper pressure. Native Chisel then saw nothing:
the "Tablet settings" toast fired (hidraw still read pressure) but the ring never moved and
the tip never clicked. Cause: GLFW binds no Wayland tablet protocol, and KWin 6.7 no longer
turns pen input into pointer input for clients that don't. That emulation now sits behind
the deprecated `KWIN_WAYLAND_EMULATE_TABLET` env var (`input.cpp`, `emulateTabletEvent`).
The old setup only worked because the pen used to *be* a mouse.

**`tablet.cpp` now binds `zwp_tablet_manager_v2` itself**, on GLFW's own `wl_display`:
- **Pen replayed through the window's GLFW callbacks.** Motion goes to the cursor-pos
  callback, the tip to the left button, barrel buttons to right/middle (OTD's Artist-mode
  mapping), and proximity to cursor-enter. Whatever callback is installed gets called, and
  ImGui chains in front of the app's, so the toolbar works with the pen too. Enter/leave
  matters: without it ImGui falls back to polling the idle mouse's position every frame.
- **Private event queue.** `glfwPollEvents` still reads the socket, and `Tablet::poll`,
  called right after it, dispatches our queue. The listeners never run inside GLFW's own
  dispatch, and pen events land at the same point in the frame as mouse events.
- **The tool's cursor follows GLFW's cursor mode.** It is hidden where Chisel draws its
  ring, and a theme arrow (`wl_cursor`) is shown over UI. A tablet tool has its own cursor
  and it is blank until the client sets one.
- **Slider drags:** the drag code measures deltas from GLFW's virtual position, so while
  the pointer is captured the pen is replayed as that position plus its own travel since
  the drag began. Otherwise the first event would jump by the gap between the two. A pen
  can't be pointer-locked or warped back on Wayland, so after a drag the ring lands where
  the pen is, not where the drag began. Other drawing apps and the browser behave the same.
- **Pressure priority:** once the pen has been over the window, the protocol's pressure
  (after OTD's curve and filters) wins over the raw hidraw value, and XInput2 stands down.
- **Build:** the protocol glue is pre-generated into `external/wayland-tablet/`, so
  neither the scanner nor wayland-protocols is needed at build time. It is optional in
  CMake (wayland-client + wayland-cursor via pkg-config) and needs GLFW 3.4+, so the CI
  image (GLFW 3.3, X11 only) compiles it out. The AppImage runs through XWayland, which
  already turns the pen into pointer events.

**The slider's "POINTER DID NOT RETURN" warning no longer fires for pen drags.** It
compared the mouse against the drag start, so a pen drag always "failed" it, blaming the
wrong thing. It now only runs when GLFW's virtual position moved during the drag, which
means the mouse did the dragging.

## 2026-09-27 — v0.2.25 — Pen pressure with OpenTabletDriver and on native Wayland

*Hand-tested by the user on the native GL build (KDE Wayland, One by Wacom CTL-672, OTD
relative mode): pressure works, and the profile switches Tablet ↔ Mouse correctly.*

**The desktop build got no pen pressure on Wayland.** Native pressure came only from
XInput2, which sees nothing from a native-Wayland GLFW window. The user also runs the
tablet through OpenTabletDriver in relative ("mouse") mode, because Plasma/libinput has no
equivalent of `xsetwacom`'s liftoff distance and the cursor jumped at the hover edge. OTD's
relative mode hands the desktop a plain virtual mouse, so no window system sees pressure.

**`tablet.cpp` now also reads a Wacom's own USB reports through hidraw.** Linux lets
several readers share a hidraw node, so Chisel reads the same reports OTD reads. The format
is Wacom's Intuos/Bamboo pen report (id 2, 10 bytes, pressure little-endian at bytes 6–7),
checked byte-for-byte on the user's tablet. Details:
- **Silent on a stock setup.** Without OTD's udev rules the nodes are root-only, so on a
  normal X11 or Wayland desktop nothing opens and the XInput2 path works as before. Only
  Wacom vendor nodes are opened, and only matching reports count.
- **hidraw wins once it has spoken.** After the first valid pen report, XInput2 still
  counts pen motion but stops writing pressure. Otherwise, with OTD in absolute mode,
  XWayland's stale valuator query during a stroke would overwrite live values.
- **Availability latches on the first pen report**, like the web build: an open node only
  proves a Wacom is plugged in, not that it speaks this format. Unplug closes the node, and
  a rescan every 2 s picks the tablet back up.
- **Pressure range starts at 2047** and widens to the next all-ones value if a pen ever
  exceeds it, because the range isn't in the descriptor (the pen report sits on a vendor
  usage page).
- The X11 setup was split out (`init_xinput`), so a missing display or missing libXi no
  longer disables the tablet code as a whole.

Windows (WinTab) and the web build (PointerEvent) are untouched. All three targets build.

## 2026-09-26 — v0.2.25 — Space is real fullscreen on the desktop build

*Hand-tested by the user on KDE Wayland.*

**Space now covers the whole screen, taskbar included.** Since the first release it only
dropped the titlebar (`GLFW_DECORATED`), so the desktop panel stayed on top. The native
build now calls `glfwSetWindowMonitor` on the primary monitor at its video mode, and
restores the remembered windowed size on the second press. The position isn't queried on
Wayland, because it can't report one (GLFW errors if asked), so the compositor places the
restored window there. The web build is unchanged, since the browser owns fullscreen.

## 2026-09-25 — v0.2.24 — Subdividing after an iso remesh threw tris everywhere

*Hand-tested by the user on the native GL build: remesh, sculpt at the base, then up,
down and up again, with 0 folded fans on every check. User on the new iso remesher: "great,
mirror works well too".*

**Strokes made after an iso remesh were saved against the old mesh.** The remesh replaces
the active mesh, but its success path never called `refresh_active_gpu_residency()`, so the
GPU copy of the multires base still held the pre-remesh mesh. Base-level strokes are diffed
against that copy and later materialized from it. Nothing showed on screen, because the
display reads the working VBO. The next level change rebuilt the model from the mixed data.
On the user's run, 50 strokes after a remesh, one undo and a subd-up left 57,908 of
188,434 fans folded, and the mirror rebuild came out lopsided (128k verts on +x, 60k on
-x). The voxel merge path has always done this resync, with a comment explaining why; the
iso remesh now does the same.

## 2026-09-25 — v0.2.24 — Grab and Limb dead until the first draw stroke

*Hand-tested by the user on the native GL build: grab works as the first stroke of a
session.*

**Move and Limb did nothing until some other brush had been used in the session.** When
a grab starts, the GPU lists the vertices inside the brush sphere and the CPU reads that
list back. `take_count_list_read` bounded the GPU counter by `smooth_dirty_capacity`, but
that is the size of a *different* buffer: the dirty-list arena, which stays at 0 until
`begin_dab` allocates it on the first Draw/Smooth/Clay/etc. dab. So every grab capture
read as empty, and the apply bailed. Probes showed the grab point was right, the GPU
positions matched the CPU mesh, and the CPU counted 129 vertices inside the sphere while
the read-back said 0.
- The fix drops that bound. The existing `words - 1` clamp already bounds the list by the
  buffer that was actually read.
- It came in on 2026-09-17 (`4a28ed8`), so **v0.2.21–v0.2.23 have it, web included**.
- A level switch right after launch made it look switch-related. It wasn't.

## 2026-09-24 — v0.2.24 — SDF remesh/merge keeps detail

*Reviewed by the user from offline renders (original / old / new, plus wireframe close-ups)
of three sculpts: "results are pretty tight", "great work". Measured headless with the
new dev hooks below.*

**The SDF merge now snaps its result back onto the source meshes.** Same bug as the iso
remesher, one step earlier. The merge rebuilt the surface from the voxel grid, blurred the
field against lattice pimples, and relaxed onto that field. Nothing ever looked at the
original again, so anything finer than about a voxel was gone. At the 256 cap that is
~0.4% of a full figure's height: eyelids, wrinkles, panel lines. The iso fix couldn't
recover it either, because the chained adaptive remesh only keeps the merge's
already-softened surface.
- `snap_mesh_to_soup` (`remesh.cpp`) runs after the relax. It raycasts along the vertex
  normal onto the source soup, at most one voxel away, in 2 passes, with the same fan
  check as `project_to_ref`.
- **Join guard:** a hit is only taken if the signed field is outside half a voxel out
  along the normal and inside half a voxel in. That rejects each input's buried half
  where meshes overlap (inside on both sides) and a subtract cutter's sheet in open air
  (outside on both sides). On a two-sphere union checked against the exact shape, no
  vertex ended up buried.
- **Mirror (MC):** the +x half is snapped before the reflect, with the seam column
  pinned and every other vert kept 0.02 voxel off the plane. **Surface-Nets mirror is
  skipped:** its symmetry comes from the field, and the soup needn't be symmetric.
- `RefSurface` now borrows the soup's arrays instead of copying them, and derives tri
  normals on demand, because the soup can be millions of tris in a 32-bit WASM heap.
  The iso remesher's output is byte-identical to before this refactor (same drift, tri
  count and leftover flips on the same run).
- Both paths print `[sdf] DRIFT from source`: tri centre to the nearest same-facing
  source surface, sampled, as a % of a voxel.

| Sculpt | Grid | Drift mean, old → new | p95, old → new |
|---|---|---|---|
| Garfield (328k) | 128 | 5.7% → 1.9% | 19.3% → 7.0% |
| Garfield (328k) | 256 | 3.5% → 1.1% | 12.5% → 4.1% |
| Garfield (328k) | 256, mirror | 3.5% → 1.1% | 12.5% → 4.2% |
| Goggins | 128 | 4.0% → 1.2% | 15.5% → 4.7% |
| Chameleon (481k) | 128 | 5.9% → 2.2% | 19.8% → 9.3% |

Against the exact shape of the two-sphere union: 3.3% → 0.4% away from the join and
5.3% → 0.5% at it. The snap adds 0.05–0.4 s to a 1–7 s merge. Watertightness is
identical both ways in every run. Garfield at 256 non-mirror has 8 non-manifold edges
with the snap OFF as well, so they predate this.

The snap brings no pimples back on wide flat areas. On Goggins' skull dome, vertex
out-of-plane offset (% of edge) is median 1.35% / p95 2.48% old versus 1.35% / 2.50% new.
Detail below the grid's size, like the chameleon's carved snout emblem, comes back as a
lumpy approximation of the shape: the triangles are too big to draw it cleanly. A higher
grid is still the answer there.

The switch is the same Settings box, "Remesh keeps detail", which now covers both
remeshers. Its tooltip says so.

**Subtract is untested:** it needs two entities, so it can't run headless. The join
guard covers it by construction.

Dev hooks: `CHISEL_AUTO_MERGE=1` (one SDF remesh after load), `CHISEL_MERGE_RES=64..256`,
`CHISEL_MERGE_MIRROR=0/1`, `CHISEL_MERGE_DUMP=out.obj` (result) and
`CHISEL_MERGE_SRC_DUMP=src.obj` (pre-merge mesh). The merge result line (tris, R, time,
watertight) is now printed to the console as well as toasted.

## 2026-09-24 — v0.2.24 — Remesh keeps detail; remesh detail slider

*Browser-tested on itch (`0.2.23-keepdetail2`, #2011177). The user took one sculpt from
5M to 75k tris both ways and compared screenshots side by side: "looks dope af". With the
fix, brow creases, lip lines and nose stay clean; without it, the whole surface goes
crusty. They also noticed the new path is "less pimply" on smooth areas. Measured
headless on a 328k-tri sculpt via the new dev hooks.*

**The isotropic remesher now keeps new points on the original surface.** It never did.
Split and collapse midpoints landed on the straight line between two points (inside
any convex form, by about L²/8R), the tangential smooth drifted off the surface, and ten
iterations compounded it. Small forms and carved creases got rounded off on every
remesh. Botsch-Kobbelt's missing step is now in `remesh.cpp`:
- `RefSurface`: a frozen copy of the tris the remesh can reach (selection + 4 rings) in
  a hashed grid (cell = target edge).
- `project_to_ref` runs after every smooth. It raycasts **along the vertex normal only**,
  capped at half an edge. A facing test stops snaps across thin parts, and a fan check
  refuses any move that would flip or flatten an incident tri. A full closest-point
  snap was tried first and was much worse: verts on both walls of a crease piled onto
  the crease line (50× the needles, 704 open edges).
- Flips now refuse to turn a face by more than 15°, so a valence flip can no longer cut
  across a ridge. Vertex projection can't undo that kind of damage.
- A `DRIFT` console line after every remesh reports surface distance from the original,
  sampled at tri centres, as a % of the target edge.

Whole-mesh adaptive remesh, 328k → 418k tris: drift mean **2.01% → 1.07%**, p95
**7.69% → 3.87%**, leftover flipped tris 10 → 0, time 14.6 s → 16.8 s. Settings →
"Remesh keeps detail" switches it off for A/B (session-only, default on).

**Remesh detail slider** (Settings, saved, ×0.25-×4): the remesh targets a
triangle-count multiple of the current mesh. Target edge = mean × 0.87 / √x. The 0.87 is
measured: without it the result came out at 0.75× the promised count. Measured ×0.5 →
0.49×, ×1.5 → 1.51×. Any value other than ×1 selects the whole mesh, since the
stretched-only selection would turn coarsening into a no-op. Going finer rides the
existing GPU-limit guard.

**Fixed: remesh could punch holes far from the mirror plane.** The mirror step's
post-split filter dropped every zero-*area* tri on the mesh, not just those the seam
split made. That left 8 open edges at x=±0.58 on a ×1.5 remesh, on the old path as well
as the new. It now only drops area-degenerate tris that touch the seam.

Dev hooks: `CHISEL_AUTO_REMESH=1` (plain remesh on load), `CHISEL_REMESH_DETAIL=x`,
`CHISEL_REMESH_KEEP_DETAIL=0`.

## 2026-09-24 — v0.2.24 — Dabs follow every pointer sample; the Catmull-Rom spline is gone

*Browser-tested on itch (`0.2.23-pathtest`, #2010856) on an Intel APU. User: "it works so
well now that i could barely test the difference before, but now it's just impossible to
tell if any such issues remain". Native GL/wgpu build, but they have not been hand-run.
Measured in the browser at L9: **2.8-5.8 pointer samples per frame, max 6-16**. The old
loop threw most of those away.*

**Fast strokes at low frame rates no longer turn circles into polygons.** The dab loop
read the pointer once per frame. Every position reported in between was overwritten, so
at 15-20 fps a fast circle had 6-8 points per lap. A Catmull-Rom spline through those
per-frame points stood in for the missing ones, but it can only round corners, not
recover the path. Now:
- `InputState::path_x/y` keeps every position reported since the last frame (fixed 512
  slots, no allocation, cleared in `end_frame`).
- Natively the GLFW cursor callback feeds it. On the web the shell also feeds each
  pointermove's `getCoalescedEvents()` through `chisel_path_sample`, since browsers merge
  moves to one event per frame.
- Dabs are placed at equal arc-length steps along that polyline, and the distance left
  past the last dab carries into the next frame. The budget branch still ends its last
  dab exactly on the cursor.
- The spline and its cursor history are removed.

Nothing is delayed: every frame still lays all its dabs that frame, only in the right
places. This is not Blender's catch-up lag.

**Edge wrap mid-stroke** now restarts the path at the wrapped position. Before, the next
frame measured from the pre-wrap spot and could lay a line of dabs across the screen.

**Diagnostic:** one `[path] N stroke frames, X pointer samples/frame (max Y)` line per
stroke. A value near 1 would mean the device or browser reports once per frame and
faceting could return. Remove the line once the numbers are known.

## 2026-09-24 — v0.2.24 — Geometry strokes keep their touched list on the GPU

*Browser-tested on itch (test build `0.2.23-gputest`, #2010810) on an Intel APU at L9
(~5M tris): strokes, undo/redo, undo across a level change, mirror, and Move. No alarm
lines. User: it "feels pretty good… well-er". A second browser pass also covered undo
through eight big strokes (older entries spilled out of the ring, ids and all),
save/reopen, remesh right after sculpting, two objects with switching and per-object
undo, autosmooth, mask/paint, and Limb. User: "it all works amazing". The native GL/wgpu builds compile and pass
the shader check, but they have **not** been hand-run, so there are no before/after
timings yet. Measure with `CHISEL_GPU_TOUCHED=0` (the old path) against the default.*

**No geometry id crosses to the CPU during a stroke or at pen-up.** Every geometry dab
used to read its dirty-list region back so the CPU could keep the stroke's touched set
for undo. One big L10 stroke moved up to ~980 MB that way. The set's consumers at pen-up
are all GPU kernels, so it is now built on the GPU:
- `touched_fold.{wgsl,comp}` folds each dab's region into a per-stroke list, deduped by a
  per-vertex stamp, the same trick as `normals_expand`. Pair-map mirror twins are
  claimed too.
- Geometry regions are whole-mesh, since nothing reads them back, so they cannot
  overflow. They are handed back to the arena right after the fold.
- Pen-up reads **two words**, the list's overflow flag and count, to size the undo ring
  span. Autosmooth, the multires diff, and the ring capture all read the list GPU-side.
- Move/limb fold their captured set once per stroke.

**Undo entries carry their ids in the ring.** A span is now 7 floats per vertex: the
(old,new) block as before, then the ids as raw bits (`ring_has_ids`). `UndoEntry::verts`
stays empty until something spills the entry. The in-place GPU undo copies the ids out of
the ring GPU-side, applies them, expands normals from them, and marks them stale, all on
the GPU. Any other undo arm spills the entry first. It used to spill only across levels,
so a same-level entry that missed the GPU arm would have applied placeholder zeros.

**The CPU-stale set lives on the GPU too.** The same fold keeps `MultiresGPU`'s stale
list. `materialize_cpu()` reads it, which is the only point these ids come down, and a
level switch, save, remesh or object switch is already waiting there.

**Memory.** Ring-resident entries no longer allocate 24 B/vert of placeholder old/new
arrays, which matters most in the 32-bit browser heap. Pen-down on this path no longer
fills four whole-mesh snapshot arrays, about 136 MB of writes at L10.

**Degrade paths.** A region overflow or a dab with no region produces a whole-mesh entry
(`[touched]`, loud). A stroke larger than the whole ring runs the diff in 1M-vert chunks
into a scratch buffer and builds a CPU entry (blocking, loud). Mask, paint and density
strokes, `!compute.supported`, and `CHISEL_GPU_TOUCHED=0` keep the per-dab reads.

**Seen, not fixed:** in the browser the 256 MB ring holds about three big L9 strokes. Each
new stroke evicts the oldest with a blocking ~70 MB spill at pen-up. That predates this
change, but it is now the largest pen-up transfer left.

## 2026-09-23 — v0.2.23 — Level switches after sculpting: 20 s → 1 s in the browser; arena sized to the real queue

*Browser-tested in Chromium 153 with a no-cache server; the build is confirmed by
`materialize … in 3 runs`. There were no WGSL/Tint errors, no `[arena]` lines, and no folded
fans. GL and wgpu build, but neither has been hand-run with these two changes.*

**Materialize reads in a few big chunks.** Before a level switch, save or undo across
levels, `materialize_cpu()` pulls the GPU-resident edits back. It made one blocking read
per coalesced run (the 256-vert gap bridge), and a blocking read is a full GPU round trip.
In the browser that's a suspended frame, about 16 ms each, so a sculpted L9 took **19.4 s
for 526K verts in 1,174 runs**, and the L9→L8 switch took 20 s. On GL it was 1.5 s for
2,860 runs. Runs are now merged into chunks of up to 1M verts, whatever the gaps between
them. This is safe for the same reason the 256-vert bridge is: at the active level, the
GPU copy is the truth for every vertex. The chunk cap keeps the de-interleave scratch at
12 MB, since the web heap is 32-bit.

| browser, sculpted L9 | before | after |
|---|---|---|
| materialize | 19.4 s (1,174 runs) | **0.25 s** (3 runs) |
| L9 → L8 switch | 20.1 s | **1.0 s** |
| L8 → L9 switch | 4.6 s | **1.1 s** |

**The arena is sized from the deepest read queue actually seen.** The ring was sized for
4 dabs in flight, but in the browser dozens wait on their reads at once. On the first
browser run at L9, every dab after the fourth found no room and fell back to a whole-mesh
snapshot. `begin_dab` now tracks the peak queue depth, which persists across strokes. It
sizes the ring as that many `need`-sized regions, never fewer than 4, still grown only
between reads and capped by the device.

**Testing note:** two earlier browser runs today silently ran a **cached older
`chisel.wasm`**. `python -m http.server` sends no cache headers, so Chromium reused the
file heuristically. Serve the web build with `Cache-Control: no-store` when testing, and
confirm the build from a log line that only the new code prints.

## 2026-09-23 — v0.2.23 — GL readbacks are asynchronous; the materialize list is deduped

*GL build, hand-tested at L10: big and small strokes, undo right after quick strokes,
undo across levels, save/reopen, and shading. User verdict: "performance is unreal… undo
is *instant*". The spike bug didn't return. All three targets build. The cold-start seed
(third item) landed after that test session, so it has **not** been hand-run yet.*

**GL buffer reads no longer stall the pipeline.** On GL, `read_buffer_async` used to be a
`glGetBufferSubData` at kick time. That drains the GPU and then copies, and it ran once per
brush dab, because every dab reads its dirty list back. Now it works like this:
- The kick copies the range into a pooled `GL_STREAM_READ` staging buffer on the GPU
  timeline and drops a fence behind it.
- `ticket_ready` polls that fence without waiting.
- `ticket_take` reads a buffer the GPU has already finished with.

The app side was already written for asynchronous tickets, because the web build needs
them. The only change is timing: on GL, dab lists now land a frame or so late, as they
always have on WebGPU. Texture reads (the pen-down plane cache) stay synchronous, since
they run once per stroke. At L10, `take` now runs 0.05–2 ms per dab on the main thread.

**The materialize list no longer collects duplicates.** `MultiresGPU::mark_cpu_dirty`
appended every stroke's touched list, so repeated strokes over one area piled up. A
10.5M-vert mesh reached **23.7M** entries, and materialize sorted all of them. A per-vertex
flag now keeps each vertex once, and the flags are cleared in O(dirty) time. Large flushes
now print a line: `[mgpu] materialize: N verts in R runs, X ms`. It had never been timed;
the first run shows 5.6M verts in 1.5 s and 0.45M in 0.24 s.

**Cold-start dab estimate.** With no count history (a fresh session), `begin_dab` sized
the first region as the whole mesh. Once reads started landing a frame late, those
whole-mesh regions filled the ring, and every dab behind them fell back to a whole-mesh
snapshot: 23–90 fallbacks on a session's first L10 stroke. The first estimate is now
geometric: π r² over the per-vertex area (√3/2 · edge²), doubled for surface that folds
back inside the sphere. Edge length is sampled from 256 triangles spread over the index
buffer, not taken from the mirror's cached mean edge, which can belong to another level.
The guess never enters the window; the first real count replaces it.

## 2026-09-23 — v0.2.23 — Pen-up no longer reads the whole normal buffer back

*GL build, hand-tested at L10: shading looked right after undo/redo, level switches and a
save/reopen. Every `[frames] CHECK` read 0 folded. All three targets build.*

The first `[penup]` runs showed a flat **~205 ms freeze at every L10 pen-up**, up to 580 ms
(~50 ms at L9, the 4× vertex ratio). Pen-up read the **whole** normal buffer back from the
GPU, which is 120 MB at L10, to update the normals of the snap-list verts. On GL,
`read_buffer_async` is a blocking read, so all of it landed inside the frame.

On the usual path, where the stroke's undo lives in the GPU ring, the CPU positions are
left stale on purpose, and `materialize_cpu()` recomputes the 1-ring normals from the
positions it pulls. So those read-back normals were always overwritten without being used.
The read now happens only when positions come down at pen-up too, which is the
ring-overflow/degrade path.

The earlier guess from the same probe was wrong: the pen-up readbacks looked cheap at
2–10 ms only because GL does the real copy at the kick, so the take/scatter timer saw
nothing but a memcpy.

| L10 | before | after |
|---|---|---|
| pen-up → committed | 205–580 ms | **1–32 ms** |
| read back per stroke | 120 MB | **0 MB** |

The web build's reads were already asynchronous, but it still moved the 120 MB into the
WASM heap every stroke. That's gone too.

## 2026-09-23 — v0.2.23 — L10 big-brush dabs no longer overflow the dirty arena; pen-up timer

*All three targets build (GL, wgpu native, web). **Committed before a hand test**, on the
user's call — the test recipe is below. No shader changed, so there is no new Tint risk.*

Every big-brush dab at L10 overflowed its dirty-list region and forced a whole-mesh undo
snapshot (all 10.5M verts), which is the likely source of the L10 undo exhaustion. The
cause was arithmetic, not bad luck:

- Past ~8M verts the arena's floor (one region must hold a whole-mesh dab) is also its
  ceiling, so the ring was **one mesh wide**. A big dab asked for a full-size region, took
  the whole ring, and the next dab in flight got nothing.
- The fallback was a fixed `est / 4` retry, which is 2.6M ids, against a real demand of
  3.4–4.2M. So every fallback region was too small by construction.

**Fix** (`begin_dab`, `ensure_smooth_dirty_buffer`, new `dirty_arena_max_free_cap`):
- Each dab now has two sizes: the comfortable `est` (4× the largest recent dab) and the
  minimum it will accept, `need` (1.5× the largest recent dab).
- The arena grows to hold `kDabsInFlight` (4) `need`-sized regions. It grows only while
  no region is live, and never past the device's storage-binding limit (128 MB on the
  WebGPU baseline). The cost at L10 is roughly 100–170 MB of VRAM, up from 42 MB.
- One region can't take more than a quarter of the ring when `need` would fit in less.
- When `est` doesn't fit, the dab takes the largest free gap that still holds `need`
  rather than a fixed quarter.
- An empty ring restarts at word 0, so a full-size region no longer depends on the head
  happening to sit at the front.

**Two smaller sizing bugs fixed along the way:**
- The brush-size rescale read `anchor_world_radius` before this dab's `set_anchor`, so a
  stroke's first dab was sized with the *previous* stroke's radius. That's where a
  6,800-id region came from. It now uses the provisional radius `set_anchor` starts from,
  the brush's pixel size at the orbit target's scale.
- A vertex-count change (level switch, remesh) used to drop the count window, so the first
  dab after every level switch reserved the whole ring. The window is now **scaled by the
  vertex-count ratio**. This closes the open "seed the arena window across level switches"
  item.

**Pen-up probe:** `[penup]` lines behind `CHISEL_DIRTY_HIST=1`, which `chisel-debug.sh`
sets. The stage timers stopped at the last dab, and the pen-up whole-buffer reads were only
an estimate (~126 MB of normals at L10). Each stroke now reports:
- wall time from pen-up to commit, and how many frames it spanned
- main-thread milliseconds
- MB read back against touched verts
- per-section times: drain, kick, pos, mask, color, density, undo commit, normals

**Test recipe:** launch via `chisel-debug.sh`, go to L10, and do 5–6 big-brush strokes and
a couple of undos. Drop to L9, climb back to L10, and stroke once more. Expect no
`[arena] dab overflowed`. A single `[arena] no room` on the very first stroke after launch
is expected, since there's no history yet. Anything repeating is a bug.

## 2026-09-23 — v0.2.22 — Linux CI builds again: the platform log line needs GLFW 3.4

v0.2.21's Linux job failed to compile: the 2026-09-22 `[win] GLFW platform:` line calls
`glfwGetPlatform()`, which only exists from GLFW 3.4, and the CI image (Ubuntu 20.04)
ships 3.3. The desktop has 3.4 and Windows vendors its own, so nothing local caught it.
The line is now compiled only against GLFW 3.4+. The other `glfwGetPlatform` calls sit in
WebGPU-only code, which CI does not build. v0.2.21 carries the Windows zip only; v0.2.22
is the same code plus this guard.

## 2026-09-23 — v0.2.21 — Undo spikes after level changes: the flush ran after the restore

*GL build, hand-tested on the user's own repro: could not reproduce. Both backends build.
Treat it as probably fixed, not proven — this bug has had three convincing explanations
that turned out wrong.*

The repro: sculpt high, drop a few levels, sculpt, drop again, then undo back up. Spikes
appeared on the ascent, exactly where the strokes at the lower level had been.

The 2026-09-22 frame tripwire finally caught it on that exact sequence: 0 folded on the way
down and while sculpting at L8, then **39,014 folded fans** the instant Ctrl+Z undid the
L9→L8 descend, after all three L8 strokes had already been undone.

The order of two steps was wrong:

1. A GPU stroke undo (`undo.cpp` Case 1) writes the working VBO and `disp_ssbo` and only
   marks the CPU copy stale.
2. Undoing the descend restores the pre-projection snapshot into CPU `disp[k_start]`.
3. **Then** `cascade_active` ran its "materialize before reading CPU storage" flush, which
   copied `disp_ssbo` (still holding the *post*-projection layer) over the layer step 2 had
   just restored, at every vertex the strokes touched.

That left the lower layer disagreeing with the detail stored above it, under the stroke
footprint only. The next ascent re-applied that detail in the wrong frames, producing
spikes. It also explains the open clue in `undo-spikes-handoff.md`, that the damage sat
exactly in the projection's `k_start` layer and survived a full undo.

**Fix:** `UndoStack::apply` materializes *before* applying a PROJECTION or LEVEL entry, in
both directions. When the hazard is live it now says so:
`[undo] LEVEL undo: flushing N GPU-resident verts before the restore`. The verification
run printed it seven times (122 to 6.3M verts), and every `[frames] CHECK` on the way back
up read 0 folded.

## 2026-09-23 — v0.2.21 — Normals expansion moved onto the GPU

*Both native backends build; GL hand-tested at L10 ("feels pretty snappy"). WebGPU native
compiles with zero device errors but has not been sculpted on. No emsdk on this machine,
so it is NOT Tint-gated and must not go to itch until it is.*

After a dab moves vertices, their normals, and those of the one-ring around them, have to be
recomputed. That expansion ran on the CPU. Every dab's dirty list was read back, the
one-ring walked, the result sorted and deduplicated, then uploaded straight back for
`compute_normals`. The list and the adjacency both already lived on the GPU, and the result's
only consumer was the GPU. The 2026-09-22 stage timers put that round trip at **37–60% of a
big-brush L10 stroke** (expand 17–29% + normals 20–31%).

New kernel `normals_expand` (WGSL + GLSL twins) is the GPU twin of
`Mesh::expand_dirty_to_affected`:

- Each geometry dab expands its own arena region at the end of `kick_dab_readback`, after
  the mirror sink. Move and limb expand their captured affected list every dab.
- Corners are claimed with `atomicExchange` on a per-vertex **frame stamp**. The first
  claim in a frame appends the vertex to `norm_list`, and later claims are no-ops, so the
  dedupe the CPU needed a sort for is free. The stamp advances once per frame, so the mark
  buffer is never cleared.
- Pair-map mirror twins are expanded too, since `mirror_project` moves them without listing
  them.
- `post_frame` runs `compute_normals` once over `norm_list` through an indirect dispatch.
  The shader gained `list_mode 1` for a `{count, ids[]}` list whose length exists only on
  the GPU. The count comes from `dirty_args`, the same pattern as the mirror sink.

Result on the L10 run: the `normals` stage reads **0.01 ms/call**, down from a 176 ms
average and 422 ms worst per big-brush pass, and `expand` no longer runs. Side effect:
normals now land in the **same frame** as the dab. The CPU path ran them 1–2 frames late,
when the readback arrived.

**Not measured:** stroke wall time against the old path. The timers only show that the CPU
work is gone. `CHISEL_GPU_NORMALS=0` restores the CPU path for that A/B without a rebuild.

The per-dab dirty readback still runs, because the undo snapshot needs the id list. It was
the 1% stage.

## 2026-09-22 — v0.2.21 — Undo budgets raised, and eviction stopped being silent

*Both native backends build. The raise did NOT fix the bug it was aimed at — see below.*

A level-descend snapshot carries `disp` AND `frames` for every layer the projection
rewrites: ~165 MB on an L9 model, ~670 MB from L10. An arena overflow turns a stroke into
a whole-mesh snapshot, which at L10 is a 294 MB undo entry and a 252 MB ring span. Those
numbers overrun a 1 GB history in a single enthusiastic session.

`evict_to_budget()` drops the OLDEST entries to stay under the cap, and had been doing so
without a word since it was written. Undoing "everything" then lands on the oldest state
still in memory rather than the model you started from, which is indistinguishable from
corruption. It now prints what it dropped.

Budgets: **4 GB** CPU history (was 1 GB), **1 GB** GPU ring (was 256 MB). The ring grows
lazily toward its cap, so the ceiling costs nothing until it is needed. Both are guarded
for Emscripten, where `size_t` is 32-bit and a 4 GB literal wraps to ZERO — the web build
keeps the old caps.

**Result: the budget was innocent.** A follow-up L10 session reproduced the spikes with
**zero** eviction lines, using roughly 2.6 GB of the 4 GB. Worth keeping (the headroom is
real and the tripwire now answers the question in one line), but it is not the cause.

## 2026-09-22 — v0.2.21 — A tripwire for the one thing no check could see: the tangent frames

*Both backends build clean. Detection only — no behaviour change. Not yet fired in anger.*

The user ran the full truth-check suite over a session that visibly trashed a model, and
every instrument came back green: the projection exact to 4.8e-07 across ten checks, the
GPU cascade identical to the CPU one across fifty-four, the CPU fast and slow replays
bit-identical, and the undo/dab id tripwire silent. That last one also settles an item that
had been open since 2026-09-17, when the undo-vs-readback race was fixed on reasoning alone
and its entry said *"not yet confirmed by hand"* — rapid undo presses are exactly how that
window was hit, and it held.

So every path that *rebuilds* the surface from stored data is now demonstrably correct on
the very run where the surface came out wrong. The rebuild is faithfully reproducing
something that was already broken in storage.

`cascade-check` cannot see that, structurally: both replays read the **same** `frames[]`
buffer, so identical garbage in gives identical positions out and the comparison prints OK.
Fifty-four green checks on a trashed session is the proof that the frames are a blind spot,
not an alibi.

Displacements are not stored in world space. Each level keeps a per-vertex tangent frame
built on the pre-displacement vertex normal, the stroke delta is stored as coordinates in
that frame, and a later cascade re-applies it in the frame rebuilt from whatever the surface
is *then*. Where the surface has folded — converging clay strokes at different heights shear
a ridge sideways, which is the user's own reproduction condition — the incident face normals
cancel and that vertex normal is meaningless. Two ways it goes wrong, and the tripwire
reports them apart because their causes differ:

- **FOLD** — the fan's face normals disagree. `|sum of unit face normals| / count` is 1 when
  every face agrees and 0 when the fan folds back through itself; a crease sits near 0.8, and
  below 0.5 the normal is noise. A full-length garbage frame re-applies the stored
  displacement in an arbitrary direction — the spike.
- **COLLAPSE** — a stored frame that is no longer a basis. `compute_frames` zero-guards the
  normal at 1e-8 and then takes `b = n x t`, so a zero normal silently yields `b = 0` as
  well: two of three axes vanish and the detail they carried is multiplied by nothing.

Armed with `CHISEL_FRAME_CHECK=1` (desktop launcher: *"Run with the frame tripwire"*), and it
runs at the end of `cascade_to_level`, so every path lands there — load, level switch, and
undo-driven rebuild alike. That matters because the user could not reproduce the fault on
demand: this does not need the fault to happen live, only to be **present in the file**.
Costs one adjacency walk, which is why it is gated.

The projection and cascade checks stay, but they have now answered their question. This is
the one still open.

## 2026-09-22 — v0.2.21 — The slider pointer returns: the cursor mode had two owners

*Fixed and confirmed by protocol trace: four drags, four exact returns.*

The real cause was ours, not Wayland's. `src/main.cpp` ran this **every frame**:

    glfwSetInputMode(window, GLFW_CURSOR, show_os_cursor ? GLFW_CURSOR_NORMAL : GLFW_CURSOR_HIDDEN);

Never `DISABLED`. So the moment a slider drag captured the pointer, the same frame's
cursor-visibility logic put the mode straight back and KWin tore the lock down. The
`WAYLAND_DEBUG` trace showed it precisely:

    -> zwp_pointer_constraints_v1#10.lock_pointer(... #50 ..., lifetime 2)
    -> zwp_locked_pointer_v1#50.destroy()        <- 53 microseconds later
    (zwp_locked_pointer_v1#50.locked() never arrives)

Two owners of one piece of state, and the per-frame one won sixty times a second. Every
symptom followed from that: the lock never held, so the pointer really did travel, so
`glfwSetCursorPos` had no lock to act on and was refused. The capture reported
`GLFW_CURSOR_DISABLED` at the API level the whole time, which is why reading GLFW's own
state could not find this — only the protocol traffic could.

Gating that line on `slider_mode == NONE` gives the drag ownership of the cursor while it
runs. The trace after:

    -> lock_pointer(... #50 ...)
       zwp_locked_pointer_v1#50.locked()         <- 12 ms later, held
    ...drag...
    -> zwp_locked_pointer_v1#50.destroy()        <- ~400 ms later, on release
    [slider] end: asked (963.3, 471.1), GLFW now reports (963.3, 471.1)

**No warp is needed at all.** A locked pointer does not move, so on release it is already
where the drag began — which is what `495a513`'s capture was really for, even though the
reasoning that produced it was about making `glfwSetCursorPos` legal.

### What was wrong in the earlier diagnosis

`glfwSetCursorPos` under Wayland is genuinely restricted, and GLFW 3.5.1's header remark
about `GLFW_CURSOR_DISABLED` is documented-but-unimplemented upstream (PRs #2496 and #2772
are still open). But that was a red herring for this bug: with the lock actually held, the
call is not needed and does not error. Two real constraints stacked, and the outer one hid
an ordinary self-inflicted bug underneath.

`wp_pointer_warp_v1` — which KWin advertises here on Plasma 6.7.5 — turned out to be
unnecessary. It stays documented in the handoff as the route for any future case that
really does need to move a pointer that is not locked.

### Instrumentation kept

- **`[glfw] error ...`** — GLFW errors were previously discarded. Several GLFW calls fail
  by emitting an error and doing nothing; this is how `FEATURE_UNAVAILABLE` was caught.
- **`[win] GLFW platform: ...`** on every native build, so Wayland and XWayland can be told
  apart in the build actually used for sculpting.
- **`[slider] POINTER DID NOT RETURN`** — the per-drag trace is now silent unless the
  pointer fails to come home, i.e. a permanent tripwire for exactly this regression, with
  the cause named in the message.
- The `~` console stands aside when `WAYLAND_DEBUG` is set, so the protocol firehose goes
  to the terminal rather than a 400-line ring.

`~/Projects/CHISEL/wayland-probe.sh` reproduces the whole diagnosis in one drag and keeps
the full raw trace.

## 2026-09-22 — v0.2.21 — GLFW errors are no longer silent, and the GL build says which platform it got

*The Wayland cursor fix below did not work, and neither of the two things needed to say why
was observable.*

**GLFW errors went nowhere.** That matters more than it sounds: a number of GLFW calls fail
by emitting an error and doing nothing, rather than returning a status — `glfwSetCursorPos`
under Wayland is precisely one of them. A silent no-op is indistinguishable from a working
call until the symptom surfaces somewhere else entirely. There is now an error callback
printing `[glfw] error <code>: <desc>`.

**The GL build never said which platform GLFW picked.** `glfwGetPlatform()` was only
consulted on the wgpu surface path, so the build actually used for sculpting gave no way to
tell native Wayland from XWayland — and that distinction decides whether the cursor
diagnosis applies at all. Now printed as `[win] GLFW platform: ...` on every native build.

Also a temporary `[slider]` trace, one line at each end of a slider drag, reporting the
cursor mode after capture and whether the position took. It exists to separate three
outcomes that look identical from the outside: the capture never engaging, the capture
engaging but the warp still being refused, and GLFW's idea of the cursor diverging from the
compositor's. Remove it once that is settled.

## 2026-09-22 — v0.2.21 — Slider drags capture the pointer, so it comes back on Wayland

*User report: "when i scale the brushes the pointer doesn't return to the corrected
position, is that a wayland thing?" It is.*

Releasing a slider key (S/W/A/O) warped the cursor back to where the drag began with
`glfwSetCursorPos`. GLFW 3.5's own header rules that out here:

> **Wayland:** This function will only work when the cursor mode is
> `GLFW_CURSOR_DISABLED`, otherwise it will emit `GLFW_FEATURE_UNAVAILABLE`.

The cursor was in normal mode, so on Wayland the call was refused. X11 has no such rule,
which is why this survived unnoticed.

The refusal was only half of it. The four lines *under* the warp ran regardless, assigning
`mouse_x/mouse_y/prev_*` back to the drag origin — so the real pointer stayed where the
drag ended while Chisel believed it was back at the start, and the brush ring and the
cursor disagreed until the next mouse move re-synced them. The visible symptom was that
mismatch, not just a cursor that failed to move.

Slider drags now capture the pointer for their duration (`GLFW_CURSOR_DISABLED`), and the
position is set **while still captured** — the one mode Wayland accepts it in, where it
records a cursor-position hint on the locked pointer; releasing the capture is what
actually moves the pointer there. That is the same thing the web build has always done
with `requestPointerLock`, so the two paths now agree in shape.

Worth having on every platform, not just Wayland: a captured pointer is not bounded by the
screen edge, so a long drag no longer runs out of desk.

Details that matter:

- **Raw mouse motion is deliberately not enabled.** It bypasses the OS pointer
  acceleration curve and would change the feel of every slider — a silent retune of four
  controls nobody asked to have retuned.
- **The delta baseline is seeded after capturing, from `glfwGetCursorPos`.** Disabling the
  cursor switches GLFW to an unbounded virtual position that need not start at the window
  coordinate; seeding from `mouse_x` would turn the first motion event into a jump of
  whatever the two spaces differ by — a lurch on the first pixel of every drag.
- **A window-focus callback ends the drag if focus leaves.** The capture hides and locks
  the pointer, and a key release never arrives if you alt-tab mid-drag, so without this the
  cursor would stay trapped in a window you had already left. It abandons rather than warps
  — teleporting the pointer into an unfocused window is not a courtesy.
- ImGui's GLFW backend already skips its own cursor-shape updates while
  `GLFW_CURSOR_DISABLED`, so it does not fight the capture.

The four press sites were identical but for two values and had to grow the same two lines
each, so they collapsed into `begin_slider_drag`; release and focus-loss share
`end_slider_drag`.

## 2026-09-22 — v0.2.21 — The projection is exact; the cascade that draws the screen was never checked

*User ran the new check against the break: "brush a bunch then drop a few levels, krapow."*

**Eight projections, every one exact** — max reconstruction error 8.4e-07 across drops as
deep as L9 -> L5, which is float rounding on O(1) coordinates. No `[arena]`, no `[cull]`, no
`TRIPWIRE`, no `CRASH-GUARD`. `project_down_to_level` keeps its contract, and the suspicion
that the inverse-Loop projection loses the surface is **closed**.

That result is only as wide as what it compares, and here is the gap it exposed. The check
calls `cascade_to_level(stack, check, L_max)` with **no `ComputeState`**, so it validates the
**CPU** replay. The display calls it *with* one and gets the **GPU** replay. The same log
shows the split plainly:

    [cascade] L9 fast 639.8 ms      <- CPU, and the level the check validates
    [cascade] L7 gpu 12.5 ms        <- GPU, and the level the user dropped to

So every level the user dropped to was drawn by a path no check had ever looked at, while
the one level that *was* verified is the one they were not looking at. A comparator for
exactly this has existed since the multires work landed — `[cascade-check] L%d gpu vs fast`
— behind `CHISEL_DEBUG_MULTIRES`, the same build gate that shrinks the undo ring, and so
unusable on a live report for the same reason as before.

It is now runtime-gated with `CHISEL_CASCADE_CHECK=1`, in an ordinary build, covering both
comparators the file already had: GPU vs CPU-fast (allowed to differ by float rounding,
since the kernels repeat the accumulation order but FMA contraction rounds differently) and
CPU-fast vs CPU-slow (**must be bit-identical** — the fast path repeats its arithmetic in
the same order, so any difference at all is a bug). Both now say `DIVERGED` in words when
they fail, rather than leaving a number to be interpreted.

`chisel-debug.sh` counts `DIVERGED` and `MISMATCH` toward its exit notification, and the
`Chisel (debug)` right-click action turns on both truth checks together.

**Still open:** what breaks the model. This narrows it to the GPU cascade replay or to
something downstream of it, and gives the instrument that separates those two.

## 2026-09-22 — v0.2.21 — The projection's exactness contract is now checkable at runtime

*Added while chasing a user report: sculpt high, drop to a low level, smooth there, and
after a few subdivisions the detail "couldn't keep up with where the new vertices should
be." Nothing in the log explained it.*

`project_down_to_level` promises, in its own header comment, that after projecting from
L_max down to a target level, **a cascade back to L_max reproduces the pre-projection
surface exactly**. A check for that has existed since the multires work landed — and it was
behind `CHISEL_DEBUG_MULTIRES`, a separate build that *also* shrinks the undo ring to 4 MB.
So the one instrument that could confirm or refute a drift report could only be switched on
by changing the workflow the report came from. It had never been run against this.

It is now runtime-gated with `CHISEL_PROJECT_CHECK=1`, printing

    [project] CHECK reconstruction max error <d> (worst vert <v>)  ok | <-- LOSSY

after every projection, in an ordinary build. The truth mesh it compares against
(`mesh_at[passes]`) is something the projection already builds for its own arithmetic, so
the only added cost is one cascade to L_max — which is why it stays opt-in: at L9 that is
seconds. A vertex-count disagreement is reported separately, since two surfaces of different
sizes are not comparable at all and that is a louder failure than any distance.

The 1e-4 threshold on the LOSSY marker is a heuristic, not a spec: a few cascade steps of
float arithmetic on O(1) coordinates land near 1e-6, while a mean edge at L9 is ~5e-3.

`chisel-debug.sh` now counts `LOSSY`, `TRIPWIRE`, `CRASH-GUARD` and `INVARIANT` toward its
exit notification alongside `[arena]`/`[cull]` — the three correctness tripwires this arc
added were invisible to it, so a run could end "clean" with a tripwire in the log. A
`Chisel (debug)` right-click action runs with the check enabled.

### Correction: `[arena] dab overflowed` is not always benign

This log, the session-3 handoff and the launcher's own notification text all say that
alarm is "slow, never wrong". With **Exact mirror** on it is silently wrong. Every geometry
dab re-imposes symmetry by dispatching `mirror_project` over the GPU dirty list; on
overflow `dirty_args.wgsl` correctly clamps that dispatch to `cap` to avoid reading ids
that were never written, and points at the CPU's whole-mesh snapshot as the recovery — but
that snapshot is for **undo** and does nothing for symmetry. The vertices past `cap` are
moved and never mirrored, permanently, and each later subdivision multiplies the error.

Not fixed here and not reproduced on purpose; it was found by reading while chasing an
unrelated report, whose session had mirror set to World Space, where this path never runs.
Written up with a repro recipe and a fix shape in `owedstuff.md`.

## 2026-09-22 — v0.2.21 — Per-stage stroke timers, and what they refuted

*Measured at L10 (10,485,762 verts / 21M tris) on the Arc B570. Both backends build.*

`perf-L10-bottleneck-handoff.md` established that the GPU is **starved, not busy** — 87% of
its clock ceiling with work only 36% of the time — and named three CPU-side suspects
without evidence separating them. This adds the stopwatches, behind the existing
`CHISEL_DIRTY_HIST=1` flag, and the leading suspect turned out to be innocent.

Four stages, timed inside the functions rather than at the call sites, because
`snap_and_mirror_dirty` and `post_dab` are each reached from several places and timing one
site would have missed the rest:

| Stage | Share of stroke wall |
|---|---|
| `take` — the readback copy | **1%** |
| `snap` — undo snapshot + mirror twins | **1%** |
| `expand` — dirty → affected adjacency | **17–29%** |
| `normals` — sort/unique + dispatch | **20–31%** |

**The readback is not the bottleneck.** The prior handoff put it first: ~19 MB per dab, 60x
the rescue-era figure, "roughly 570 MB of avoidable PCIe traffic per stroke", with
tightening `kCapSlack` as the suggested lever. It costs **0.5 ms a dab, 1% of the stroke**.
Optimising it would have bought nothing measurable. The 800K-id snapshot walk is equally
innocent at 1%.

The cost is in the two normal-related stages. One big-brush stroke spent 675 ms in `expand`
and 703 ms in `normals` across six dabs — **176 ms average for a single normals pass, 422 ms
at worst**.

The report prints a stroke wall-clock and an explicit **unaccounted** line, which is what
makes it a detector rather than four numbers: at 39–88% unaccounted, these four stages are
demonstrably not the whole story, and the next probe belongs somewhere else. Wall clock
only — no GPU sync, nothing that perturbs what it measures.

### Two things the same run exposed

**`expand` appeared to run twice per dab — it does not, and the instrument was at
fault.** The 2:1 call ratio (50 calls/25 dabs, 84/42, 12/6) is real: `main.cpp` calls
`post_dab` after every geo dab, and the async readback path calls it again when the list
lands. But every `apply_*` clears `dirty_verts` on entry, so at the `main.cpp` call the
list is empty and `post_dab` returns immediately. The stopwatch sat *above* that guard,
counting an early return as a timed call and halving the reported per-call average. Move
and limb are the real users of that site — they fill `dirty_verts` synchronously from
their capture list, and for them it is the only call. **No duplicated work, nothing to
remove.** The timer now sits below the guard, where it can only count work, and records
the in/out id counts so the expansion's amplification factor is measured rather than
guessed.

**Every big-brush dab at L10 overflows its arena region, by arithmetic.** Six
`[arena] dab overflowed` events, five of them into a 2,621,440-id region — which is not an
estimate but `est / 4`, the last-ditch fallback in `begin_dab`. A worst-case region at L10
needs 40 MB and must be *contiguous*, so it only fits when the ring is empty and aligned;
with dabs pipelining it never is, both allocation attempts fail, and the quarter-size
fallback is what remains. A big-brush dab genuinely needs 3.4–4.2M ids — it touches 33–40%
of the whole mesh — so 2.6M can never satisfy it. This is the likely source of the undo
exhaustion first seen at L10: each overflow forces a snapshot over all 10.5M verts.

The first overflow is a separate bug: its 6,800-id region came from small-brush history.
The rescale meant to catch a brush-size change reads `anchor_world_radius`, but `begin_dab`
runs *before* this dab's anchor is set, so on a stroke's first dab it is still the previous
stroke's radius and no correction happens.

The arena one is not fixed here. It has an obvious-looking one-line candidate, and that is
precisely the shape of thing this arc has twice gotten wrong by reasoning instead of
measuring.

### The real shape of the expand cost: a GPU -> CPU -> GPU round trip

Chasing `expand` turned up no waste inside it, but the path it sits on is the thing worth
recording. The dirty list is produced **on the GPU**, read back, expanded to its one-ring
neighbourhood **on the CPU**, sorted and deduped **on the CPU**, and then written straight
back **to the GPU** by `dispatch_compute_normals`, which uploads the list into
`dirty_verts_ssbo` before dispatching. Together those two CPU stages are 37-60% of a
big-brush stroke at L10.

The CPU genuinely needs the dirty list — the undo snapshot is built from it — but that
stage costs 1%. The *expansion's* only consumer is the GPU, and the adjacency it walks
(`adjacency_offset_ssbo` / `adjacency_list_ssbo`) is already resident there. Block culling
already computes a dirty-block set on the GPU each frame, so a dilated version of that
selection could drive the normals dispatch with no CPU list, no expansion, no sort and no
upload. Not attempted, and not costed — the amplification counter added here is the first
number needed to size it.

## 2026-09-22 — v0.2.21 — A `~` console for the native builds

The web build has had a quake-style `~` console since 2026-07-03 — an overlay in
`packaging/web/shell.html` that wraps `console.log`, because on web that is where printf
output goes. Native had nothing, so reading a sculpting session meant tailing
`chisel-debug.log` in another window and matching timestamps by eye. The instruments this
project keeps adding are only useful if the person sculpting can see them.

`~` toggles it, PgUp/PgDn scroll, and it works during confirm dialogs — which is often
exactly when you want to read what just happened.

It **captures rather than hooks**: stdout and stderr are redirected into a pipe at startup
and drained once per frame, so every existing printf in the codebase appears without a
single call site changing. Drained bytes are written straight back out to the real stdout,
so `chisel-debug.log` receives everything exactly as before — verified against a file
redirect, not assumed. stdout is forced line-buffered, since a pipe is block-buffered by
default and whole strokes of output would otherwise sit unflushed.

Lines are coloured by tag: `[arena]`/`[cull]`/crash-guards red, `[stage]`/`[dirty]` cyan,
other bracketed tags yellow. The red set is exactly what `chisel-debug.sh` greps for when
it decides whether a run was clean.

The pipe is enlarged to 1 MB rather than given a non-blocking write end: a full pipe would
then drop output silently, and a debug console that lies by omission is worse than none.
The cost of capture is that output reaches the log when the frame drains it rather than the
instant it is printed, so a hard crash can lose up to one frame of text.

Compiled out on web, where `shell.html` already owns the key. Windows uses `PeekNamedPipe`
before reading, since anonymous pipes there have no non-blocking mode and a blocking read on
an empty pipe would freeze the frame.

## 2026-09-17 — v0.2.21 — The arena's size estimate could only learn from dabs that fit

*Found by the instruments, in a session the user summarised as "works pretty well".
Both backends build.*

A hammering session produced **48 consecutive `[arena] dab overflowed its region` events,
every one of them into the same 1024-id region** — the floor. Correctness was never at
risk; each of those strokes fell back to snapshotting the whole mesh for undo, which at
2.6M verts is slow and entirely avoidable.

The cause is a feedback trap. The sizing window is 4x the largest of the last 32 landed
counts, and it was updated **only in the non-overflow branch**. So once the estimate ran
short, every dab overflowed, no dab updated the window, and the estimate stayed at the
floor indefinitely. The information needed to escape was already in hand and being thrown
away: the region's counter deliberately runs past `cap` precisely so the CPU can see how
short it was, and `total` is the true count whether the dab fit or not.

Every dab now feeds the window. One line, and it closes a loop that could only ever be
escaped by a brush-size change or a level switch resetting the window by luck.

The window is still reset outright whenever the vertex count changes, so the first big dab
at a new subdiv level has no history to size from — that remains open, and a seed estimate
carried across the switch (scaled by the vertex-count ratio) is the obvious next step.

### Validated in the same session: the undo race fix holds

**96 undo presses across 16 level switches, 63 strokes, and not one `TRIPWIRE` line.** No
dab landed against a renumbered mesh. That is the first positive evidence for the undo
deferral rather than an absence of complaints, and it exists only because the detector was
added — the two earlier spike fixes shipped on reasoning alone and neither could be
confirmed or refuted at the time.

Dab sizes stayed healthy throughout (median 23K–35K ids at 2.6M verts), so dispatch culling
is not dropping vertices either.

## 2026-09-17 — v0.2.21 — A tripwire for ids that outlive the mesh they describe

*Both backends build, clean startup. Detection, plus a safe fallback.*

Two fixes for the spikes have now shipped on reasoning alone, and the user's report after
the second was *"broke again, don't even remember how."* That is the real problem: a race
cannot be debugged from memory, and neither existing alarm can see this one — nothing in
the arena or the selection is inconsistent, because every part is doing its job correctly
against a mesh that changed underneath it.

So the mesh change itself is now what gets watched. Each pending dab records the vertex
count it was ISSUED against. A dirty list is a list of indices, and indices only mean
anything relative to a numbering; an undo across a level switch renumbers everything, so
ids landing afterwards describe a mesh that no longer exists. On landing, a dab whose
stamp no longer matches the live vertex count is **dropped rather than applied**, the
stroke falls back to the exact-but-slow whole-mesh snapshot, and it prints.

That makes the failure self-reporting instead of dependent on someone remembering what
they pressed — and it turns the worst case from wrong geometry into a slow stroke.

It also doubles as the test for the previous commit: undo is deferred while readbacks are
pending precisely so this cannot happen, so **if this line ever prints, that deferral has
a hole in it** and the log will say so.

## 2026-09-17 — v0.2.21 — Undo no longer races the dab readbacks still in flight

*Both native backends build, 36 pipelines, zero device errors. The mechanism is
confirmed by reading the code; that it is THE cause of the reported spikes is not yet
confirmed by hand — that needs a test drive.*

The user's own guess, and it was the right one: *"could it happen due to too many undo
presses at the same time / race conditions?"*

A dab's dirty list lands **asynchronously** — `drain_dab_readbacks` consumes only the
tickets that are ready and breaks on the first that is not, so dabs stay pending across
frames. Undo, meanwhile, went straight through: no drain, no check. But an undo moves
every vertex, and an undo across a level switch **renumbers** them. Ids already in flight
are then applied to a mesh they no longer describe — arbitrary vertices displaced in
arbitrary directions, which is exactly the reported "verts pulled down and away, other
times in other directions."

`finalize` already refuses to commit while reads are outstanding (`if
(dab_readbacks_pending()) return false; // tick again next frame`). The stroke-commit path
was written carefully; undo simply never got the same treatment. Rapid undo presses are
the way to hit the window, which is why it showed up under exactly that.

Undo and redo now defer while readbacks are pending, rather than draining in place: on the
web the callbacks that land those reads come from the event loop, so blocking there would
deadlock the frame. The request stays set and fires a frame or two later once the stroke's
own drain has emptied the queue.

**This is pre-existing, not introduced by dispatch culling** — the undo path never had the
check. Culling plausibly widened the window rather than opening it, by making dabs cheap
enough that many more are in flight at once (queue depth was measured at 72 dabs at L9 on
fast strokes). That also fits the artifact the user parked in session 2 and was unsure was
pre-existing.

The instruments did NOT catch this: no `[arena]` or `[cull]` line fires, because nothing
in the arena or the selection is inconsistent — each part is doing its job correctly
against a mesh that changed underneath it.

## 2026-09-17 — v0.2.21 — Two desktop launchers, so a test session stops costing a setup

*Tooling only; no app change. The scripts live outside the repo, in the working root.*

Testing this arc has repeatedly cost more than it should: a run piped through `head -N`
silently truncated an entire validation session, and the in-app version banner is baked at
CMake *configure* time, so a current binary can report an old commit and send everyone
hunting a stale build that isn't stale.

Two launchers on the desktop now. **`Chisel`** is the plain GL build with no instruments.
**`Chisel (debug)`** runs it with `CHISEL_DIRTY_HIST=1` and `stdbuf -oL -eL` — the latter
is not optional, since these printfs are block-buffered when redirected and a run that is
killed rather than closed loses whatever is still in the buffer. It logs to
`~/Projects/CHISEL/chisel-debug.log`, keeps one previous run, and fires a desktop
notification on exit saying **clean** or **N alarms**, so a session that found nothing
costs no reading. Right-click offers culling OFF for an A/B, and the selection peek
(which syncs mid-stroke, so it lies about speed — diagnosis only).

The log header prints the real commit from `git`, which is the part the in-app banner
cannot be trusted for.

Session state, reasoning and the open threads are in
`~/Projects/CHISEL/perf-rebuild-session3-handoff.md`.

## 2026-09-17 — v0.2.21 — Fix: culling wrote to arbitrary vertices after a subdiv switch

*Reported from a live session: "changing subd and undoing at the same time f'd it up,
I got spikes everywhere." Two defects, both in the freshness of the block buffers.*

**The spikes.** `ensure_block_buffers` reallocates when the block count grows — which a
subdiv switch guarantees — and created the buffers with `nullptr`, leaving them
uninitialised. Word 0 of the block list is the atomic counter the selection appends
through, so an `atomicAdd` onto garbage returns a garbage slot, and `block_args` then
reads that garbage count and dispatches over uninitialised list entries. Each of those
resolves to `v = garbage_block * 64 + lane` — an arbitrary vertex anywhere in the mesh,
displaced by a dab that never touched it. Both buffers are now cleared on allocation.

**The staleness.** Boxes are supposed to be rebuilt once per frame, re-armed from
`post_frame` — but `post_frame` is reached from exactly one place, inside the sculpting
path, so it only runs on frames that actually dispatched dabs. An undo or a level switch
*between* strokes never re-armed it, leaving the next dab to select against boxes built
before the change. A stale box is too small, which is the silent-drop failure this design
went to the GPU to avoid in the first place. Re-arming now also happens at stroke start,
and on any vertex-count change.

**And it is now checked rather than argued**, like the dab-serial guard before it: the
boxes record which vertex count they were built for and whether they are fresh, and a
selection against boxes that fail either test refuses to enable block mode and falls back
to full-mesh dispatch, loudly. That is the third invariant in this line of work to be
written down as an assumption and then caught by reality — the pattern is clear enough by
now that it should be the default.

Also seen in the same session and NOT yet addressed: three `[arena] dab overflowed its
region` events across 12,859 dabs, one of them a 70,460-id dab landing in a 1,672-id
region. Correctness is unaffected — that path snapshots the whole mesh — but those
strokes pay for it. The window is rebuilt from scratch after a vertex-count change, so
the first big dab at a new subdiv level has no history to size from.

## 2026-09-17 — v0.2.21 — Culling the other nine brushes, and what that forced

*Both native backends build; all 36 pipelines compile with zero device errors under
naga. NOT hand-sculpted, no Tint gate. `CHISEL_BLOCK_CULL=0` still disables.*

The first pass culled only the draw kernels. Everything else — crease, pinch, smooth,
mirror-apply, mask, colour, density — still dispatched over the whole mesh. They do not
any more. Sixteen kernels now run one workgroup per touched 64-vertex block.

What made this more than repetition is the **accum buffer**. The block-scoped clear only
zeroes the blocks a dab selected, so any kernel that *reads* accum on a full-mesh
dispatch would read blocks that were never cleared and pick up the previous dab's
residue. That is a silent wrong-geometry bug, not a crash. The invariant is therefore
all-or-nothing, and it was checked rather than assumed: every kernel binding accum —
ten of them — is now block-dispatched. `stroke_smooth_apply` is the one that looks like
it belongs and does not; it walks the dirty list and never binds accum.

The same reasoning decided the mirror cases, which the prior handoff flagged as needing
verification before culling rather than assuming:

- `draw_mirror_apply` and `smooth_mirror_apply` read the accum of the vertex they are
  indexed by and *write* its twin. The write is a direct index, so the twin's block need
  not be dispatched — only read coverage matters, and that is the dab's own block.
- The twin's accum, though, must have been cleared this dab. For draw that is free:
  `brush.h` states mirror_pairs implies mirror_x, so the reflected lobe is always
  selected. **Smooth breaks that pattern** — its `use_b` is deliberately off under the
  topological mirror, so selection there covers the far lobe explicitly whenever either
  mirror mode is on. Selecting extra blocks is always safe; missing the twins' blocks
  is not.
- A 5% margin on the selection radius covers pair-matching tolerance, which places a
  twin near — not exactly on — the reflected position.

**One real bug caught by the wgpu run, invisible on GL.** Three pipeline layouts had a
binding added but their entry count left behind. GL bound them happily; wgpu refused with
`Error matching shader requirements against the pipeline` and aborted. Since eyeballing
had already missed it three times, every layout and bind-group count in `src/` is now
checked against its array by script instead — those three were the only ones wrong.

Still full-mesh and correctly so: move and limb (one-shot per-stroke capture, not per-dab),
remesh, cascade, multires, and `density_colormap`.

## 2026-09-17 — v0.2.21 — Only run threads where the dab actually is

*Builds on both native backends; all four new shaders compile with zero device errors
under naga. NOT hand-sculpted yet, and no browser/Tint gate. On by default —
`CHISEL_BLOCK_CULL=0` turns it off for an A/B without a rebuild.*

Every brush kernel dispatched over the whole mesh and let the threads that missed the
dab early-out. At 5M tris that is 2.6 million invocations to move the ~50,000 vertices
a dab actually touches. The arena fixed what came *back* from the GPU; this fixes what
was sent to it in the first place.

Vertices bucket into fixed runs of 64 with a world AABB each. `block_select` marks the
blocks a dab's spheres can reach, `block_args` turns that count into an indirect
dispatch triple, and the draw kernels run one workgroup per *listed* block, indexing
`v = block_list[1 + workgroup] * 64 + lane`.

**64 rather than 256, measured on this machine rather than inherited.** The earlier work
preferred 256 from wave64 occupancy on an RX 560. The probe shipped yesterday counted
both side by side on the Arc B570 at 2.6M verts: 64-vertex blocks put a dab in 4.4% of
the mesh at 45% lane occupancy, against 8.7% at 23% for 256. Fewer threads dispatched
*and* better filled — no trade-off to weigh. Block size must equal workgroup size, since
the lane index is the offset inside the block, so this moved both together across every
culled kernel and its CPU dispatch count.

Two things make the boxes trustworthy, and neither is optional:

**They are built on the GPU, from the positions the GPU holds.** The CPU's copy is
pen-down-stale by design, and a box built from stale positions is too *small* — the one
error that silently drops vertices out of a dab. Building them where the data already
lives removes that class outright.

**They are rebuilt every frame, and selection is sticky only within that frame.** Within
a frame the only vertices that have moved are ones an earlier dab displaced, and their
blocks are already listed — so the union stays conservative *and* stays tight. Letting
it persist for a whole stroke is what made an earlier attempt's culling decay toward the
whole mesh as the stroke went on.

The accum clear is folded in for the same reason it had to be: zeroing the whole 40 MB
accum buffer per dab was invisible while the kernels also ran full-mesh, and dominant
the moment they stopped. `accum_clear_blocks` zeroes only the blocks the dab is about to
write, which is sound because apply reads back exactly the blocks accum wrote.

Block mode is **per-dab state that only a path which ran a selection for THAT dab may
enable** — `draw_apply` is shared with crease and pinch, which have no selection of their
own. Rather than argue that invariant, it is checked: `set_dirty_region` bumps a dab
serial, a selection stamps the serial it was made for, and a block dispatch that finds
the two disagree falls back to the full mesh and says so. Both bugs this line of work
shipped previously were invariants that were argued instead of checked.

**Still full-mesh, by omission not by design:** `draw_mirror_apply`, crease, pinch, the
smooth path, mask, colour and density. `smooth_accum` has the bindings and the shader
branch but runs no selection yet. `draw_mirror_apply` writes mirror *twins*, whose blocks
are not necessarily selected under the topological mirror — that needs verifying before
it can be culled, not assuming.

## 2026-09-17 — v0.2.21 — Measuring what dispatch culling is worth, before building it

*Diagnostic only, behind `CHISEL_DIRTY_HIST=1`. Deleted once the numbers are in.*

Dispatch culling means only running threads for the vertex blocks a dab actually lights
up. Whether that is worth building depends on a number nobody has: how many blocks a real
dab spans. This counts it, from the dirty lists already landing on the CPU — no bounding
boxes, no staleness, nothing that can be wrong. If it reports a dab lighting 4% of blocks,
then 4% is the ceiling, and it cost forty lines to learn instead of a week.

It measures **64- and 256-vertex blocks side by side**, because block size must equal the
workgroup size — which makes it a coordinated change across every culled kernel, and so
worth being right about the first time. The prior work's preference for 64 was derived from
wave64 lane occupancy on an RX 560; this machine is an Intel Arc B570, which schedules
differently, so the figure has to be measured here rather than inherited. **Lane occupancy
is the deciding column:** a dab that lights a block but fills a tenth of it is paying for
nine tenths of nothing.

Counting uses generation-stamped arrays, so the probe allocates once per topology rather
than once per dab, and stays out of the way of what it is measuring.

## 2026-09-17 — v0.2.21 — A dispatch can be sized by a count only the GPU knows

*Builds on both native backends, `dirty_args` compiles under naga with zero device
errors. Not hand-sculpted; no browser/Tint gate yet.*

A dab's touched-vertex count exists only on the GPU while a stroke is running, and
reading it back mid-stroke is exactly the stall the arena just removed. So every kernel
that *consumes* the dirty list had to dispatch worst-case threads over the whole mesh and
let the overshoot early-out — at 5M tris that is ten million invocations to service a few
hundred real vertices.

`gpu::dispatch_indirect` on the seam takes its workgroup counts from GPU memory instead.
A one-thread `dirty_args` kernel turns the dab's own count into a `(ceil(n / 256), 1, 1)`
triple that the command processor reads directly. It clamps with `min(count, cap)` for the
same reason the CPU side does: an overflowed region's counter deliberately runs past its
cap and those ids were never written, so dispatching for them would walk uninitialised
memory.

The args buffer must carry a new `Usage::Indirect`. On WebGPU the write and the read are
free to sit in one pass; **on GL the command processor needs an explicit
`GL_COMMAND_BARRIER_BIT`** before it reads args a compute dispatch just wrote, which the
GL backend now issues inside `dispatch_indirect`. Both dispatches go in one batch.

`mirror_project` is the first consumer and the only one wired so far — it runs on every
geometry dab with symmetry on, so it is the honest first test of whether the indirect path
behaves. No behaviour change is intended: the same vertices are visited, just without
dispatching threads for the ones that are not there.

## 2026-09-17 — v0.2.21 — Each dab reads back only its own dirty list

*Builds clean on both native backends and the native wgpu run reports zero device
errors, but this has **not** been hand-sculpted yet, and the browser/Tint gate has not
been run. Changelog written while the reasoning was fresh, ahead of the test.*

Every dab read its dirty-vertex list back at the buffer's **full capacity** rather than
at the count the GPU had just written — about **10 MB per dab at 5M tris**, whether the
dab touched four hundred vertices or eight hundred thousand. Because dabs are placed by
distance along the cursor path, dab rate rises with how fast you stroke, so the waste
scaled with stroke speed: the faster the stroke, the more bus traffic per unit of actual
sculpting.

The dirty buffer becomes a **ring arena**. A dab reserves `[base, base + 1 + cap)` before
its kernels run, so its ids survive until its read lands and the read is sized to `cap`
instead of to the whole mesh. Regions retire in FIFO order as reads land. `cap` is four
times the largest of the last thirty-two landed counts; the window carries across strokes,
because recalibrating per stroke made every stroke reopen with full-size reads while the
window refilled. It rescales by **radius²** when the brush grows — a dab's footprint is an
area — and is dropped only when `vertex_count` changes, since a level switch or a remesh
renames every vertex.

**The sizing is a performance knob, not a safety mechanism, and that distinction is the
whole design.** Two previous attempts at this problem sized a window and let the size *be*
the safety: too small and ids were silently dropped, and a dropped id is a vertex that
never gets its pre-stroke snapshot and never reverts, so the surface tears after a few
undos. Here the kernels bounds-check their append but let the counter **deliberately run
past `cap`** — that overrun is the only evidence a region was too small, since the surplus
ids were never written anywhere — and the stroke then falls back to snapshotting every
vertex. Slow and loud, but exact. Once being wrong cannot corrupt anything, the estimate is
free to be generous.

The ring's accounting invariant, `tail + live == head`, is **checked in the allocator**
rather than reasoned about. This bookkeeping has been got wrong before, in a way worth
recording: releasing a bailed dab's region through the retire path freed from the *tail*,
which told the ring that the *oldest* region's words were free while a dab was still
reading them. Once the ring wrapped, two dabs shared one region, a dab's ids were not the
ids its own kernels wrote, and undo restored the wrong vertices — surfacing a mile from its
cause as corruption after deep undo across subdiv levels. Dabs that bail now roll the head
back instead, and the invariant refuses loudly rather than overlapping in silence.

**Word 0 of the arena is a permanent bit bucket.** A dab that cannot get a region still
runs its kernels, and they will atomically bump whatever word `base` names; aiming those at
word 0 with a cap of zero keeps them off a region another dab is still reading. Allocation
never blocks waiting for room — on the web the callbacks that retire regions are delivered
by the event loop, so spinning there would deadlock the frame. It lands whatever reads are
already ready, then settles for a smaller region, then takes the snapshot path.

Also lands the `CHISEL_DIRTY_HIST=1` probe, which measures what a dab actually touches
against what is read back. Diagnostic only, and marked for deletion once the numbers are in.

## 2026-09-17 — v0.2.21 — The native WebGPU build starts on Wayland

*Verified by launching both backends; not a hand-sculpted test.*

The native wgpu window only ever built an **X11** surface source. GLFW picks its
platform at runtime, so on a Wayland desktop `glfwGetX11Display()` hands back NULL,
and wgpu-native does not report that as an error — it panics inside its Vulkan
backend with *"Display pointer is not set"* and aborts the process before the first
frame. There is nothing to gate on after the fact, so the choice has to be made up
front: expose both native handle sets and select the surface source that matches
`glfwGetPlatform()`. Same fix in the app and in the standalone window probe, and the
surface line now names the platform it bound to.

This reached **no users**. The AppImage and Windows builds default to the GL backend,
which never touches a raw surface handle, and the web build lets the browser own the
surface. What it blocked was native wgpu development on any Wayland session — which
is most Linux desktops now, and is why it surfaced the moment the work moved off an
X11 machine.

## 2026-09-10 — v0.2.20 — The mirrored stroke gets its own cursor

*User-tested by hand.*

With symmetry on there was one cursor for two dabs: the ring told you where the pen
was and nothing at all told you where the second lobe would land. On a three-quarter
view that is genuinely hard to predict, and it is the same information the brush
already computes.

The mirror lobe now draws the **centre crosshair alone** — no ring, no footprint
disc — in the **inverse of the live brush tint**, so it never reads as the cursor you
are actually driving. The ring is deliberately not repeated: its radius and hardness
are already under the pen, and a second one competes for the same reading.

The position is a **world** fact, not a screen one. The pen is unprojected through
the cached depth plane, its X flipped, and the result projected back — exactly the
`anchor.x = -anchor.x` reflection every brush already does for its B lobe. Mirroring
the cursor pixel about the window centre would only have been right for a centred,
axis-on camera; this stays glued to where the dab lands at any orbit angle, and it is
correct under perspective too. Covers both symmetry modes, since `mirror_x` is the
master toggle and `mirror_topological` only picks the machinery underneath.

It also **fades to 30% once it wraps around the silhouette** onto the model's far
side. The test is a single lookup, because the depth plane the brush already samples
is sitting in CPU memory: if the reflected anchor is deeper than what that plane holds
at the pixel it lands on, something is in front of it. Fade rather than hide — the
lobe is still there and you still want to know where, just not to read it as being in
front. The tolerance is what needs care: on the near side the anchor lies on the very
surface the plane recorded, so the two depths are nominally equal and only the plane's
quantisation separates them. Six pixels' worth of world depth before it counts as
hidden keeps the near-side marker solid instead of strobing against its own surface.

No new shader: it reuses the existing crosshair pipeline and its fixed 8-vertex X, so
there was nothing to twin between WGSL and GLSL. The hardness colour ramp moved into
a shared `brush_cursor_rgb()` so the ring and the marker cannot drift apart. Drawn
on-model only, and only while symmetry is on. All three targets build clean.

## 2026-09-10 — v0.2.20 — Web: middle-drag and wheel stop scrolling the itch page

*User-tested by hand.*

Middle-drag is the camera pan, but a middle mousedown is also Firefox's autoscroll
gesture — and the itch.io page around the iframe scrolls now that it carries
screenshots, so a pan dragged the host page under the app. The wheel guard is the
same bug on the zoom gesture. `shell.html` now cancels the browser default for both,
capture-phase and ahead of GLFW's own listeners; `preventDefault` only stops the
browser default, so the app still receives both events. Left and right buttons are
untouched.

## 2026-09-09 — v0.2.20 — Three shipped defaults changed

*User-tested by hand.*

Defaults only — no behaviour, no new knobs, and every one of these was already a
toggle in the burger menu. They change what a **fresh install** comes up with; an
existing `settings.cfg` already carries all three keys and keeps whatever it has.

- **Individual brush sizes: now ON.** Each brush remembers its own size, the way
  strength and spacing already did. `seed_brush_sizes()` already ran in the
  constructor, so the slots start coherent rather than at zero.
- **Smooth shading: now OFF.** Stored inverted as `flat_shading`, which flips to
  `true`. Seeing the actual cage while you work beats a smoother surface that hides
  where the density is. Display only — nothing about the mesh or the brush moves.
- **FOV 45: already was the standard.** No change. `camera_fov` defaulted to 45,
  `Camera` seeds at 45, and ortho framing has always used 45, so the perspective
  toggle is a lens change and not a zoom in either direction.

Verified by launching the GL build against a throwaway `XDG_CONFIG_HOME` and reading
the `settings.cfg` it wrote: `per_brush_sizes=1`, `flat_shading=1`, `camera_fov=45`.
Both native targets build clean; the web tree is untouched and still holds the old
defaults until it is rebuilt for a release.

## 2026-09-08 — v0.2.20 — Docs: README opens with a screenshot

The README led with prose and carried no image at all, so the repo's front page never
showed the thing it describes. It now opens with a shot of a 480k-triangle sculpt in
progress (`assets/chisel-banner.png`, 1100px wide, displayed at 820) directly under the
title. Same frame, recut, also feeds the itch.io cover and the GitHub social preview —
both of which have to be uploaded by hand, as neither butler nor the GitHub API can set
them.

## 2026-09-06 — v0.2.19 — Topological mirror is refused on a mesh that cannot supply pairs

*User-tested by hand.*

### The guard could not fail

`Mesh::mirror_world_symmetric()` compared the **mean** pair residual against **1% of the
bounding radius**. But `build_mirror_spatial` refuses to commit a pair further apart than
`0.5 * mean_edge`, so the largest residual the test can ever observe is bounded by the
tolerance that feeds it. On any mesh whose mean edge is under ~2% of its radius — that is,
every real sculpt — the condition was arithmetically incapable of returning false. The
mean made it worse: hopeless verts are left MIRROR_UNPAIRED and skipped entirely, so a
mesh where most pairs are junk still averages down.

It now takes the **median** residual against **5% of the pairing's own `mean_edge`**, which
`build_mirror_spatial` hands back through a new out-param and the mesh stores. Using
literally the same number is the point: the threshold is guaranteed tighter than the
tolerance that produced the pairs. Verified across ten cases in
`~/CHISEL/mirror-guard-test.cpp` — icospheres L1-L5, a UV sphere, a mirror-symmetric
sculpt and 1e-6 drift all pass; a 0.5 degree spin fails at 4x the threshold, 5 degrees at
40x, a one-sided displacement at 8x. The dead bounding-sphere pass went with it.

### And failing it now does something

Before, a mesh that failed fell back silently and said so once, in a notification that
scrolled away — while the button went on claiming Topological was the active mode.

There is now **one check, run at the top of every frame, that enforces rather than
reports**: if the active mesh cannot supply pairs, `mirror_topological` is switched back
to World Space and a red **"Topological mirror not available"** flashes centred two thirds
down the screen. Reverting the setting is also what makes it self-limiting — the next
frame's early-out sees the mode already off, so it fires once per transition instead of
once per frame.

Running it per frame rather than off the button is what catches the routes nobody clicks:
loading a project with the preference persisted on, importing a model, or spinning a piece
off the plane in Select mode. It is gated on `mirror_x` too, so with symmetry off it stays
quiet and fires on the X keypress instead, when it means something.

`mirror_pairs_effective()` collapses to `mirror_x && mirror_topological`, and the old
`mirror_warn_armed` one-shot machinery is gone.

**Note:** `mirror_topological` is persisted, so a revert clears the preference for the next
session as well as this one. That is deliberate — the stored preference should not
resurrect a mode the last mesh could not honour — but it does mean one asymmetric model
turns the setting off for good until you switch it back.

## 2026-09-06 — v0.2.19 — The two mirrors are named Topological and World Space

*User-tested by hand.*

The mode the geometric-mirror work introduced on 09-04 was labelled from the inside out.
The HUD said `Mirror: X (exact)` and the burger button read *exact pairs* / *mirrored
brush* — three different names for two things, and "exact" describes the *consequence*
(the sides cannot drift) rather than the *mechanism*, which is what you need to know when
choosing. **World Space** and **Topological** say what each one actually consults: the
world x=0 plane, or the vertex pair map.

Renamed at all five user-facing sites — the HUD readout, the button, the notification the
button fires, the tooltip, and the "mesh isn't symmetric" fallback notice — plus the
manual. The stored key stays `mirror_topological`: it is also the settings.cfg key, so
renaming it would silently reset the preference for anyone who already has one saved.

The HUD no longer prints the axis. `Mirror: X` became `Mirror: World Space`, and since
`mirror_x` is the only axis there is, the letter was carrying no information.

## 2026-09-06 — v0.2.19 — The subdiv-level readout follows the level you are editing

*User-tested by hand.*

The toolbar printed `input.subdiv_level`, which is the **opening sphere's base-cage
subdivision** — Ctrl+D never touches it, it moves `multires->current_level`. So the
readout matched at startup and then sat frozen for the rest of the session while the
stack walked underneath it.

`draw_toolbar` now takes the live level as a parameter and `main.cpp` passes
`multires->current_level`, which is correct from the first frame because
`multires_stack_init_from_lock` seeds it from the icosphere level and the stack is locked
at Scene construction.

**`input.subdiv_level` was deliberately left alone.** Making it track the level is the
obvious-looking fix and it corrupts save files: it is written into the `.chisel` OPTS
chunk and drives both the icosphere rebuild on load and inserted primitives. A comment at
`main.cpp:668` had already admitted the bug was being papered over at one call site; that
comment now gives the real reason the UV-sphere path forces it to 0, which is that Scene()
hands it to the stack as `base_level`.

## 2026-09-06 — v0.2.19 — The console banner reports the real version

*Verified on both startup paths.*

`src/main.cpp` greeted you with a literal `Chisel v0.1` on both the WebGPU and the GL
path — a string frozen since before the version macro existed. `CHISEL_VERSION` was
already correct and already feeding the toolbar; only the two `printf`s never got the
memo. Misleading precisely when you are reading the console to confirm which build you
are looking at, which is most of what the console is for.

The fix exposed the thing worth knowing: the first rebuild still said **v0.2.17**, because
`CHISEL_VERSION` is baked at **configure** time from `git describe`, so a build tree
configured before a tag keeps reporting the old one until you re-run `cmake -B`. That is
why the itch recipe reconfigures `build-web` before packing, and there is now a comment at
the banner saying so.

## 2026-09-06 — v0.2.18 — Smooth shares Draw's brush size

*User-tested by hand, works as intended.*

With per-brush sizes on, holding Shift to smooth swapped in Smooth's own stored size — so
the cursor changed diameter under your hand mid-stroke, and any resize you made while
Shift was down vanished the moment you let go. Both are wrong for the same reason: Smooth
is not a brush you *pick*, it is a modifier on the brush you are already using. You smooth
what you just drew, at the scale you drew it.

`InputState::size_slot()` now names which `brush_size_of[]` slot is live. It is
`live_brush_slot()` except that Smooth folds onto Draw, and all three places that read or
write a stored size go through it — the per-frame mirror in `sync_live_settings()`, the
SIZE slider drag, and the `[` / `]` keys. Missing any one of the three reintroduces the
bug from a different direction: the drag wrote a slot the mirror never read back.

Strength, hardness and spacing stay genuinely per-brush. Only size is shared.

## 2026-09-04 — v0.2.17 — Alt + right-drag zooms too

*User-tested by hand, all four cases.*

Zoom-by-right-drag was hardcoded to Ctrl, so Alt+RMB did nothing and Ctrl was the only
option — awkward with a pen in hand. There was no bug behind it and nothing was eating
the event: xfwm4's `easy_click` (which defaults to `<Alt>` and would grab Alt+drag for
window moves) reads `None` here, and nothing in Chisel consumed Alt+RMB. The binding was
simply never written.

Alt now zooms as well as Ctrl. The change is not the one-word edit it looks like, because
**three** places decide what a right-drag means and all three have to agree: the zoom
itself, SELECT mode's scale latch, and the paint colour-swatch popup. The latter two only
stood down for Ctrl, so widening the zoom alone would have given Alt+RMB a right-drag that
zoomed *and* scaled, or zoomed *and* popped the picker. They now share one predicate,
`InputState::zoom_modifier_held()`, so a fourth RMB consumer can ask the question instead
of re-deriving it and getting it wrong.

`MANUAL.md`'s camera table now lists both drag-zoom bindings; it had never listed even the
Ctrl one.

## 2026-09-04 — v0.2.17 — The mirror is now the brush, not the pair map

*User-tested by hand the same day.*

### What was wrong

Smoothing one side of an SDF-merged model pimpled the other side. The measured cause, on
the user's saved `mirrorduckerry.chisel`:

- **The symmetry guard could never fire.** `build_mirror_spatial` refuses to commit a pair
  further apart than `0.5 * mean_edge`, so the largest residual `mirror_world_symmetric()`
  can ever observe is bounded by the pairing tolerance that feeds it — 0.91% of the
  bounding radius on this model, against a 1%-of-radius threshold. The test was
  arithmetically incapable of failing on any mesh whose mean edge is under ~2% of its
  radius, i.e. every real sculpt. It only ever caught a rigid Select-mode spin, which
  leaves a *stale* map that was never tolerance-clipped.
- **So the pair-map passes stayed armed on a mesh that was not symmetric.** A typical
  "twin" sat ~⅓ of an edge from the true reflection and 18% of vertices had no twin at
  all (18218 paired, 32 seam, 4078 unpaired). `smooth_mirror_apply` *teleports* each twin
  onto `-position[v]` after every Laplacian iteration, so the far side was yanked
  per-vertex-randomly while 3958 twinless verts stayed put among them. That is the
  pimpling. `mirror_project` compounded it on every dab.
- **The asymmetry came from merging with the mirror checkbox off.** `symmetrise_field_x`
  is gated on `j.mirror && j.use_nets`, so mirror-off symmetrises nothing; marching cubes
  bakes a fixed grid-space diagonal, giving mirror-exact vertices (an exactly equal
  11148/11148 split) on asymmetric triangulation, and `relax_to_field` + `flip_valence`
  then walk the two lobes apart.

### What changed

Mirroring is now **geometric by default**, the way ZBrush and Blender do it: the dab is
reflected in the world x=0 plane and applied a second time against whatever geometry is
actually there. It consults no topology, so there is nothing to pair, nothing to lose, and
nothing that can tear.

Most of the machinery was already in the tree and already doing this work —
`anchor_b` / `view_b` / `anchor_normal_b` gated by `use_b` in draw, inflate, clay, crease,
pinch, mask, paint and density; a two-component weight decomposition in move and limb. The
pair map was a layer bolted on top of a second dab that was already landing. This change
makes the reflected dab the whole mechanism and demotes the pair map to an opt-in.

- **Smooth got the world path it never had.** It was the one brush with no B lobe: it
  clipped the gate to the anchor's own side of x=0 and let `smooth_mirror_apply` teleport
  the twins. It now takes an `anchor_b` and smooths the far side *because that side is
  under the mirrored brush*, from that side's own 1-ring. Weights combine with `max`, not
  a sum — a vertex in the overlap at the seam must not be smoothed twice as hard as its
  neighbours, which would be a crease down the middle. (`smooth_accum.wgsl` +
  `smooth_accum.comp`, Params UBO 32 → 48 bytes.)
- **`DabContext::mirror_x` split in two.** `mirror_x` is now just "mirror is on" and
  drives the geometric lobes; the new `mirror_pairs` gates the four pair-map consumers —
  `draw_accum_symmetrize`, `mirror_project`, `smooth_mirror_apply`, and the undo-snap twin
  push in `snap_and_mirror_dirty`. In geometric mode the far side's vertices report
  themselves in the GPU dirty list, so undo and normals cover them without a twin lookup.
- **A live mode toggle in the burger menu**, top of the shared section, persisted and
  defaulting to the mirrored brush: `Mirror: mirrored brush` / `Mirror: exact pairs`. It
  is a button rather than a tickbox because the mode is genuinely live — `main.cpp`
  re-derives it per `DabContext`, so the very next dab uses the new one with no reload,
  no remesh and no map rebuild, which makes flipping it mid-sculpt to compare the point
  of it. Clicking also fires a viewport notification, since the open menu is usually
  covering the model. Exact mode restores the pair-map passes on top of the geometric dab
  and keeps the symmetry guard — which now costs only exactness when it fires, since the
  stroke still mirrors geometrically. The notification says so: *"Exact mirror off — mesh
  isn't symmetric. Still mirroring geometrically."* The HUD reads `Mirror: X (exact)`.

### What it buys, and what it costs

Symmetry now works on an imported mesh with no symmetric tessellation, on an
asymmetrically remeshed or merged one, and on a mesh whose pair map never resolved. The
cost is that the two sides can drift, slowly, because two mirrored dabs land on different
vertices — the trade every other sculpting app makes. Drift scales with how irregular the
tessellation is, and Chisel's isotropic remesher output is about as regular as it gets.
The pair map remains for anyone who wants the guarantee.

Not fixed here: `mirrorduckerry.chisel` itself is still an asymmetric mesh, and the false
comment at `src/sdf.cpp:1924` claiming the relax preserves symmetry still needs correcting.

## 2026-09-02 — v0.2.16 — Spin turns the normals too

*Hand-confirmed by the user on itch the same day: the shading stays put in the world while
the form turns under it, and mirrored strokes no longer crunch a turned mesh.*

### The shading was welded to the mesh

Spin rotated every position and left every **normal** pointing where it pointed before
the turn. `Renderer::update_mesh_verts` uploads `mesh.norm_*` verbatim, so a turned mesh
came out lit as though it were still in its old orientation — the shading looked stuck to
the geometry rather than to the light. A remesh cleaned it up, because remesh recomputes
normals from scratch.

`spin_apply_mesh()` now applies the same map to the normals, minus the pivot: they are
directions, so they turn but do not translate. Under the mirrored-lobe rule the map is
`M R M`, whose determinant is +1 — a plain rotation — so there is no winding flip and
nothing needs renormalising. Doing it in `spin_apply_mesh` means the live Q/E path, the
undo replay and the multires base cage all get it from one place.

Move and scale are untouched and stay that way: translation and uniform scale leave a
unit normal valid. Only a rotation invalidates one, which is why this only ever showed on
spin. Present since v0.2.14, found by test-driving v0.2.15.

### Also

The CPU-fallback mask path was passing `input.mirror_x` raw instead of the gated flag, so
it was the one mirror consumer v0.2.15's symmetry gate did not cover. Only reachable
without compute mask kernels, but it was a real hole.

---

## 2026-09-02 — v0.2.15 — Spin turns each piece where it sits, and keeps mirrors mirrored

Two things v0.2.14's Q/E spin got wrong, both found by test-driving it on a mirrored
model.

### Every piece now turns about its own centre

The spin used ONE pivot for the whole selection — the centroid of the selected bounding
centres. So selecting a head and a pair of ears and pressing E made the ears **orbit the
head** instead of turning where they sat. That is not what spin means. Each selected
entity now latches its own pivot on the gesture's first frame.

### A mirrored pair turns as a mirrored pair

Rotating a symmetrized pair about anything but the world X axis takes it off the mirror
plane — the left lobe ends up lower than the right, and it is no longer a mirror of
itself. So a mirrored pair now gets the **conjugated** turn: the +x lobe turns about its
own centre, and its twin gets the same map reflected — reflect in, turn, reflect back.
On screen the right lobe goes clockwise while the left goes anticlockwise, and the pair
comes out an exact mirror of itself again. It is the only rotation of a mirrored pair
that has that property.

The lobe a vertex belongs to is decided by the sign of its x, which is only sound because
the rule is refused unless each lobe's own bounding sphere clears the plane: a lobe
turning about its own centre stays inside that sphere, so no vertex can cross the plane
and be re-classified halfway through a turn. A piece whose geometry is **continuous**
across the plane cannot be lobe-turned at all — the two halves would shear apart at the
seam — so it turns as one piece and loses its symmetry, which the next section is about.

The live path and the undo replay now call the same `spin_apply_mesh()`, so an inverse
can no longer drift from the thing it inverts.

### Mirrored strokes can no longer tear a mesh that has been turned

Turn a symmetric mesh off the mirror plane and the next mirrored stroke did not paint in
the wrong place — it **tore the mesh**. Worth spelling out why, because "mirror" is four
passes and only two of them are dangerous:

- `mirror_project` runs before every geometry dab and **averages each pair onto exact
  world symmetry**, snapping seam vertices to x=0. On a turned mesh every seam vertex has
  x≠0 and gets yanked to the plane.
- `smooth_mirror_apply` writes the twin's position outright as the X-reflection of its
  partner. Same class: an absolute position derived from a plane the mesh is no longer on.
- The other two (`draw_accum_symmetrize`, `draw_mirror_apply`) add a *displacement*
  bounded by the dab. Wrong-looking, but they cannot tear anything.

Symmetry is now measured rather than assumed. `Mesh::mirror_world_symmetric()` takes the
mean residual over a sample of mirror pairs and compares it against 1% of the bounding
radius. Honest sculpting drift — which `mirror_project` exists to correct, every single
dab — sits orders of magnitude under that; even a 5° turn sits an order of magnitude
over, so the two never compete for the tolerance. It caches against the topology stamp,
and the object transforms invalidate it explicitly because a turn changes no topology and
would otherwise never trigger a re-measurement.

When the verdict is negative, **all four passes are dropped for that mesh** and the
toolbar says so once. You keep the freedom to turn a symmetric head to any angle; you
lose mirroring on it while it is there, and you get told rather than finding out from a
torn seam. Every mirror consumer in `brush.cpp` reads one effective flag on `DabContext`,
so there is a single place the decision is made.

Making mirroring *follow* a turned mesh — deriving the plane from the pair map instead of
assuming x=0 — is a real and much smaller job than it first looked, and it is written up
in `owedstuff.md`. It is not v0.2 scope.

---

## 2026-09-01 — v0.2.14 — Spin objects in Select mode, and undo object transforms

### Q / E spin the selection about the view axis

Select mode had move and scale. It now has rotation: **Q** turns the selection
anticlockwise, **E** clockwise, about the axis you are looking down. Face the model from
any angle and the turn always reads the way it looks on screen — there is no world axis
to think about.

Hold either key and it turns continuously at 90°/sec with no acceleration. The key is
**polled**, not driven off key events: events hand you the OS auto-repeat, which is a
delay followed by discrete jumps, and no rate you pick makes that feel like turning
something. Polling against a real frame delta is smooth at any frame rate, and it cannot
get stuck on a release that a modal dialog swallowed. The delta is clamped at 0.1 s so a
hitch — a cascade, a window drag — cannot bank up into one violent jump afterwards.

The pivot and the axis are both latched when the spin starts and held until the key comes
up. A bounding centre is invariant under a turn about itself in exact arithmetic only, so
recomputing it per frame lets the object wander as it spins; and re-reading the camera per
frame lets a mid-turn pan bend the axis underneath the rotation.

For a locked multires entity the base cage turns with the surface, and the tangent frames
are dropped. Frames are *directions* on the base surface and the displacement layers are
expressed in them — translation and uniform scale leave them valid, which is why move and
scale ignore them, but a rotation does not. Leave them and your detail comes back in the
old orientation one subdiv step later.

### Object transforms are undoable

Move, scale and spin now go on their own scene-level undo stack, reachable with **Ctrl+Z
from inside Select mode**.

**They store the transform, not the vertices.** A brush moves an arbitrary subset in an
arbitrary way, so its undo entry has to hold positions. An object transform is the same
map applied to every vertex, so it holds a handful of parameters: about 50 bytes per mesh
per gesture, against the 24 MB a position snapshot of a million-vertex mesh would need.
Undo is the exact parametric inverse — negate the delta, reciprocate the factor, negate
the angle. A two-second hold of E would have emitted dozens of the other kind.

Move is the one that could not have been a matrix even if the cost allowed it: the
mirror-lobe rule is piecewise in x (a lobe on the +x side moves right, its twin moves
left), and no single affine describes that. The record keeps the rule and the seam
threshold it was latched with, so the replay splits the lobes exactly where the drag did.

**One gesture is one step.** Press to release, not frame by frame. Holding E for two
seconds is a single Ctrl+Z.

**The two histories interleave rather than sit side by side**, and that is a correctness
fix, not a convenience. Sculpt undo entries store *absolute* positions. Before this,
sculpting, then moving the mesh in Select mode, then undoing the stroke would restore
those vertices into their pre-move frame and tear the mesh. Both stacks now stamp their
entries from one scene-wide clock, so Ctrl+Z takes whichever top is newer and you can
never undo *past* a transform to reach a stroke underneath it.

Undo still refuses a *stroke* outside Edit mode, unchanged. The one case it cannot order
is a transform that moved several meshes where a sibling has been sculpted since — Ctrl+Z
only ever pops the active entity's stack, so there is no scene-wide order to appeal to.
That is detected and refused with a message naming the mesh to clear first, rather than
silently stranding the stroke.

### Also

Move and scale updated only the **active** entity's multires base cage. A non-active
locked mesh came out with its surface moved over a base still at the old spot — invisible
until you selected it and switched level, at which point the cascade snapped it back to
where it started. Spin already handled every entity; move and scale now agree.

---

## 2026-09-01 — v0.2.13 — The remesh rescue snapshot, rebuilt after it crashed itch

v0.2.11 gave `/` and `J` a rescue copy so Ctrl+Z could take a remesh back. v0.2.12
raised its budget to 512 MB on every platform. **v0.2.12 crashed the itch build**, and
this is the rebuild. Reverted first (d3b871e) rather than patched, so the second attempt
started from a clean base instead of accreting fixes onto a design that did not hold.

**What went wrong.** The copy was a whole-scene deep copy — working surface, normals,
CSR adjacency, mirror maps, tangent frames, topo cache *and* the multires stack — at
roughly 270 bytes per vertex. It landed in a 32-bit WASM heap, next to the live scene
and up to 1 GB of undo history. `ALLOW_MEMORY_GROWTH` has no way to report failure, so
the growth it could not satisfy took the page down instead of refusing the operation.
The gate was measuring bytes against a budget that was never the real constraint.

**What it stores now: the multires stack, and nothing else.** Base cage, displacement
layers, and the paint / mask / density planes. Every other thing v1 copied is derived
from those — `Scene::load_entities` cascades the surface back out of the stack and
rebuilds normals, adjacency and mirror maps for every entity, which is the same path a
`.chisel` load has always taken. That is **~28 bytes per finest-level vertex instead of
~270**.

**The undo history is freed before anything is allocated.** It was the single largest
block in the process and it was sitting alongside the copy. The operation about to run
wipes it regardless, so spending it first costs nothing and takes up to 1 GB out of the
peak.

**The cap is 1M triangles, and past it the scene is baked down rather than refused.**
Same two steps as the burger menu's "delete highest subdiv" — inverse-Loop the top
layer's form into the one below, then drop the layer — applied to whichever entity is
heaviest, repeated until the scene fits. Then it snapshots, then it remeshes. Ctrl+Z
returns the stack, the paint, the mask, the selection and the mirror mode, with every
undo history empty.

Both prompts now say which of the three cases you are in, because Y is the consent to a
destructive bake and the cost has to be on screen before it is given:

    Ctrl+Z reverts this for 3 strokes                          (green, fits)
    Bakes down 2 subdiv levels first, then Ctrl+Z can revert   (yellow, over cap)
    Too big to stash a revert - SAVE FIRST (Ctrl+S)            (red, cannot fit)

All bold, replacing the grey "Wipes their multires." The bitmap font has no weight, so
`draw_text_bold` draws the string twice two pixels apart.

**Two consequences worth knowing.** A bake is *not* undone by the revert — the snapshot
is taken after baking, because the pre-bake state is precisely the thing that does not
fit, so those top levels are gone for good even if you undo. And baking changes what
gets remeshed: a 4M-tri model reduced to under 1M is remeshed at that lower resolution.

Everything else carries over from v0.2.11 unchanged: the three-edit grace window against
`UndoStack::global_pushes`, the countdown that waits for a clear notification line, the
revert sitting ahead of the Edit-mode undo clamp (this snapshot IS the scene-level undo
that clamp was missing), and the camera deliberately left where the user put it.

One bug caught before it shipped: `snapshot_prepare` was passing `scene.selected_ids()`
straight into `load_entities`, which clears the scene's own selection and then iterates
the vector it was handed — the same one. It takes a copy now.

## 2026-09-01 — Shortcut card behind an (i) button

Chisel has no menus and never will, but that left new users with nothing between the
canvas and the manual on itch. Added an **(i) button immediately left of the burger** in
the top-right island, which opens a **centred shortcut card**.

It is a plain `BeginPopup`, so clicking anywhere outside dismisses it — no OK button, no
second modal state to get stuck in. Two columns, one screenful, no scrolling: MOUSE,
MODES, BRUSHES, SIZE + FEEL down the left; SHAPE, MASK, VIEW, FILES down the right. Key
column in yellow, section heads in violet, everything a single key-and-verb line.
Anything that needs a sentence to explain stays in MANUAL.md — the card is a reminder,
not documentation.

Font is scaled **1.40x for that popup only** (`SetWindowFontScale`), so the letters are
readable at arm's length without touching the size of any other widget. Column alignment
is a plain `%-9s` pad rather than a table: the default ImGui font (ProggyClean) is
monospaced, so that is all the layout this needs.

The (i) glyph is hand-drawn into the draw list — disc outline, dot, stem — for the same
reason the hamburger's bars are: at 28 px the font's lowercase `i` is a single grey pixel
column and reads as dirt on the button.

**The non-obvious part.** An ImGui popup does *not* consume the click that dismisses it.
WantCaptureMouse is only true while the cursor is over the popup itself, so the click that
closes the card lands on the canvas underneath — a stray dab, or the start of an orbit.
Added `InputState::help_popup_open`, set by the overlay pass and folded into main.cpp's
existing `dialog_open` gate alongside the export/import/merge prompts. While the card is
up the brush ring is hidden, the OS cursor is shown, and the dismissing click is swallowed.

Also in this pass:

- **Brush tooltips trimmed to shortcuts only.** Clay ("Builds volume in flat layers.") and
  Limb ("Snakehook: pull + redistribute.") were the only two carrying an explanation; every
  other brush button just names its key. Now they all do.
- **F is called "Focus", not "Reframe"** — in the card and in MANUAL.md. Behaviour is
  unchanged, it is the word people already expect.
- **J is "SDF Remesh" throughout its own flow** — the card, the confirm headline, its
  Y/M action line, the progress screen, and the success/failure notifications. The
  console `[voxel-merge]` tags are deliberately left alone: they are what you grep when
  it goes wrong. The **toolbar button reads "SDF Merge"** for now — the split between
  the button and the prompt is a parked decision, not an oversight.
- **Wording pass on the card.** `Ctrl` is "Invert stroke" rather than "Carve inward" (it
  flips Mask and Clay as much as it carves Draw), and `S W A O` now lists
  "Size, Strength, Hardness, Spacing" in the same order as the four keys, with
  "(Hold + Drag)" underneath — the old phrasing buried the mapping.

All three targets build clean (GL, wgpu-native, web). No shader touched, so no Tint risk.

## 2026-08-25 — v0.2.10 — Vertex normals are Max-weighted, not area-weighted

The new UV sphere looked subtly ellipsoidal. It is not: measured on the generated mesh,
every vertex sits at radius 1.000000, the bounding box is exactly 2.000000 on all three
axes, and the polygonal outline dips inward by the same 0.9915 horizontally and
vertically. The geometry is a perfect sphere.

The bias was in the **shading**. `Mesh::recompute_normals` accumulated the raw cross
product, which area-weights each face. Area weighting pulls a vertex normal toward
whichever adjacent triangle happens to be largest, so it is systematically wrong on
ANISOTROPIC tessellations — and a UV sphere is exactly that away from the equator, where
the segments converge and the triangles go long and thin. Worst deviation from the true
radial normal was 2.79 deg, and crucially it **varied with latitude** (2.79 at the poles,
1.91 at the equator). A sphere's shading gradient is uniform; this one's was not, so the
terminator sat slightly wrong toward the poles and the eye read it as an ellipsoid.

The icosphere never showed this because it is isotropic everywhere — its error was a flat
0.19 deg at every latitude, which is why area weighting was never questioned.

Switched to **Nelson Max weighting**: `w = 1/(|a|^2 * |b|^2)` on the two edges leaving
each corner, applied to the same unnormalized cross product. `cross(next-k, prev-k)` is
the same vector at all three corners (standard triangle identity), so one face normal
still serves the whole triangle and only the weight changes.

Measured against the shipped code, worst angle from the true radial normal:

| mesh | area-weighted (before) | Max-weighted (after) |
|---|---|---|
| `uv_sphere(32,16)` | 2.79 deg | 1.3e-05 deg |
| `uv_sphere(64,32)` | 1.40 deg | 2.9e-05 deg |
| `icosphere(4)` | 0.19 deg | 4.5e-05 deg |
| `icosphere(2)` | 0.78 deg | 7.6e-06 deg |

That is exact to float32 round-off — Max weighting is provably exact for vertices lying on
a sphere. Every mesh in the app gets better, not just the new one; the icosphere improves
by ~4000x and imported meshes benefit too.

Cost is two dot products and a divide per corner. No `acos`, no extra normalize — cheaper
than true angle weighting (Thurmer-Wuthrich), which was also measured and is *worse*
(0.34 deg on the UV sphere) as well as more expensive.

**Four sites had to move in lockstep**, or a GPU-touched vertex would shade differently
from the CPU-touched one beside it on the same surface: `Mesh::recompute_normals`,
`Mesh::recompute_normals_partial`, `shaders/wgsl/compute_normals.wgsl` and its GLSL twin.
The two GPU kernels iterate per vertex rather than per triangle, so they pick the two
edges leaving `v` with a plain if/else chain — deliberately not `select()`, whose inline
comparisons Tint parses as a template-list opener (CONVENTIONS.md).

Degenerate corners return weight 0 rather than an inf; the `denom <= 0` test also catches
the product underflowing to zero in float32.

Verified: native GL prints `compute_normals pipeline compiled` with no errors (on GL that
printf is authoritative), and the web build was served locally and opened in Chrome with
`--enable-logging=stderr` — 25 pipelines compiled, zero `parsing WGSL` / `Invalid
ShaderModule` / validation lines. That browser gate is the only thing that can clear a
WGSL change.

**Hand-confirmed 2026-08-28:** the user eyeballed the new shading in the app and reports it
reads correctly — the ellipsoid illusion is gone and nothing else regressed. Shipped in
v0.2.10. That closes the one gap the harness could not: every measurement above is a number,
and "does the sphere look like a sphere" is not a number.

One caveat worth stating plainly: this changes the shading of **every** mesh, including
existing saved sculpts. Nothing about the stored geometry changes — normals are derived,
never persisted — but a sculpt reopened after this will shade very slightly differently.

Files: `src/mesh.cpp`, `shaders/wgsl/compute_normals.wgsl`,
`shaders/glsl/compute_normals.comp`. All three targets build.

## 2026-08-25 — UV sphere, as a base cage you can actually pick

Chisel can now open with — and insert — a UV sphere instead of the icosphere. Burger menu
→ `Sphere: icosphere / Sphere: UV sphere`, persisted like the other look settings.

**One setting, both consumers.** The same choice drives the startup mesh *and* what the
INSERT shape picker's sphere swatch spawns, so the two can never disagree. Insert re-aims
immediately; the opening mesh follows on the next launch, because switching it mid-session
would mean throwing away the scene you have open. Default stays `ICO` — the icosphere has
no pole pinch and is what brush feel was tuned against.

**Generated, not shipped as an asset.** `uv_sphere(segments, rings)` in `src/sphere.cpp`,
alongside `box_primitive` / `cylinder_primitive` and finishing through the same
`finalize_primitive()`, so it lands on the same unit bounding sphere as every other insert
primitive. `(32, 16)` reproduces Blender's stock UV sphere vertex-for-vertex — 482 verts,
448 quads + 64 pole triangles, 960 tris once triangulated. Checked against a real Blender
4.2.1 export (`~/Desktop/chisel-sculpts/sphere.obj`): every vertex matches to 1.6e-06,
which is just the OBJ's six-decimal print rounding.

**The diagonals are the point.** Quad triangulation is chosen by which side of the x=0
plane the quad sits on, so it is symmetric under `x -> -x` *by construction*. Quad `s`
mirrors onto quad `segments-1-s`, and under that map corner `a` becomes `b` and `d`
becomes `c` — so an `a-c` diagonal on one side is a `b-d` diagonal on the other, and
splitting the band down the middle hands each half the diagonal its partner will mirror
onto. `segments` is forced even so two vertex columns land exactly on x=0, and the seam
column is built as `x = sin(theta)` at `theta = 0` — exactly zero, not near-zero, so
`build_mirror_x_map` classifies it by construction rather than by epsilon.

That is the whole reason this is generated rather than embedded as an `.obj` blob. An
*imported* UV sphere had its quads fan-split from the exporter's first corner, which is
not mirror-symmetric, and mirrored strokes right after a subdivide destroyed the mesh
(see 2026-08-23). The importer now handles that with a mirror-invariant diagonal key, but
generating means this sphere never depends on it — and costs nothing in the wasm.

**Verified before wiring** (harnesses in the session scratchpad, built against the shipped
`src/sphere.cpp` and `src/mesh.cpp`, with `build_fine_mirror`'s real source text pulled
out of `src/multires_stack.cpp` rather than transcribed):

- base map 450 paired / 32 seam / **0 unpaired** — the same profile the 2026-08-23
  diagnosis measured on the imported file
- 0 triangles whose mirror image is missing from the mesh, at base and through
  **subdiv +1/+2/+3** (1922 / 7682 / 30722 verts), matching an `icosphere(2)` control
- 0 off-plane self-maps at every level — a self-map away from x=0 is precisely the
  "weld it onto the mirror plane" failure that ate the imported sphere
- watertight (every edge shared by exactly 2 triangles), positive signed volume =
  outward winding

**Level bookkeeping.** A UV sphere is a base cage, not a subdivided icosahedron: it locks
at level 0 and `input.subdiv_level` is set to 0 to match, or the HUD would report a level
the multires stack never had. `refresh_mirror_map(-1)` on that path rather than the level —
that argument is a key into the icosphere mirror-map cache, and handing it a 482-vert map
would park it in the level-0 slot.

Insert needed nothing beyond the primitive swap: that path already locks at level 0 and
builds its mirror map from scratch.

Not touched: the HUD's `Subdiv level` line still reads `input.subdiv_level`, which nothing
updates as you step levels — pre-existing staleness, out of scope here.

Files: `src/sphere.cpp`, `include/mesh.h`, `include/input.h`, `src/input.cpp`,
`src/settings.cpp`, `src/insert_controller.cpp`, `src/main.cpp`, `src/ui_overlay.cpp`.
No shader changes. All three targets build (gl, wgpu, web).

## 2026-08-24 — X mirror always starts ON

Symmetry is now the one setting that deliberately does **not** persist: every launch
starts with X mirror on, whatever state the last session ended in. Requested behaviour —
mirror-off is a temporary thing you do, not a mode you want to inherit from yesterday
without noticing.

Implemented the way `brush_size` stopped persisting in 2026-08-17: `mirror_x` is no longer
written by `serialize()` and no longer has a case in `apply_global_key()`, so a stored key
from an older build falls through as unknown and is dropped. That covers both sinks — the
native config file and the web build's `localStorage` blob — since they carry the same
serialized text. `InputState::mirror_x` (already `true`) is the sole default, and burger
menu → Reset still restores it, because Reset reads that same default.

Side effect, and a welcome one: because the dirty check is "serialize and compare",
pressing X no longer marks settings dirty at all — a symmetry toggle stops causing a
settings write.

`~/CHISEL/settings-roundtrip-test.cpp` gained the sharp case: a blob containing
`mirror_x=0` next to a real global key must load the neighbour and ignore the mirror. Note
three of that harness's per-brush assertions were already failing at `HEAD` before this
change — the harness is stale against the brush-slot rework (`13db1af`), where `per_brush[]`
became the sole truth and setting a live field alone no longer marks the stored brush.

Unchanged on purpose: a `.chisel` project still stores and restores its own mirror state
on load (`src/main.cpp:2625`). Opening a project saved with symmetry off will still turn it
off mid-session — this change is about how the app *starts*.

## 2026-08-23 — v0.2.9 — Held Shift/Ctrl now show on the cursor before you click

The brush cursor only flipped to Smooth once you pressed the button, so you could not
see what a shift-smooth stroke was going to do until you were already doing it. Same
tell on Ctrl for subtract.

Not a cursor bug — the modifier state itself was wrong. GLFW takes `mods` from the X11
modifier state as it was *before* the event, so a modifier key's own press/release is
inverted. Measured on GLFW 3.3.10 X11:

```
SHIFT PRESS    mods&SHIFT = 0
SHIFT RELEASE  mods&SHIFT = 1
```

So holding Shift left `shift_held` false, and the cursor kept showing the base brush
until some *other* event arrived to correct it — usually the click, whose mouse-button
event does carry the right bitfield. Releasing Shift set `shift_held` **true** and left
it stuck there until the next event, so `brush_name()` briefly reported "Smooth" after
you had let go.

A modifier key's own event is unambiguous in `action` where it is not in `mods`, so
those three are now derived from the action (REPEAT counts as held) and `mods` is left
to describe every other key. `sync_live_settings()` already re-aimed size and hardness
off `live_brush_slot()` each frame, so with the state finally correct the ring previews
Smooth's hardness (its colour ramp) and, with *Individual brush sizes* on, its radius —
the moment you hold Shift.

Web is built but unverified: emscripten's GLFW shim may never have had the X11 quirk,
in which case nothing changes there.

## 2026-08-23 — Imported meshes rebuilt their mirror map from sculpted positions

⚠️ **Not hand-tested yet.** Separate defect from the quad/subdivide one below, found
while chasing a report of mirror "going fucky" after alpha strokes on an imported sphere.

`refresh_mirror_map` stamps `mirror_topo_version` with whatever `topo_version` reads at
the time, and its guard short-circuits only while the two agree. The replace-import path
called it *before* `mesh->build_adjacency()` — which bumps `topo_version` — so the stamp
was left permanently one behind and the guard never fired again. Every later
`refresh_mirror_map()` on an imported mesh therefore rebuilt the pairing from current
positions, which is exactly what that guard's comment forbids:

> Rebuilding from sculpted positions reclassifies drifted verts (paired → unpaired),
> which bakes seam asymmetry in permanently — never do it for position-only edits.

Worst on a heavily displacing brush (a spiky alpha), where drifted verts fall outside the
pairing tolerance and go unpaired for good. Order swapped so the stamp is taken last.
The X key itself never triggered this — it only flips a flag — which is why it felt
random: the rebuild came from whatever *else* called refresh in between.

The append-import path was already correct (it does not re-run `build_adjacency`), and
`import_obj` builds adjacency itself, so the call at the old site was redundant as well
as mis-ordered.

## 2026-08-23 — Mirror ate imported quad meshes after a subdivide

✅ **User-confirmed fixed 2026-08-23** — hand-tested on the reported sphere.

Reported as: a UV sphere exported from Blender sculpts fine unmirrored, sculpts fine
mirrored at the base level, and gets destroyed by mirrored strokes the moment you
subdivide. Two defects compounding, and it took both to do the damage.

**The eater: `build_fine_mirror` conflated "unresolvable" with "seam".** The function
used `UINT32_MAX` as its private "not reached yet" marker — which is the *same value* as
`Mesh::MIRROR_UNPAIRED`. Any subdivision midpoint whose mirrored edge could not be found
fell through to `out[mid] = mid`, a self-map. And a self-map means seam to
`mirror_project`:

```wgsl
if (mv == v) {                    // Seam vertex: constrained to the mirror plane.
    positions[v * 3u] = 0.0;
```

So "I could not work out this vertex's mirror" silently became "weld this vertex onto the
x = 0 plane". Unresolvable now yields `MIRROR_UNPAIRED`, which every kernel already
treats as a no-op, and the self-mapping fallback is gone. Genuine seam edges still
produce seam midpoints — that mapping was always correct and is unchanged.

**The trigger: `import_obj` fan-triangulated quads asymmetrically.** The fan ran from
`face_verts[0]`, so the diagonal depended on which corner the exporter happened to write
first — not a mirror-symmetric property. Every quad therefore contributed a diagonal edge
whose mirror image did not exist, so the midpoint on it could not resolve.

Quads now pick their diagonal by a key that is **invariant under x-mirroring**: the
`(|x|, y, z)` of the diagonal's midpoint. Reflection negates x and fixes y/z, so a quad
and its mirror image necessarily choose the mirrored diagonal. Shortest-diagonal was
tried first and is not enough — UV-sphere quads are isosceles trapezoids whose two
diagonals are near-equal, so float noise picks a different winner on each side (448 → 212
misses, not 0). n-gons past 4 corners keep the plain fan; they are rare and a
mirror-stable general polygon triangulation is a much bigger problem than this one.

Measured on the reported file (482 v, 448 quads + 64 pole tris), through the real
importer and the real spatial mirror builder:

```
                       base level                subdiv +1
before   450 paired / 32 seam / 0 unpaired    992 of 1440 midpoints resolved, 448 PINNED
after    450 paired / 32 seam / 0 unpaired   1440 of 1440 midpoints resolved,   0 pinned
```

448 is exactly the quad count. The base map was always perfect — which is why base level
sculpted correctly and only subdividing showed the damage.

The two fixes are independent and both needed: the triangulation fix removes the only
known trigger, the sentinel fix means any *other* asymmetric mesh degrades to "does not
mirror there" instead of "gets destroyed". A deliberately unpairable mesh (12 verts
nudged off-mirror) produces 18 unpaired at base and 108 unresolvable midpoints at
subdiv +1 — every one of which the old code would have snapped to the mirror plane.

Also worth knowing, found while reading and **not fixed here**: `import_obj` assigns OBJ
`vn` normals positionally when the `vn` count happens to equal the `v` count, but OBJ
indexes normals separately via the `v/vt/vn` triplets, which the parser discards. Wrong
whenever the counts coincide by luck. It does not fire on the reported file (512 vn vs
482 v, so it recomputes instead) and is a display-only error, so it is left alone rather
than widened into this fix.

## 2026-08-23 — Smooth-shading toggle (see the polygons)

New **Smooth shading** checkbox in the burger menu, on by default. Off shades every
triangle by its own facet, so the actual topology is visible — for reading density,
checking what a remesh did to a region, or just looking at the cage.

**Why derivatives and not a `flat` qualifier.** The mesh is indexed and its vertex
normals are averaged, so interpolation-qualifying the normal would have shaded each
triangle with one arbitrary neighbour's *average* — faceted-looking, but not the facet.
The fragment stage instead takes the true geometric normal from the screen derivatives
of the interpolated view-space position, which is exact regardless of indexing and costs
one extra varying.

**The sign is resolved, not assumed.** `cross(dFdx, dFdy)` points toward or away from the
viewer depending on the framebuffer's y direction — GL's origin is bottom-left, WebGPU's
top-left — and on the winding. Rather than special-case per backend, the facet normal is
flipped into the smooth normal's hemisphere; one line, correct on both. Degenerate
triangles (zero-length cross) fall back to the smooth normal instead of producing NaN.

Display only. The screen-buffer pass the brush reads back keeps its smooth world normals,
so the toggle cannot change how a stroke behaves, and the mesh and saved file are
untouched either way. Persisted in settings, covered by Reset.

Also reworded the light slider's tooltip from "flat shading" to "even, ambient light" —
"flat shading" now means the checkbox.

Matcap Params UBO grew 144 → 160 bytes (`flat_shading` + three explicit std140 pads,
declared identically in the GLSL pair, the WGSL module and the C++ struct).

Gated: builds on all three targets, naga accepts the module natively, and Chrome's Tint
compiled the matcap pipeline with no `parsing WGSL` / `Invalid ShaderModule` lines.
In daily use since, no issues reported; the look was never formally signed off.

## 2026-08-23 — Brush settings: one slot instead of two (the live-vs-stored mismatch)

✅ **User-confirmed 2026-08-23** — test drive done on a clean settings reset, feel
reported good. Automated harness passes (below), 16/16.

Closes the item left open by v0.2.8: the on-disk blob said one thing and the live value
said another, and the ceiling added there only made the symptom unreachable for Clay.

**Root cause: two different definitions of "which brush is under your hand", disagreeing
exactly while Shift is held.** The dab loop used `is_smooth_active() || current_brush ==
SMOOTH` — a merely-held Shift counts as Smooth. Everything else (`live_brush_slot()`, the
slider write-back, `flush_profile`) keyed off `smooth_locked` alone — a held Shift does
not count. With Shift down the stroke therefore ran on `per_brush[SMOOTH]` while the HUD
still displayed the underlying brush's numbers, under a `brush_name()` label that already
read "Smooth". The label and the numbers beneath it described different brushes.

Three ways that leaked a brush's settings into another brush's slot:

- **Sliders.** Hold Shift, press `O`, drag: the value you were watching was written to
  `per_brush[current_brush]` — Clay — while the stroke you were making ignored it. Before
  the 0.15 ceiling existed it could go anywhere, which is how Clay came to hold a spacing
  nobody set on it. Strength and hardness leak identically, with no visible tell.
- **`switch_brush`.** It copied the live fields into the *outgoing* brush's slot, which is
  correct only while the mirror is aimed at that slot — and a held Shift aims it at
  Smooth. Pressing `D` mid-Shift stamped Smooth's feel onto whatever you were leaving.
- **`flush_profile`.** It folded the same mirror back into `per_brush[]`, and
  `settings_tick` calls it **four times a second**.

**Fix: `per_brush[]` is the sole truth.** `brush_strength/hardness/spacing` are now a
documented read-only *mirror* of `per_brush[live_brush_slot()]`, re-aimed once a frame by
a new `sync_live_settings()` from `begin_frame` — the only place the invariant can be
restored, since Shift going down or up runs no handler that observes the transition.
`live_brush_slot()` now includes transient shift-smooth, so the HUD, the sliders and the
dab loop address the same slot by construction rather than by three hand-kept copies of
one rule. `switch_brush`, `clear_smooth_lock`, `switch_profile` and both smooth-lock
handlers lose their save/restore dances; `flush_profile` no longer folds; `main.cpp`'s
`eff`, its spacing ceiling and its pressure-ceiling `bt` all route through the accessor.

Sliders latch their target slot at key-down (`slider_slot`) instead of re-deriving it per
motion event, so letting go of Shift mid-drag cannot redirect a write that started with
another brush's start value.

**Two adjacent bugs in the same family, fixed with it:**

- The size slider and `[` / `]` updated only the live `brush_size`, never
  `brush_size_of[]` — so with **Individual brush sizes** on, every resize was silently
  reverted by the next brush switch.
- The toolbar's Smooth button omitted the size stash that the keyboard double-Shift path
  had, so locking Smooth from the mouse and from the keyboard did different things.

**Visible behaviour change:** holding Shift now flips the HUD numbers and the cursor
ring's hardness to Smooth's, matching the "Smooth" label that was already there.

**Verification.** `~/CHISEL/brush-slot-test.cpp` links `src/input.cpp` directly (no
window, no GL) and checks the invariant across six scenarios — 16/16 pass. The same
scenarios rebuilt against the pre-fix API fail 5/5, including "shift-drag did NOT land in
Clay's slot" and "40x flush_profile mid-Shift left Clay alone", so the harness
discriminates rather than merely agreeing with the new code. All three targets build; no
shader changes, so no Tint exposure.

**Not repaired:** an existing `settings.cfg` still holds whatever the bug put there.
Ours has `brush.clay` hardness at 0.023 where the clay arc records the tuned value as 0.3,
and draw/move at 0.013. Consistent with the leak, but indistinguishable from deliberate
tuning, so nothing was overwritten — burger menu → Reset clears it if wanted.

## 2026-08-18 — v0.2.8 — Clay: spacing ceiling kills the diagonal stamp lattice

Clay strokes had been printing a regular lattice of diagonal ticks — an X raked across
the stroke edges, most visible on soft (low-hardness) strokes. It read as a brush
regression and it was not one: **clay's kernel is byte-identical to v0.2.5.** The brush
was simply being handed the wrong dab spacing.

- **Clay needs overlapping dabs.** Its stamp is a raking *square*, not a radial falloff,
  so consecutive stamps have to blend into a continuous band and the frame has to turn a
  little at a time. Its tuned default is **0.10** (dropped from 0.25 during the clay arc
  for exactly this reason). Past ~0.15 the individual square footprints stop overlapping
  enough to merge and the stroke prints each stamp separately.
- **Why the lattice is diagonal.** At low hardness `clay_square`'s `max(|u|,|v|)` has a
  gradient crease wherever `|u| == |v|` — four ridges running corner to corner — so the
  stamp is a *pyramid* with an X moulded into it. High hardness hides this: the flat top
  swallows the creases. Low hardness plus wide spacing prints one X per dab.
- **Spacing is now ceilinged per brush** (`max_spacing_for`, `include/input.h`): 0.15 for
  Clay, 1.0 for everything else. Enforced in three places — the slider (so the UI can't
  display a value Clay won't honour), settings load (so a stored out-of-range value is
  retired rather than reloaded every launch), and **at the point of use in the dab-step
  loop**, which is the one nothing can route around.

The point-of-use guard is the load-bearing one. The on-disk blob was already in range
(`brush.clay=0.994 0.023 0.114`) while the live value read 36% with Clay active — so
something at runtime, not the file, was substituting another brush's spacing.

**Still open:** that live-vs-stored mismatch. The ceiling makes the symptom unreachable
for Clay, but whatever path drops the per-brush value is presumably also mis-assigning
strength and hardness, where there is no visible tell.

## 2026-08-18 — GL backend: plane cache replaces per-dab readbacks

Native GL only — the web/WebGPU build already did all of this and is untouched.

- **Every brush dab on GL was doing 4–5 blocking `glReadPixels` syncs** inside
  `set_anchor`: three 1×1 cursor samples (tri-id / normal / depth) plus the area-normal
  region read (up to 97×97), and for Clay a fifth (area depth). The architecture rule —
  no GPU readback during strokes, sample the pen-down plane cache instead — was obeyed
  by WebGPU and quietly violated by GL (see `~/CHISEL/dab-readback-perf-handoff.md`).
- **Now both backends share the one plane-cache path.** `render_screen_buffers` kicks
  the same async full-plane reads on GL; GL tickets resolve synchronously, so the cache
  lands inside the call — one full-screen read per screen-buffer refresh (idle/pen-down)
  instead of 4–5 stalls per dab. All the `#if CHISEL_BACKEND_WEBGPU` forks in
  `sample_depth/normal/triid/bilinear/area_normal` are gone, along with the GL scratch
  buffers. The per-frame swapchain depth read in `sample_on_model` went the same way.
- **Seam contract fix underneath:** GL's `read_target_region` returned multi-row reads
  bottom-up (raw `glReadPixels` order) while WebGPU returned them top-down. GL now
  row-swaps to top-down, matching the documented `gpu.h` convention. The CPU mask
  fallback's compensating flip in `walk_brush_region` is removed with it — which also
  fixes that fallback having been vertically flipped had it ever run on WebGPU, and two
  latent GL flips: the bilinear 2×2 quad and the off-anchor screen-space falloff.
- Behavior note: GL cursor samples now read the pen-down/idle-refresh snapshot, not the
  live FBO — so an entity-pick pass overwriting the shared target no longer corrupts
  brush anchoring on GL (it already couldn't on WebGPU).

Both native targets build. No shader changes, so no Tint exposure; the web build is
bit-for-bit unaffected in behavior.

## 2026-08-18 — Savefile diet: .chisel format v7, files shrink 20–70%

Project files were 17–77 MB, and roughly half of every one of them was bytes the loader
reads and immediately throws away. v7 stops writing them. Nothing is compressed, nothing
is approximated, no dependency was added — the format just stopped storing what it can
already derive. Across the 35 real sculpts on the Desktop the new files come out at
27–82% of the old size; `gogginz-new1.chisel` goes 39.7 MB → 10.7 MB, `mafiozo2` 80.3 MB
→ 42.9 MB, `knavi1` 625 KB → 215 KB.

**The surface of a subdivided model is no longer written.** For an entity with a locked
multires stack, the working mesh on disk was only ever a cache: `Scene::load_entities`
hands it straight to `cascade_to_level`, which treats its output mesh as pure output and
rebuilds positions and indices from base cage + displacement layers. So each mesh body now
opens with a `derived` byte, and when it is set the positions and index buffer are simply
absent. Vertex and triangle counts are still written — they cost 8 bytes and are the only
cross-check left, and `scene.cpp` now prints a `[load]` line if the cascade disagrees with
what the file recorded.

The one worry was a state where the stack *can't* reproduce the surface. There isn't one:
remesh re-bases the stack onto the new topology (`remesh.cpp` sets `stack.base = mesh`,
clears the disp layers, relocks at level 0), so after any remesh the working mesh *is* the
base cage. And if such a state did exist, the old loader was already corrupting it —
positions on disk have never been ground truth for a locked entity. The reader enforces
the promise anyway: `derived` with no locked stack is a corrupt file, so a future writer
that can't guarantee regeneration just writes `derived = 0` and everything keeps working.

**Arrays that say nothing are written as count 0.** A mask whose every entry is zero is
exactly an absent mask — the whole codebase reads `mask.empty()` as "unmasked" — and the
brush allocates that array of zeros the first time it wants to write anything, so almost
every file was carrying one. Same for density, except neutral there is **0.5, not 0**: an
all-zero density field is a user who painted everything sparse, and dropping it would be
real data loss. Colour is left alone; "unpainted" and "painted white" are not obviously
the same thing to every consumer, and there was nothing to gain.

One case needed care. A blank working mask may only be elided when the finest-level mask
plane is blank too. Brush-erasing a mask zeroes the working array but leaves the plane
holding the old values until the next fold — that all-zero array *is* the erasure, and
dropping it lets the loader cascade the stale plane straight back over the mesh,
resurrecting the mask the user just erased. (The Ctrl-clear path is fine either way: it
drops the plane at the same time.) There is a regression test for exactly this, and it
fails loudly if the guard is removed.

**Old files keep loading; old builds refuse new ones cleanly.** Every reader gate is the
existing feature-flag pattern (`version >= 7`), the v1 module and the v≤3 legacy-numbering
migration are untouched, and a v7 file hits the pre-existing `version > VERSION` check in
an older build for a clean "Unsupported file version" rather than a crash. Web memory
improves by the same fraction, since each chunk is read through a `std::vector<char>`
payload.

Verified by round-tripping all 35 sculpts (6× v3, 10× v4, 19× v6) through load → save v7 →
load → save v7: the two v7 saves are byte-identical, and the reconstructed scene — every
position, index, disp layer, plane and paint array — matches the original load exactly.
Harnesses: `../v7-roundtrip-test.cpp` (corpus) and `../v7-edgecase-test.cpp` (the cases no
saved file contains: an entity with no stack, the erased-mask guard, blank-array elision,
a hand-built corrupt body).

## 2026-08-17 — Brush size stops persisting, and goes per-brush

Two changes to how brush size is remembered.

**Brush size no longer survives a restart.** It was persisted on 2026-08-06 along with
everything else. Wrong call: where the size wants to be is a property of the model in
front of you, so restoring last session's number hands you a brush scaled for something
you are no longer looking at. The key is gone from the writer and the parser — an existing
stored blob still carries `brush_size=`, and it now falls through as an unknown key, which
is exactly the migration we want (dropped on read, not re-emitted on the next write).

**The default went 50 → 70 px** as a direct consequence. That number used to be a
first-run value almost nobody saw twice; now it is what *every* session opens on, so it
had to be a comfortable working size rather than a cold start.

A side effect worth having: the change check is "serialize and compare", so a setting that
is not serialized cannot mark settings dirty. Dragging the size slider no longer schedules
a settings write at all.

`Reset settings to defaults` also stops touching it, on the same logic that it does not
reset the current brush or the smooth lock — size is session state now.

**"Individual brush sizes" (burger menu, off by default).** On, each brush remembers its
own size, exactly the way strength/hardness/spacing already do through `switch_brush` —
Move and Smooth can sit large while Paint and Crease stay small. Three details:

- It is a **separate array on InputState, not a field in `BrushSettings`**. That struct is
  what `ProfileSettings` stashes per input device, and size is not a device trait — that
  was settled on 2026-08-07 when size was moved *out* of the profiles.
- The **toggle persists, the sizes do not**, for the same reason the shared size no longer
  does.
- The stash is written on every brush switch **whether or not the toggle is on**, and
  re-seeded from the live size when the checkbox changes. Between them, flipping the toggle
  can never make the brush under the cursor jump, and turning it on starts from the sizes
  you were actually just using. The smooth lock routes through the same save/restore
  (double-tap Shift and its release), so Smooth gets its own size too.

## 2026-08-11 — Incremental save

A square **+** button next to Save in the top toolbar writes the *next numbered copy*
instead of overwriting: `bust.chisel` → `bust_001.chisel` → `bust_002.chisel`. The new
file becomes the current project, so a following Ctrl+S lands on the newest one.

Two details that decide whether it's usable rather than annoying:

- **A trailing `_NNN` is the counter, not part of the name.** Without that, the second
  press produces `bust_001_001` and the third `bust_001_001_001`. The stem is parsed
  back off each time, so repeated presses walk one series.
- **Numbers already on disk are skipped**, so an incremental save can never clobber an
  earlier version — the whole point of the button is that the previous state survives.
  Deleting a middle number doesn't make it get reused; the walk starts from the current
  file's number and only goes up.

Never-saved project → **+** opens the name prompt, same as plain Save. On web there is
no persistent filesystem to check, so each press just counts up from the last name used
and downloads it.

## 2026-08-10 — Perspective viewport (opt-in), and a real foreshortening seam

The camera can now be **perspective**, from a `Perspective` checkbox + FOV slider
(15–80°) in the burger menu. Ortho stays the default and is unchanged.

**The camera was never perspective.** `Camera::fov` existed and read 45°, but
`get_projection_matrix` built a pure orthographic box where `half_h = distance *
tan(fov/2)` — `fov` was only a framing multiplier on the orbit distance. A slider on it
alone would have been a second zoom control.

The reason so much brush code could read `cam.distance` directly is that under ortho the
lateral world-per-pixel scale is *the same at every depth*. That is exactly the
screen-vs-world boundary the 2026-07-25 entry warns about, so the fix is one seam rather
than a per-site `if`:

```cpp
float Camera::half_height_at(float d) const {       // THE foreshortening term
    return (perspective ? d : distance) * tan(fov * M_PI / 360.0f);
}
```

Ortho ignores `d`, so every converted site is byte-identical to before with the checkbox
off. Sites moved onto it:

- `set_anchor` — the dab's world radius and unprojected `anchor_pos` now take their scale
  at `hit_depth`, not at the orbit distance. (The sub-pixel discontinuity guard still uses
  a target-depth estimate; it runs *before* the depth sample and is only a tolerance.)
- `set_anchor` area-plane point (Clay) — scale at the sampled mean depth.
- Move / Limb drag — pixels→world taken at the **anchor's** depth, so a grab away from the
  orbit target drags at the right rate.
- `insert_controller` spawn point, `world_to_screen`, and the wireframe's zoom-adaptive
  width (`ppwu` came off `proj[0]`, an identity that only holds under ortho).

**Bug found on the way:** the insert spawn point was already unprojecting with
`hit_depth * tan(fov/2)` while the camera was orthographic — a perspective formula under
an ortho projection. It misplaced the spawn laterally whenever the click landed nearer or
farther than the orbit target. Now correct in both modes.

Two supporting changes:

- **The slider dollies to compensate.** Framing is `distance * tan(fov/2)` in *both*
  projections, so the FOV change holds that product fixed and adjusts `distance`. The
  model keeps its on-screen size and only the convergence changes — a lens change, not a
  zoom.
- **Pan is now framing-relative** (`half_height() * 0.0048284`, exactly the old
  `distance * 0.002` at 45°). Keyed off raw `distance` it would have changed speed every
  time the dolly fired.

Perspective near/far are derived per frame (`near = distance*0.01`, `far = distance+100`)
— ortho's stored `(-100, 100)` cannot be reused because a perspective near plane must be
positive. `near` is deliberately loose: it spends depth precision we have in abundance
(Depth24Plus still leaves ~200k levels across the model) to buy margin against geometry
crossing the near plane as you zoom in, which is the failure this code has actually hit
before on WebGPU. The GL→WebGPU clip-z remap was already written as a row combine, so it
stays correct for a non-constant w row.

Projection is a **view preference, not project state**: it lives in settings next to the
lighting dial, and is pushed onto the camera every frame so loading a project (which
overwrites the whole camera, `fov` included) cannot strand the view. No project-file
format change. No shader changed.

**Performance: no measurable cost.** Per dab this adds one `tan()` — invisible next to the
disc scan in `sample_area_normal` that dominates the same function. The GPU side is
unchanged: same draw calls, same vertex work, same `Depth24Plus`, and the perspective
divide is fixed-function that runs under ortho too. Nothing new allocates and no sync was
added.

Two things that *would* have cost, both handled:

- Changing the projection now marks `screen_buffers_dirty`. It has to — the depth/normal/
  triid cache is rendered from the camera, so without it the next pen-down unprojects
  against a plane cache built for the old projection and misplaces its first dab. It
  self-heals on any camera move, which is what makes it easy to miss.
- …but that dirty fires *every frame the slider moves*, and unlike an orbit drag (which
  `camera_moving` already defers) nothing was holding the refresh off — a heavy mesh would
  have eaten a full extra MRT pass per slider frame. The refresh now also defers while the
  settings menu is open, which is free because nothing can sculpt there.

Verified numerically rather than by eye: `world_to_screen` agrees with the actual matrix,
unproject→project round-trips to the source pixel across depths at 15/45/80°, ortho
`half_height_at` is depth-invariant, and remapped clip-z stays in [0,1] and monotonic on
the WebGPU path.

## 2026-08-07 — Mouse strokes no longer crushed by a resting pen

Pen pressure is now gated on **the pen actually driving input**, not on a tablet merely
being plugged in.

`Tablet::pressure()` is sticky: it holds the last stylus sample, so with the pen resting
on the desk it reads ~0. The old test was `tablet.available()`, which only asks whether a
tablet exists — so on any machine with one connected, every *mouse* stroke went through
the pressure ramp at zero pressure and came out at its floor:

```
eff_strength *= PRESSURE_STR_FLOOR + (ceiling - PRESSURE_STR_FLOOR) * p_shaped;
                0.05              + (…) * 0        =  0.05x
```

0.05× strength on **every brush** — visible, but barely. The fix is one clause:

```cpp
bool pressure_is_synthetic = !(tablet.available() &&
                               input.active_profile == InputProfile::TABLET);
```

`active_profile` was already the right signal and already correct — the device arbiter
flips it to TABLET on stylus samples and back to MOUSE on cursor motion after a 250 ms
quiet window, and it is frozen mid-stroke, so pressure cannot change under a stroke in
progress.

**This is older than it looks.** It was not introduced by removing `K` the same day —
removing `K` only took away the workaround. `pressure_enabled` defaulted ON, so any user
with a tablet connected who never found that toggle had been sculpting at 0.05× with the
mouse the whole time. The people who escaped were the ones who turned pressure off by
hand. Gating on the active device fixes it for everyone rather than restoring the
escape hatch.

Worth knowing if a saved profile looks strange: settings tuned *around* this bug will
read hot now. A `max_effect` of 1.0 on the Mouse profile, or brush strengths pinned at
1.0, are the fingerprints of compensating for it.

## 2026-08-07 — Profiles trimmed to brush feel; `[` / `]` are brush size

Closes the global-vs-per-profile question left open by 2026-08-06. The rule that fell out
of it: **a profile holds only what genuinely differs between a pen and a mouse.** Feel —
strength, hardness, spacing, max effect. Nothing else. `ProfileSettings` is now those two
members and nothing more.

- **Brush size is global.** It was per-profile, which meant reaching for the mouse to
  orbit and finding a different-sized brush. That reads as the app losing your place, not
  as a thoughtful per-device default. One number everywhere now.

- **Autosmooth is global.** Same argument, and the one already agreed: it's a sculpting
  preference, not a device trait, so a mouse-side `B` must not flip back when you pick up
  the pen. Its declaration used to say "Per-session" before persistence landed — it was
  never really wanting to be per-device.

- **`[` and `]` step the brush size** down and up, repeating on hold. The step is
  proportional (8% of current, floored at 1 px) rather than fixed: a flat step is a jump
  at 5 px and imperceptible at 500, and this range spans two decades. The `S`-drag is
  still the fast way across the whole range; this is the keyboard path, for trackpads and
  for nudging a size you already like.
  - Guarded on `voxel_merge_confirm_pending` — those same two keys nudge the merge
    resolution while that dialog is up, and the modal gate lets them through on purpose,
    so without the guard one press would do both.

- **The `K` pen-pressure toggle is gone,** and with it `pressure_enabled`. The max-effect
  slider already sets the ceiling a full-pressure press reaches, which is what the toggle
  was actually being used for; "tablet plugged in, pressure off" was a state nobody
  wanted. Pressure is now simply on whenever a tablet is present.

- **The facing threshold is gone** — the knob, not a behaviour. It defaulted to `0.0` and
  the binary `facing < facing_threshold` cutoff it drove was shed back on 2026-07-21, so
  at its shipped value it had done nothing for weeks; only the renderer's silhouette-band
  branch still read it, and that branch is inert at 0. Removed from `InputState`, from the
  three `*AccumParams`, and from the `draw_mesh`/`draw_display`/`upload_matcap_params`
  signatures.
  - **The shaders were deliberately not touched.** `facing_threshold` stays in all four
    twinned std140 blocks (`draw_accum`, `crease_accum`, `pinch_accum`) and in the matcap
    uniform; the C++ side now writes a literal `0.0f` into those slots. Editing eight
    shader files to delete a field that already documents itself as layout padding would
    have bought nothing and put the `112 B` / `96 B` `static_assert`s and a Tint round
    trip at risk for it.

**Migration is the format design working, not a special case.** An existing stored blob
keeps `brush_size` / `autosmooth` under `[mouse]`/`[tablet]`, where they are now ignored,
and `[global]` doesn't carry them yet — so both fall back to their constructor default
exactly once. Anyone who had autosmooth off gets it back ON on the first launch. No
migration code. The round-trip harness now feeds a blob with `brush_size` in *both*
sections to pin that behaviour down.

Verified: `build-gl`, `build-wgpu` and `build-web` all build clean;
`~/CHISEL/settings-roundtrip-test.cpp` (now 7 sections) passes.

With the subsystem settled, `~/CHISEL/persistence-handoff.md` is now the cold-start map
for it — what's saved, what's global vs per profile, the two-line procedure for adding a
setting, and the invariants (flush before reading the stash; never write mid-stroke;
smooth lock survives a device switch). Worth reading before building anything on top.

## 2026-08-06 — Settings persist; mouse/tablet profiles; pen pressure on the web

- **Settings survive a restart.** New `settings.h/.cpp`: one versioned `key=value`
  serializer behind two sinks — `localStorage['chisel.settings']` on web,
  `$XDG_CONFIG_HOME/chisel/settings.cfg` (`%APPDATA%` on Windows) on native, written
  temp-and-rename so a crash can't leave a half-file. IDBFS was the obvious-looking
  choice and the wrong one: it's a file tree needing async `FS.syncfs` at both ends for
  under a kilobyte of scalars. Unknown keys are ignored and missing ones keep their
  `InputState()` default, so adding a setting never needs a migration; everything is
  clamped to its slider range on load. Saved: brush feel, matcap, colours, mirror,
  density mults, builtin alpha. Not saved: `subdiv_level`, `interaction_mode`,
  `mesh_locked`, dialog/`*_requested` flags — restoring those lands the app in a mode
  the scene doesn't support. Writes are debounced ~1s after edits settle and skipped
  entirely while `sculpting`.
- **Brush feel splits into Mouse and Tablet profiles**, both loaded at once, the active
  one following whichever device is actually producing input. Per profile: size,
  strength, hardness, spacing, max effect, autosmooth, pen pressure, facing threshold.
  Shared: everything else. Both seed from identical defaults — a guessed tablet preset is
  just a wrong starting point that looks deliberate — with exactly one exception, noted
  below under max brush effect.
- **The arbitration is asymmetric on purpose.** The pen switches on evidence (a new
  `Tablet::sample_count()` on the seam — `available()` only says a tablet is *plugged
  in*); the mouse needs evidence **plus** a 250 ms quiet window, because on X11 the
  stylus also drives the core pointer and at the GLFW layer a pen stroke is
  indistinguishable from mouse motion. Without the window a pen stroke flips itself to
  Mouse on its own cursor movement. It latches on the *other* device rather than timing
  out: a timeout-to-mouse changes your brush size every time you lift the pen to think.
  Blocked mid-stroke, mid-orbit and mid-slider-drag.
- **Pen pressure works in the browser for the first time.** `pointerType`/`pressure` off
  the PointerEvents `main.cpp` already handled for cursor position, behind a new
  `__EMSCRIPTEN__` branch of the Tablet seam (which had been Linux/XInput2 + Win/WinTab
  only, so every pen on itch was a pressureless mouse). `pointerType` is the
  discriminator, not pressure — a mouse reports a constant 0.5 while held. Availability
  latches on first pen contact, which lights up the existing hotplug notification path
  for free.
- **Burger menu:** profile tabs, plus "Reset settings to defaults". The tabs are for
  editing the profile *not* in your hand — auto-switching freezes while the menu is open,
  or reaching for a slider with the mouse would yank you off the profile you came to
  edit. The reset exists because persistence makes a bad value permanent: that class of
  bug used to die on restart and no longer does. A "Settings can't be saved" line appears
  only when a sink actually refuses (itch runs in a cross-origin iframe; a browser
  blocking third-party storage rejects `localStorage` outright).
- **Fixed: the burger menu vanished after a window resize on web.** Pre-existing since
  v0.2.5, not from this work. `ImGui_ImplGlfw_NewFrame` takes `DisplaySize` from
  `glfwGetWindowSize`, which on web tracks the backing GLFW *believes* it has — the same
  value `win_w` is deliberately read from `canvas.clientWidth` to avoid (see the
  cursor-offset comment in `main.cpp`). The burger island is the only right-anchored UI
  (`win_w - margin`), and because it sets its position with `ImGuiCond_Always`, ImGui
  counts that as API-set and **skips its clamp-into-viewport rescue** — so once `win_w`
  outran the stale `DisplaySize` the island was placed past the edge with nothing to pull
  it back. Every other island is left-anchored at `margin`, hence the lone casualty.
  `DisplaySize` is now re-taken from the canvas each frame, scale pinned 1:1 (the surface
  is configured at dpr=1).
- **Caught in review:** the smooth lock is a *sticky* double-tap toggle, and the first cut
  had `switch_profile` clear it — which would have silently dropped the lock on every
  device change and written smooth's numbers over the real brush's slot. Flush/restore
  now route through `live_brush_slot()`; `smooth_locked`, not `is_smooth_active()`, is the
  discriminator, since a merely-held Shift doesn't swap the live fields.
- **Max brush effect is a slider now**, per profile, saved. It was the hardcoded
  `MOUSE_STRENGTH_SCALE = 0.6f`. Implemented as the **ceiling of the pressure ramp**
  rather than a scale applied after it, so one number means the same thing on both tabs:
  a mouse dab lands on it directly, a pen reaches it at full press. Simply moving the
  constant into `ProfileSettings` would have left a dead knob on the Tablet tab, since the
  old scale only applied when pressure was synthetic. Still limited to the additive
  brushes (Draw/Inflate/Crease/Pinch) — the ones that accumulate without bound, which is
  the whole reason a ceiling exists; Move/Smooth/Mask/Paint converge on a target and keep
  the full 1.0. Defaults are **0.6 mouse / 1.0 tablet**, the only per-profile split in the
  defaults and not a guess: they are exactly the two constants this replaced (the old
  scale, and the implicit 1.0 top of the ramp), so shipped feel is unchanged. One knock-on:
  on the Tablet profile *with pen pressure switched off* strokes now use the tablet
  ceiling (1.0) where they previously got the hardcoded 0.6.
- **Fixed: the spacing slider was secretly a second strength slider.** Deposit per unit
  length ran as `1/spacing` — a **20x swing** from 0.05 to 1.00 — so tightening spacing
  dug in visibly harder at unchanged nominal strength. The dab-density compensation added
  in the oblique-stroke work normalised against `input.brush_size * eff.spacing`, i.e. the
  *live* setting, so `eff.spacing` appeared in both the actual step and the reference and
  cancelled itself out of the ratio: the correction covered pressure and tilt but never
  the user's own slider. It now references a fixed `SPACING_REF` (0.25, the ctor default),
  which leaves the ratio proportional to `eff.spacing` — exactly what cancels the
  `1/spacing` in dabs-per-unit-length. Verified flat across the whole spacing range under
  both full and partial pressure, and identical to the old numbers at 0.25, so the default
  feel is preserved. The `[0.20, 1.0]` clamp had to scale with the setting: a flat 1.0
  ceiling clips the very boost that does the decoupling, which would have quietly disabled
  the fix above 0.25. At the default the window is still exactly `[0.20, 1.0]`.
- **Web pen pressure is bound to `window` in the capture phase**, not to the canvas. It
  is a separate handler from the position feed on purpose: that one passes `e.movementX`
  to `chisel_set_pointer`, which *accumulates* into the slider drag, so running one event
  through both listeners would double every slider's speed. Capture runs window -> target,
  so pressure now survives anything upstream that swallows the event before the canvas
  sees it (itch serves the game inside its own iframe wrapper).
- **Known, not a bug:** pen pressure needs the browser to report `pointerType: 'pen'`.
  Chrome does on X11 (it reads the XInput2 stylus devices); **Firefox on X11 does not** —
  it folds the stylus into the core pointer and reports `mouse` with a constant 0.5
  pressure, which is why the discriminator is `pointerType` and not the pressure value.
  Nothing app-side can recover that. The degrade is correct: undetected pen = full
  strength, i.e. a normal mouse-feel app, not a half-strength one.

## 2026-07-26 — Matcap lighting dial + burger menu + delete-subdiv-level

- **Matcap got a keyed light.** The old ramp shaded off `n.y` alone — flat in z, so a
  bulge and a plane facing the same way came out identical. Added a directional key
  (`normalize(-0.30, 0.62, 0.72)` view-space, up-left and tilted at the viewer), wrapped
  diffuse squared for contrast, a deeper silhouette falloff (`rim²·0.45`, was `0.3`) and a
  narrow untinted sheen so paint gets a clay highlight instead of a brighter version of
  its own hue. Range goes ~0.25–0.95 → ~0.07–0.85.
- **It's a dial, not a swap.** Both formulations live in the fragment shader and
  `uMatcapContrast` lerps between them; the sheen is multiplied by the dial so 0 returns
  the old look *exactly*, with no residue. Default 0.5. Rode the matcap UBO's existing
  std140 tail pad, so the block is still 144 bytes and the `static_assert` never moved.
  Twinned GLSL/WGSL as usual.
- **First tuning pass was too hot** — peak diffuse ~0.98 plus an additive 0.25 spec clips
  to white on a smooth sphere (a bare default sphere being the worst case for it). Peak
  diffuse now stops at 0.85 to leave the sheen headroom, exponent 42 → 90, strength
  0.25 → 0.16.
- **Burger menu, top-right under the FPS line** (Island 4). Holds the light slider, a
  Show-FPS toggle, and the delete-level item. With FPS hidden the burger slides up into
  its place so there's no floating gap.
- **Delete highest subdiv level** — `multires_drop_top_level()`. Motivated by a 5M-tri
  L5 that had served its purpose. **Projects down first, then drops**: the same
  inverse-Loop projection a level-down runs, so the form bakes into the layer below and
  only the residual detail dies with the layer.
  - Parallel arrays are `resize(n)`d, never `pop_back`ed — `frames`/`mirror`/`topo_cache`/
    `midpoint_parents` grow lazily and can already be shorter than `disp`, where a pop
    would silently delete a level that still exists.
  - Paint planes follow L_max down (cascade reads the `[0, V_K)` prefix, so
    `plane_vcount` has to keep matching).
  - `lock_stamp = 0` forces the next GPU cascade to evict its per-level VRAM tables —
    they still describe the removed level, and the stamp would otherwise still "match".
    `MultiresGPU::cleanup()` likewise drops the grow-only mirror so it re-allocates at
    the smaller level. Reclaiming the memory is the whole point; leaving it resident
    under a stale key would have made the feature cosmetic.
  - **Not undoable, and it clears the history.** An undo entry holding the deleted layer
    gives back none of the memory. Worse, stale entries are unsafe: a `LEVEL` entry
    replaying upward resurrects the level as a flat zero-displacement layer, and `STROKE`
    entries carry vert ids for a level that no longer exists. Y/N confirm says so.
  - Deleting L5 while editing at L3 leaves you at L3 — only a view sitting *on* the
    doomed layer is forced down. (Caught on review; the first cut cascaded to `target`
    unconditionally and silently moved the view level.)
- Keys route through the existing modal machinery, so Y/N/Esc match the remesh and merge
  dialogs and a file drop won't stack a second prompt.
- Both native trees build clean; matcap pipeline compiles on GL (authoritative there).
  **Web/Tint gate not yet run** — needed before any itch push. Matcap tuning is
  user-confirmed at the earlier hotter values; the menu and delete-level paths are
  **not yet exercised**.

## 2026-07-26 — Crease: deepen at Draw's rate (⚠️ deploy-then-test)

- **Crease deposited 3.3x less than Draw for the same settings.** User read it as the
  brush being slow rather than being a different brush. It was one hardcoded constant:
  Draw's normal push is `base_disp · strength · 0.5`, Crease's was `· 0.15`. Everything
  else about the two paths is identical — same default spacing (0.25), same membership in
  the `additive` set that gets the spacing/strength normalisation, same dispatch shape
  (accum → barrier → optional symmetrize → shared `draw_apply` → async readback). So the
  gap was pure deposition rate, not cost and not falloff.
- **Now 0.30.** Deliberately still under Draw's 0.5: the pinch pull contributes apparent
  depth by gathering the band, so matching Draw's constant outright would overshoot.
- CPU-side only, one line — no shader change, so no WGSL/Tint gate applies.
- **Caveat carried forward:** the ridge *flanks* still build slower than the tip, because
  the tangential pull is distance-proportional (exponential convergence in the core, a
  fraction of an already-small step out on the shoulders). Deepening the normal push makes
  that split *more* visible, not less. That's the parked crease/pinch profile thread —
  attempted in `v0.2.3` (`16b14ad`, wedge blend + tip floor), verdict "better but at the
  same time worse", reset off `main` and kept alive only by that tag. Handoff:
  `~/CHISEL/pinch-profile-handoff.md`.
- Note: this build does **not** contain the `v0.2.3` wedge rework, so crease profile on
  itch steps back to the pre-0.2.3 shape while the depth goes up.

## 2026-07-25 — Clay: hardness = stamp edge feather (⚠️ deploy-then-test, remote session)

- **Hardness was a dead knob for Clay** — it only ever acted through the radial falloff,
  which clay skips whenever its square stamp is on (i.e. always). The UBO carried it;
  the clay branch never read it. User noticed ("feels like hardness doesn't affect it").
- **Now it feathers the square's edge:** new `clay_square()` in `draw_accum`
  (GLSL + WGSL, lockstep) computes the square's coverage analytically in the stamp
  frame — Chebyshev distance, smoothstep from `0.705·hardness` to the 0.705 outer
  extent. Hardness 1 ≈ the bitmap's old crisp AA rim; 0 feathers to the centre.
  Clay no longer samples the Square bitmap at all (other brushes unchanged).
  Analytic ⇒ per-dab response, no texture re-upload. Motivation beyond the dead
  slider: user reports the crisp edge feels jittery — default 0.85 now lays a small
  blending feather.
- Chrome WGSL gate run: clean (no Tint parse errors, `draw_accum` compiled, web).

## 2026-07-25 — Clay: drop spin roll (⚠️ deploy-then-test, remote session)

- **Spin roll removed** (slider + mechanics): the "spin roll" slider and the whole
  roll accumulator (`stamp_roll_*`) are gone, along with the `stamp_spin_deg` scaffold
  that was parked for future spin dials. The square now only **rakes** — it turns to
  follow the stroke direction, nothing else rotates it.
- Note: the other simplification asked for — the wall-fill vert redistribution lifted
  from Limb — was already removed in `b2d7e1c` (2026-07-24) and is not in v0.2.0; no
  code change needed.
- Clay spacing stays at 0.10 (still earns its keep: it's what keeps the raking square
  turning smoothly through curves rather than stamping visibly discrete angles).
- CPU-side only, no shader changes (WGSL/GLSL untouched).

## 2026-07-25 — v0.2.0

**Milestone release — the road2v2 arc closes.** v0.2 was scoped as a feature freeze and a
polish pass, and it ends with the oldest standing defect in the app removed.

- Released: annotated tag `v0.2.0` (GH Linux + Windows release CI), web build to itch as
  userversion 0.2.0.
- **The headline:** strokes going choppy and wavy at oblique angles — present since the
  very beginning — is fixed. One root cause wearing five hats: the brush is *driven* in
  screen space but *deposits* in world space, and nothing reconciled the two, with
  `1/cos(tilt)` amplifying whatever noise it met. The three entries below are that fix,
  landed in order: beading, then wobble, then the strength coupling the first two exposed.
- Sculpt-tested and confirmed by the user across all three passes — final verdict at 25%
  spacing: "ridiculously clean and polished, even the worbly wavey stuff is gone".
- Brush work is considered **complete** as of this release.

## 2026-07-25 — Brush: strength decoupled from dab density

- **Material laid per unit of stroke length no longer depends on dab spacing.** The
  additive brushes deposit per dab, so deposition per unit length is
  `(per-dab amount)/spacing` — meaning every change to spacing silently rescaled stroke
  strength. That coupling is old, but the foreshortening fix earlier today made it bite:
  taking spacing off `eff_brush_size` packs dabs `1/(0.40 + 0.60·pressure)` tighter, up to
  2.5× at the pressure floor, so mid-pressure pen strokes began depositing ~1.4–2.5× more
  than the defaults were tuned against. It read as the brush-strength reduction having
  been reverted — it wasn't (verified: `brush_strength(0.5f)` unchanged since the initial
  public release, and `MOUSE_STRENGTH_SCALE` only ever fires on the no-tablet path, so it
  never applied to a pen user at all). Per-dab displacement is now normalised against the
  reference spacing — face-on, full pressure, which is what the defaults were tuned on —
  so strength means what it says regardless of pen pressure *or* viewing angle. A grazing
  stroke lays the same bead as a face-on one instead of the old thin, gappy one. Applied
  to Draw/Inflate/Crease/Pinch only, matching `MOUSE_STRENGTH_SCALE`'s existing reasoning:
  those accumulate without bound, while Move/Limb track the cursor and
  Smooth/Mask/Paint/Clay converge on a target and merely settle sooner. Capped at 1.0 so
  the dab-budget branch can't turn a fast flick into a gouge.
- Side effect, intended: the spacing slider is now a pure **smoothness** control rather
  than a smoothness-and-strength one.

## 2026-07-25 — Brush: the oblique-stroke wobble (second pass)

Beading was the spacing bug (below). The *wander* riding on top of it was four
separate noise sources, all amplified by the same 1/cos(tilt) factor — each one
invisible face-on and ugly edge-on.

- **Sub-pixel anchor.** `set_anchor` unprojected the depth tap at `(int)cursor`, so the
  anchor was quantised onto pixel centres. Unprojected onto a surface tilted `t` away,
  that sub-pixel error becomes `(1 px)/cos(t)` of travel *along* the surface — ~12% of
  the brush radius for a 50 px brush at 80°, re-rolled every dab. New
  `Renderer::sample_depth_bilinear` samples at the true float cursor, with a
  tilt-adaptive discontinuity guard: a continuous surface changes depth by
  `world_per_pixel*tan(t)` per pixel, so a 2×2 spread far past that means the quad
  straddles a silhouette or a groove wall, and it falls back to the nearest tap rather
  than interpolating to a point on neither surface. One region read on GL (not four
  `glReadPixels` syncs), direct plane-cache indexing on WebGPU.
- **Crease's squeeze axis is smoothed.** It came from `anchor_pos - crease_prev_anchor`
  — a difference of two anchors only ~0.25 R apart, which is a noise amplifier: a few
  percent of R of anchor jitter swings it by tens of degrees, and the kernel squeezes
  *across* that axis, so the swing **is** the ridge wandering. Tightening the spacing
  in the first pass made the baseline shorter and the differencing noisier. Now an EMA
  (weight 0.35) with hemisphere alignment, a dead zone under 0.02 R so a near-stationary
  pen can't feed pure noise in, and a re-flatten into each dab's own tangent plane.
- **Push direction blends to the area normal with tilt.** Draw/Crease/Pinch displaced
  along a *single* normal texel. Face-on that's correct and averaging only softens the
  tip (why they were left on it when Clay got the area normal), but edge-on one texel
  spans a lot of surface and rattles between dabs — and everything here displaces along
  that vector. `blended_push_normal` is pure point normal at cos ≥ 0.70 and pure area
  normal at cos ≤ 0.30, so the face-on feel is untouched. The disc average was already
  being computed every dab; this costs nothing new.
- **The behind-gate band now widens with tilt.** Fixed 0.25R..0.45R thresholds are right
  face-on (the whole footprint sits at `behind ≈ 0`) but edge-on the *legitimate*
  surface inside the dab spans nearly ±R of `behind`, so the band amputated its receding
  half — dragging the deposit centroid toward the camera by an amount that varies with
  tilt, i.e. varying along a curved stroke. Scaled by `1/cos(t)` with the same 0.30
  floor as the dab spacing, in all six accum kernels (draw/crease/pinch × WGSL/GLSL).

## 2026-07-25 — Brush: oblique strokes no longer break into beads

- **Foreshortening-corrected dab spacing.** The step between dabs was measured in screen
  pixels while every dab deposits into a *world-space* sphere, and nothing reconciled the
  two: on a surface tilted `t` from the view plane a `d`-pixel step lands `d/cos(t)` apart
  in 3D, so the dab spheres spread until they stopped overlapping (past ~1.0 R) and a
  continuous stroke came apart into discrete beads. At the default 0.25 spacing that's
  0.97 R at 75° and 1.8 R at 82° — which is exactly where strokes went choppy. The step is
  now scaled by `cos(t)` sampled from the plane-cache normal, floored at 0.30 so a
  near-silhouette dab can't multiply the count by more than ~3.3x. This is the same cosine
  `set_anchor` already inverted for `screen_slack` — the scan box had been foreshortening-
  corrected all along, the step never was.
- **Spacing follows the pressure-scaled radius.** It was computed off the raw `brush_size`
  slider while the dab dispatches at `eff_brush_size`, so a light pen touch stepped up to
  1/`PRESSURE_SIZE_FLOOR` = 2.5x its own footprint — gaps from nothing but a soft touch,
  before any tilt. Pen-only bug; a mouse never hit it.
- **Dab budget.** Each dab dispatches over the whole vertex array, so the count is linear
  GPU cost and the correction above can raise it. `DAB_COUNT_MAX = 64` stretches the step
  to fit rather than dropping dabs — dropping them would leave `last_dab` behind the cursor
  and rubber-band the stroke for frames after a fast flick.
- **Crease and Pinch got Draw's position gate.** They were still on the binary
  `facing < facing_threshold` cutoff that Draw shed on 2026-07-21 — with the default
  threshold at 0.0, *exactly* the silhouette. Vertex normals flip across a crease line, so
  the accepted vertex set changed discontinuously from dab to dab as a surface turned away:
  the lateral wander riding on top of the beading. Now the same feathered
  0.25R..0.45R behind-the-anchor test, in all four accum kernels (WGSL + GLSL twins).
  `facing_threshold` is left in the std140 blocks so the 112 B layout stays byte-identical.

## 2026-07-25 — Remesh: doubled-triangle removal + topology tracer

- **Found what the non-manifold edges actually were.** Added `CHISEL_DEBUG_REMESH`, a
  compile-gated `[topo-trace]` that re-counts directed edge uses after every sub-pass and
  prints only on a change, so a defect gets pinned to one pass of one iteration. Baseline was
  clean (`nonmanifold=0 winding=0 open=0`) on every input tried, so the remesher was
  manufacturing all of it. Attribution: non-manifold edges born in `collapse`, flipped-winding
  in `flip` (always exactly +4 — the four ring edges of one flipped quad) and `split`. The
  mirror was **exonerated**: it drops the -x half's defects and faithfully doubles whatever
  survives, inventing nothing.
- **The structure, from the offender dumps:** every persistent site is two triangles over the
  SAME three vertices wound in opposite directions — a zero-volume two-sided fin. Six
  independent sites, one shape. Tracking positions across iterations showed ~3 sites drifting
  with the relaxation and surviving all 10 iterations; split and collapse *propagate* them
  rather than making new ones. Nothing else in the pipeline can see them: they are
  geometrically coincident, so the angle, area and normal-inversion gates all pass.
- **`remove_doubled_tris`**: hashes each triangle's sorted vertex triple, verifies the actual
  vertex set on a hit (a hash collision must never delete unrelated geometry), then deletes
  both halves of an opposing pair (encloses no volume — nothing visible is lost) or one copy
  of a same-winding duplicate. Runs after collapse each outer iteration, before split can
  refine a fin into more fins, and once more before the mirror, since reflection would turn
  one surviving fin into two. Deleting the pair drops the shared edge back to exactly two
  consistently-wound triangles — verified by hand against three dumps.
- Result on the SDF-merge path: `pre-mirror` and `post-mirror` both **watertight, manifold,
  consistent winding**, and `[repair] no flipped tris`. Note the dedup pass did not fire on
  that input, so it is confirmed non-destructive but not yet confirmed as the fin fix.
- `repair_flipped_tris` also stops once the flipped count stops falling instead of dragging
  verts around for a fixed 5 iterations against defects relaxation cannot touch.
- **Still open:** something upstream still creates fins on the subdivided-icosphere path
  (unproven whether it is batched collapse invalidating its own `link_condition`, or the flip
  rewrite); and "triangles within triangles" near the seam persists with topology fully
  clean, so that one is geometric, not topological.

## 2026-07-25 — Remesh: subdiv-up crash, error handling, seam quality, perf

- **Fix: `std::bad_alloc` on subdivide-after-remesh.** `perform_remesh` hand-rolls its own
  multires stack reset instead of calling `multires_stack_init_from_lock`, and cleared 5 of
  the 7 things that function clears — it missed `topo_cache` and `lock_stamp`. So after a
  remesh the topology cache still described the **old** subdivision chain, still flagged
  `ready`. The next subdivide-up fed that stale `tc.vcount` to `build_parent_map` as the
  fine-level count against the new base's `V_coarse`; both `uint32_t`, so `V_fine - V_coarse`
  underflowed to ~4.3e9 and `out.assign(that * 2, ...)` asked for ~34 GB. The stale
  `lock_stamp` was the same bug on the GPU side — it keys the cascade's VRAM tables to a
  chain identity, so a carried-over stamp lets the GPU replay reuse tables built for the
  pre-remesh topology. `build_parent_map` now also refuses a `V_fine < V_coarse` pair with a
  log line instead of underflowing into a multi-gigabyte allocation far from the cause.
- **Remesh had no failure path at all.** `RemeshResult::error` was never written by anyone,
  yet `main.cpp` prints it and toasts "Remesh FAILED"; and `main.cpp` passes `nullptr` for
  `cs` when compute is unsupported while `perform_remesh` dereferenced it unconditionally —
  a guaranteed null deref on a compute-less device, where the whole point was graceful
  degradation. Added entry validation (null/unsupported compute, empty mesh, index count not
  a multiple of 3, out-of-range indices) that leaves the mesh untouched and reports through
  `r.error`. `pinned[]` is now clamped to vertex count after each `find_pinned` readback —
  split/collapse index it raw, unlike `tri_selected`.
- **`compact_mesh` left `INVALID` (`UINT32_MAX`) in `mirror_x_map`** for any vert whose
  partner was culled; consumers index that map raw. Now falls back to self, which is what
  "unpaired" means everywhere else.
- **`repair_flipped_tris` could teleport a vertex to the origin**: the gather loop bails on
  `n == 0` but the apply loop re-tested only `bad_vert` + mask — a weaker predicate — so it
  wrote back a default-constructed `Vec3`. Now tracked with an explicit flag. It also stops
  when the flipped count stops falling, instead of dragging verts around for 5 iterations
  against defects that are topological, not geometric.
- **Seam slivers, two independent causes.** (1) The weld pass was gated behind
  `if (snapped == 0) return;` — skipped in exactly the case that needs it, since the plane
  clip alone drops coincident cut verts when two straddling edges meet x=0 at the same point.
  Now unconditional. (2) *Nothing ever decimated the seam*: the clip mints cut verts at
  whatever spacing the old triangulation had, and `collapse_short_edges` ran back when those
  verts did not exist and treats seam verts as pinned anyway. Added a decimation stage
  (merge along seam edges under `0.5 x target`, one merge per vertex, guarded on normal
  inversion) running on the +x half before reflection, so the result stays symmetric by
  construction.
- **The watertightness audit was blind to two of three defect classes.** It built an
  `EdgeTable`, which stores only `tri_a`/`tri_b` and silently overwrites `tri_b` on a third
  triangle — so non-manifold edges reported as watertight, and winding was never checked.
  Rewritten to count directed edge uses: 1 = crack, >2 = non-manifold fin, 2-in-the-same-
  direction = flipped winding (the actual "broken normals" case). Plus a needle-triangle
  count split by seam proximity. **This immediately found real defects in the output —
  4-6 non-manifold and 3-11 flipped-winding edges per remesh. Still open.**
- **Perf: ~4x less bookkeeping overhead.** `EdgeTable::lookup` was a
  `std::unordered_map<uint64_t,uint32_t>`, which heap-allocates a node per insert, rebuilt at
  the top of every collapse sub-pass (<=20) inside every outer iteration (<=10) at ~1.5
  inserts per triangle. Replaced with a flat open-addressed map (power-of-two capacity,
  linear probing, buffers reused across rebuilds — verified against `std::unordered_map` over
  200 randomized trials including forced growth). Same treatment for `consumed_verts`, both
  `touched_tris` sets and split's `edge_map`. Valence is now snapshot once per collapse
  sub-pass (O(E)) and maintained incrementally in flip (a flip is exactly -1/-1/+1/+1) rather
  than re-walking the CSR per candidate; `link_condition` uses a stack array instead of
  allocating an `unordered_set` per candidate edge. The seam weld's all-pairs sweep is now
  sorted-by-y with an early break. The outer loop skipped its unconditional double
  `rebuild_all()` — two GPU readback stalls each — when a pass did zero ops. On a 320k-tri
  model rebuild fell to 656 ms of 15015 ms total (~4%).
- **Latent ordering bug:** `et.build(mesh)` ran *before* `rebuild_all()`, which compacts —
  renumbering verts and tris out from under the edge table `flip_edges` then walks. Safe only
  because that compaction happened to be a no-op right after collapse's own. Swapped.

## 2026-07-24 — Fix: Draw/Inflate/Clay dead on web (WGSL template-list parse)

- **Root cause:** the clay rework's `select(raw > 0.0, raw < 0.0, P.clay_sign >= 0)` in
  `draw_accum.wgsl` — Tint parses the `<` in `raw < 0.0` as a template-list opener and the
  `>` in `>= 0` as its close, so the whole module fails to compile. naga/glslang skip that
  disambiguation, so GL/native stayed silent; only the browser (Tint) rejected it. Draw,
  Inflate and Clay are the only three brushes dispatching `draw_accum`, hence exactly those
  three deposited nothing (empty stroke commits). Same class as the old `target` keyword bug.
- **Fix:** split the comparisons onto their own `let` statements so no `>` follows the `<`
  on the same parse. Verified clean in Chrome/Tint (browser rig) — strokes commit non-empty.

## 2026-07-24 — Clay: standard deposition + stamp roll (⚠️ web-unverified)

- **Deployed:** pushed clay batch (`af84802..b2d7e1c`) to chisel-sculpt (Linux + Windows
  CI) and rebuilt the emscripten web build, pushed to itch (`tpn/chisel-sculpt:html5`).
  Still web-unverified — needs a Chrome check on the live build.
- **build: wgpu-native native release bumped** `v29.0.0.0 → v29.0.1.1` (native-only,
  no effect on the emscripten/web path).
- **Clay deposition standardized** (Blender-style, sculpt-tested): each dab now moves
  verts a **fraction (0.5) of the remaining gap** to the plane instead of teleporting
  them onto it — overlapping dabs still converge to a flat layer, but the leading edge
  and a spinning stamp lay soft increments instead of full-height cliffs. Per-dab move
  capped at 0.5R (Blender's plane-trim) so footprints over deep hollows / tall old
  strokes can't yank verts in one violent step.
- **Melt reworked as the standard two-sided pull**: wrong-side verts (proud on a build)
  move toward the plane at linear `melt` strength — feather dropped. `melt = 1` is full
  Blender clay (flattens raised areas to the plane — terraces them, sculpt-tested and
  rejected as default); **default is now 0 = ride over**: raised areas get nothing added
  and nothing cut, so strokes cross them smoothly.
- **Wall-fill relax removed** (yesterday's `clay_relax`): the redistribution fought the
  spinning stamp and churned vertex density on the slab top. Kernel, slider, and all
  plumbing deleted — sparse walls are the remesher's job, as in ZBrush/Blender.
  Recoverable at 997f6a5.
- **New "spin roll" slider** (0..1, clay-only): the square spins as the stroke travels
  (rate 1 ≈ one revolution per brush-diameter; angular speed scales with stroke speed),
  composing on top of rake + spin. Travel pools in a pending vector behind the rake's
  2%-radius deadband, so a resting pen's jitter can't ratchet the spin.
- **Clay dab spacing tightened to 0.10** (from the 0.25 global): at 0.25 a rolling stamp
  jumps ~45°/dab — a quarter turn of a 4-fold-symmetric square, reading as separate
  stamps. 0.10 stamps the in-between angles so the roll interpolates.
- GLSL + WGSL lockstep; **WGSL not browser-tested yet**.

## 2026-07-24 — Clay: wall-fill relax (⚠️ web-unverified)

- **Clay slab walls were triangle-sparse.** Clay raises slabs without adding verts, so
  the near-vertical walls between the raised top and the base are spanned by a thin ring
  of stretched verts → long skinny triangles, while top and base keep normal density.
- New pen-up **`clay_relax`** pass (own kernel, isolated from autosmooth): a normal-
  stripped (tangential) Laplacian over the stroke's dirty set. Normal-strip = slides
  verts along the surface into the walls without deflating the slab (same trick as
  limb_relax). Two mechanisms feed the walls: an **anisotropy gate** (only stretched
  triangles relax; near-isotropic flat top/rim stay put, keeping the crisp square edge),
  and a **length-weighted centroid** (`fill_bias`) that pulls verts toward longer-than-
  average edges, so they drift *into* the sparse wall instead of just evening in place.
- **New "wall fill" slider** (0..1, clay-only, next to melt); 0 = off (behavior-neutral).
  Redistribution only — no new triangles (that's remesh, deliberately not used here).
  Host knobs: `ANISO_LO` 1.3 (gate floor; raise to protect the rim, lower to feed
  harder), `FILL_BIAS` 1.5, `ITERS` 5. WGSL twin **not browser-tested yet**.

## 2026-07-24 — Clay: phase-2 melt (even crossings, ⚠️ web-unverified)

- **Clay can now melt what it builds across.** Phase-1 froze any vert already proud of
  the deposition plane (that's what kept detail), so building a stroke over an old one
  still stacked a small ridge at the crossing. Phase-2 instead eases proud verts *partway*
  back to the plane at a `clay_melt` strength — feathered by how far proud they are
  (`smoothstep(0.12, 0.35, past/radius)`), so fine surface detail near the plane survives
  and only pronounced ridges (old strokes) settle down. Crossings even out instead of
  ridging up.
- **New "melt" slider** (0..1), shown only while Clay is active. `melt = 0` reproduces
  phase-1 exactly (default, behavior-neutral). Sweet spot in testing ~0.3–0.5.
- Free: reuses the spare `_pad2` word in the 112-byte `draw_accum` Params (now `clay_melt`)
  — no new buffers/dispatch, a few ALU ops. Symmetric for carve-clay (fills verts sunk
  past a carve plane). GLSL + WGSL lockstep; **WGSL not browser-tested yet** (`select`/
  `smoothstep` should be Tint-clean but verify before any itch push).

## 2026-07-24 — v0.1.29

- Released: annotated tag `v0.1.29` pushed (GH Linux + Windows release CI), web build to
  itch as userversion 0.1.29. The whole clay + gate batch below is sculpt-tested
  (user: "feels pretty decent"); keep an eye on the thin-sheet trade-off noted under
  the depth-window entry.

## 2026-07-24 — Depth-window gate replaces the facing gate

- **Draw/Clay now gate by position, not normals** (`draw_accum` GLSL + WGSL): a vert
  deposits unless it sits significantly *behind* the anchor surface along the view —
  `dot(vp − anchor, view)`, feathered over 0.25R..0.45R so bulgy forms don't get a hard
  wall. A deep crease's far flank sits at ≈ the anchor's depth, so it now takes the dab
  like its neighbours → the grazing-angle pits should be gone at the root.
- Far-backfacing verts (facing < ~−0.5, well below anything visible including crease
  flanks) are still cut, protecting sheets *thinner* than the depth window.
- **Known trade-off to test:** a very thin sheet under a brush much fatter than the sheet
  is thick could take deposits on its back side from the window alone. If that shows up
  in practice, the proper fix is the occlusion gate (test verts against the pen-down
  depth buffer). `facing_threshold` is currently unused; mirror unaffected (the b-anchor
  pass carries its own mirrored view). Inflate never gated, still doesn't.

## 2026-07-24 — Facing gate: ramp reverted (pits survived it)

- **Reverted the 2026-07-21 facing-gate ramp** (`b9234f7`) — sculpt-testing showed the
  grazing-angle pits are still there, so the ramp bought nothing and went back to the
  original hard cutoff (`if (facing < facing_threshold) return;`) in `draw_accum`
  GLSL + WGSL. Why it couldn't work: a deep crease is a *discontinuity* in normal
  space — adjacent verts across the valley line jump from facing ≈ +0.4 to ≈ −0.6, and
  no angular feather bridges a jump. The ramp's only actual effect was fading deposits
  within ~15° of silhouettes; that fade is gone again.

## 2026-07-24 — Clay: area-averaged deposition plane

- **Crossing an earlier clay stroke stepped instead of blending** — half the new stroke
  stacked a full layer on top of the old ridge, the other half sat at base level. Cause:
  the plane's *orientation* was area-sampled but its *height* came from the single depth
  texel under the cursor, so the plane teleported one layer up the moment the cursor pixel
  crossed onto the ridge. (This is what ZBrush's Clay gets right: it anchors the plane to
  a surface sample across the brush footprint, so a footprint half on a ridge produces a
  plane at the blended height and crossings merge into one level.)
- Now the `sample_area_normal` disc also averages depth (optional out param; Clay-only —
  other brushes pay nothing). The mean `{px, py, depth}` unprojects to the mean surface
  point (legit under the orthographic camera: unprojection is linear, the mean commutes),
  and Clay biases its `target_h` by that point's height above the anchor along the area
  normal, capped at ±0.5× brush radius. Plane height now rises smoothly with ridge
  coverage. WebGPU indexes the existing CPU plane cache (zero extra GPU work); GL adds
  one capped depth region read per clay dab from the pen-down FBO.
- The average reads the **pen-down** plane cache, so a stroke never rides its own fresh
  deposit — no staircase drift along your own line.
- Kernel safety that turned out load-bearing: clay's fill/carve clamp keyed off
  `target_h`'s sign, and the bias can legitimately push `target_h` negative (anchor on a
  tall ridge, plane below it) — which would have flipped an additive stroke into carving
  mid-stroke. The stroke's sign now travels in a spare pad slot (`clay_sign`, Params
  still 112 B) and the clamp keys off that (`draw_accum` GLSL + WGSL, lockstep).

## 2026-07-24 — Clay: fixed sharp square stamp that rakes with the stroke

- **Clay no longer shows the alpha picker** — it always stamps the Square builtin. The
  main loop uploads Square whenever Clay is current and swaps back to the user's own
  selection on leaving; Draw/Mask/Paint keep the full picker unchanged.
- **Squircle mystery solved:** the square stamp spans the full dab diameter, so its
  corners sat at ~1.3× the dab radius — past the kernels' `dist >= radius` gate, which
  cut them off — and the radial falloff faded whatever corner area survived.
- Fixes, two-pronged: the Square preset is now **inscribed in the dab circle** (outer
  extent 0.70, corners at 0.99R) with a tight ~2.5-texel anti-aliased edge at 256²
  (was a wide blur at 128²); and Clay **skips the radial falloff entirely when
  stamping** (`draw_accum` GLSL + WGSL, gated on `P.clay && AP.enabled`) so the layer
  face is flat and the corners don't fade at the rim. Trade-offs: hardness no longer
  affects Clay's edge (the stamp *is* the edge), and the square reads slightly smaller
  vs the cursor circle — the price of real corners.
- **Rake:** the square turns to follow the stroke direction — travel between dab
  anchors projected into the stamp plane gives a target angle, eased 25% per dab along
  the shortest arc so curves steer it instead of snapping it. Sub-2%-of-radius moves
  keep the last angle (no resting-pen jitter); the first dab snaps straight to the
  first real direction. Clay-only, CPU-side (one atan2 + one cos/sin per dab).
- Scaffold: `InputState::stamp_spin_deg` — a fixed rotation offset on top of the rake
  (0° = edge leads like a trowel, 45° = corner leads like a plough). No UI yet; the
  spin dials come later.

## 2026-07-21 — Facing gate is a ramp, not a wall (reverted 2026-07-24 — pits survived)

- **Grazing-angle strokes tore sharp one-vertex pits along ridges.** Brushing across a deep
  V with the camera tilted against it left hard little holes on the flank whose normals had
  swung toward the horizon. Cause: the facing gate was a hard cutoff —
  `if (facing < facing_threshold) return;` — and `facing_threshold` defaults to **0.0**,
  which is *exactly the silhouette*. Head-on that boundary sits harmlessly out at the edge
  of the model, but tilt against a ridge and it runs straight down the middle of the stroke:
  the near flank takes the full dab, the far flank takes literally nothing, and the pit is
  the untouched vertices left behind while everything around them rose. One vertex wide,
  hence the sharpness.
- Now a `smoothstep` ramp over `FACING_BAND = 0.25` (cosine terms, ~15° either side of the
  silhouette) multiplied into the dab weight. Verts below the threshold still deposit
  nothing, so no back-face sculpting creeps in — only the ones just above it fade in.
- **Draw/Clay/Inflate only.** `crease_accum` and `pinch_accum` carry the identical binary
  test and were deliberately left alone (Crease was tuned the day before). That makes Crease
  a useful control: if it still tears on a grazing ridge while Draw doesn't, the diagnosis is
  confirmed and those two can be ramped the same way.
- **Not yet verified in-app** — shipped to itch as v30 (`v0.1.28`) but not sculpt-tested.
  Both shader compilers accept it (Tint clean in-browser, glslang clean on GL). Expected
  trade-off to watch for: strokes fade slightly as they approach any silhouette. Too soft →
  lower the band; pits still appear → raise it, or the facing gate wasn't the whole story.

## 2026-07-21 — Undo/redo clamped to Edit mode

- Undo/redo is **per-entity sculpt history**, so outside Edit mode there's nothing it can
  correctly revert — insert placement, selection and object transforms push no entries,
  and firing anyway reverted an unrelated older stroke. `Ctrl+Z`/`Ctrl+Shift+Z` outside
  Edit mode are now a no-op with a short "Undo only works in Edit mode (1)" notification.
  Inside Edit mode nothing changes. Real scene-level undo is road2v2 backlog item 4.

## 2026-07-21 — Clay fixes: WGSL keyword, cold start, real area normal

- **Draw / Clay / Inflate were dead on the web build** (itch v27). Clay's new branch
  opened with `let target = ...` and **`target` is a reserved keyword in WGSL** — Tint
  threw out the whole `draw_accum` module, and those three brushes are the only ones
  that dispatch it. glslang and naga both accept the word, so the GL build *and* the
  native wgpu-native build were clean: **only a browser can catch this class of bug.**
  Renamed to `target_h` in both shaders (lockstep).
  - Worth remembering how it hid: on WebGPU an invalid shader still returns a *non-null*
    pipeline handle (an error object), so `has_draw()` stayed true and the app logged
    `draw_accum pipeline compiled` while dispatching into a dead module. The "handle
    stays 0 → silent early return" reasoning only holds on GL.
- **Clay did nothing until another brush had been used.** `BrushStroke::begin()` only
  snapshotted the stroke normals for DRAW/INFLATE/CREASE/PINCH; Clay wasn't on the list.
  That call is what *creates* the buffer, and `dispatch_draw_accum` bails when its handle
  is 0 — so Clay was inert from a cold start, then ran on another brush's **stale** frozen
  normals once one existed. Added `BrushType::CLAY` to the snapshot list.
- **The area normal is now an actual area normal.** `cyl_axis` was documented as one but
  came from a *single* normal texel under the cursor, so Clay's plane snapped to whichever
  facet that pixel hit — which is what folded a crease where two differently-directioned
  strokes crossed. New `Renderer::sample_area_normal()` averages the normal texels over a
  disc at **0.6× brush radius**, falloff-weighted, skipping background texels; Clay levels
  across both strokes instead of picking one. Sampling deliberately smaller than the dab:
  averaged over the full footprint the plane stops following curvature and large dabs
  flatten what they should follow.
  - Draw/Inflate/Crease and the alpha-stamp orientation still use the point normal — they
    displace *along* it rather than measuring height *against* it, so averaging would only
    soften the tip. One line to widen it later.
  - Free on the web path (taps come from the already-resident plane cache). On GL it's one
    **region** read per dab into a persistent scratch buffer, capped at 48 px — not a
    per-tap loop, since each `sample_normal` there is its own `glReadPixels` sync. No
    per-dab allocation on either path.
  - Not done: the area *centre*. The plane's tilt is stable now but it still anchors at the
    exact hit point, so its height wobbles slightly per dab. Next lever if repeat passes
    don't settle flat.

## 2026-07-21 — Clay brush (road2v2)

- **New Clay brush (`T`)** — builds volume in flat layers instead of amplifying the
  form that's already there. Draw is a *relative* displacement ("move by `disp * w`"),
  so a hollow under the dab stays a hollow and existing curvature rides bodily upward.
  Clay is *absolute*: it takes the plane sitting `disp_amount` above the anchor along
  the anchor normal, measures each vert's signed height `h` above it, and moves by
  `(target - h) * w` **clamped to the stroke direction**. Verts below the plane rise to
  meet it (hollows fill), verts already proud of it don't move (detail survives), and
  repeat passes settle at the plane rather than growing without bound. Ctrl inverts the
  clamp to shave flat layers off.
- Because it converges on a target it can't overshoot, so it's deliberately **excluded
  from `MOUSE_STRENGTH_SCALE`** — same reasoning as Smooth/Mask/Paint.
- Rides the existing draw kernel end to end: same accum/symmetrize/apply/mirror/mask/
  undo path, no new pipeline. The `clay` flag took the draw UBO's `_pad0` word, so the
  block stays 112 B; `draw_accum.comp` and `.wgsl` updated lockstep.
- Strength reads as layer **thickness**, scaled `0.12` against Draw's `0.5` (a plane
  height wants a much smaller number than a per-dab push). Defaults: strength 0.6,
  hardness 0.85 — the wide flat core is what makes it read as a packed slab.
  Brush-alpha enabled, so stamped/square alphas stack on top.

## 2026-07-21 — Brush feel: mouse strength offset + crease fixes (road2v2)

- **Mouse strokes no longer land at full nominal strength.** With no tablet the
  pressure term was pinned to exactly `1.0`, so every mouse dab hit at the brush's
  full setting — while a pen stroke spends most of its length well under 1.0, which
  is what the defaults were tuned against. A single `MOUSE_STRENGTH_SCALE` (0.6)
  now scales the no-tablet path (also taken when pressure is toggled off with `K`).
  Applied only to the additive-displacement brushes — Draw, Inflate, Crease, Pinch —
  since they accumulate without bound and overshoot. Move/Limb read strength as a
  cursor-tracking ratio, and Smooth/Mask/Paint converge on a target, so full strength
  there just settles sooner rather than going too far. Tablet path is untouched.
- **Low-strength creases keep their edge.** Crease depth and its tangential pinch
  both scaled linearly with strength, so a weak stroke came out shallow *and* wide —
  a Draw-like dent. Sharpness is depth over width, and the width is set by how far
  the pinch gathers vertices in absolute terms, so it was silently riding on
  strength. Pinch now follows `sqrt(strength)`: the profile survives down low and
  still fades to nothing at zero. Full strength is mathematically unchanged.
- **The crease brush no longer drags topology along its own path.** The pinch pulled
  each vertex toward the current dab's *centre point*, so as dabs marched along the
  stroke they kept yanking the same vertices further down it — catching existing
  detail and reshaping it along the path. The stroke axis (from the previous dab's
  anchor, flattened into the tangent plane) is now projected out of the pinch, leaving
  a pure squeeze onto the ridge line. `stroke_dir` rides in the crease UBO's three
  old pad words as loose scalars, so the block stays 112 B; `crease_accum.comp` and
  `.wgsl` updated lockstep. First dab of a stroke has no axis yet and falls back to
  the old behaviour.

## 2026-07-20 — Level-switch residency dedupe (GPU→GPU copies)

- **The re-upload half of a warm level switch is gone.** After a GPU cascade
  replay, the target level's positions, normals, indices, CSR adjacency, disp,
  and frames were all re-uploaded from CPU into the working VBOs and compute
  SSBOs — ~80 MB per switch at L8 that was already sitting in VRAM. They now
  fill by device-local `copy_buffer` from the replay scratch and the cached
  level tables (`[residency] ... via gpu copy` prints). A one-shot handoff
  token guards every copy (armed by the replay, consumed by the same switch,
  size-checked, cleared by any CPU-path cascade), so a stale scratch can never
  reach a later rebind; CPU stays the storage authority everywhere.
- **Pick-mesh static attributes are grow-only.** The screen soup's triid/bary
  arrays are a pure function of the triangle index — revisiting a level now
  uploads nothing (previously ~47 MB re-sent per switch at L8), growth fills
  only the tail.
- **`splice_active` reuses the cascade's CSR + normals** instead of a full
  CPU `build_adjacency` + `recompute_normals` (which threw the replay's
  normals away).
- Measured warm ascents (Vega 8, wgpu): L6→L7 124 ms, L7→L8 488 ms, L8→L9
  2.7 s end-to-end; the debug build confirms the copied disp mirror is
  bit-identical to CPU truth (`max|err|=0`) and the replay epsilon check is
  unchanged. The `[multires] switched` line now prints total switch time.

## 2026-07-20 — Multires level switch replays on the GPU

- **Warm level switches now run as compute kernels** (both backends, GLSL +
  WGSL): per pass, Loop relocation + stencil midpoints + displacement apply
  over the cached topology, full-mesh normals at the top, one readback of the
  final level. Per-level topology tables stay VRAM-resident for the locked
  lifetime (keyed by a new `lock_stamp`); disp/frames/base re-upload each
  switch, so the CPU stays the storage authority and projection/undo/load need
  no GPU invalidation. The GPU replay itself runs ~70–120 ms at L8 (1.3M tris)
  vs 400–1400 ms for the CPU replay; remaining switch cost is CPU-side lazies
  (post-projection mirror rebuild, topology copies, rebind uploads).
- **Tangent frames rebuild on the GPU when stale.** Sculpting at a level
  invalidates the frames of every level above; the cascade now recomputes them
  in-flight (pre-displacement normals pass + a `compute_frames` twin) instead
  of falling back to CPU — so the core "block low, ascend for detail" flow
  stays on the GPU. Only the target level's frames read back (brush disp
  encoding stays consistent with the built surface).
- **Fallbacks preserved**: cold cache, open meshes (boundary stencils),
  compute unavailable, or over device buffer limits silently use the existing
  CPU fast/slow replay (each prints a `[cascade-gpu] fallback:` reason). The
  `CHISEL_DEBUG_MULTIRES` build cross-checks GPU vs CPU replay every switch —
  epsilon-based now (GPU FMA rounding): `topo OK, max |d| ≤ 5e-7` at every
  level tested up to L9 (5.2M tris) on radeonsi.
- **Fixed a WebGPU crash at L9**: `screen_expand` (picking-soup rebuild)
  dispatched >65535 workgroups in one dimension at 5.2M tris — WebGPU's hard
  cap, tolerated by GL. Now splits into a 2D grid like the SDF kernels.
- **Fixed a crash on D/Shift+D mid-stroke**: level switches are now ignored
  unless the app is idle (the cascade rebuilt the mesh under the live brush).

## 2026-07-19 — Multires level-switch fast path (topology cache)

- **Warm level switches no longer replay the subdivision chain.** The stack now
  caches per-level topology — indices, CSR adjacency, and subdivision stencils
  (a pure function of base topology, so valid for the whole locked lifetime;
  warmed by the first slow cascade, cleared on lock). A warm Ctrl+D/Shift+D
  cascade replays positions through the stencils: no `loop_subdivide` edge
  hash-map, no `build_adjacency`, bit-identical output (verified: the
  `CHISEL_DEBUG_MULTIRES` build cross-checks fast vs slow on every switch —
  `topo OK, 0 pos differ, max |d| 0` at every level tested, up to 1.3M tris).
  Measured on build-gl: L8 (1.3M tris) 1479 → ~217 ms; L9 (5.2M tris)
  6323 → 1292 ms.
- **Shift+D auto-projection rides the same cache.** `project_down_to_level`'s
  capture and rebuild phases replay through cached stencils instead of
  re-subdividing (≈2.5× faster like-for-like; L9→L8 at 5.2M tris ≈ 3.2 s).
  Remaining cost is position-dependent work (normals, frames, disp rewrites) —
  candidate for threading/SIMD later if still felt.
- `loop_subdivide` can now emit a `SubdivStencil` (canonical numbering only)
  for cached replay; behavior unchanged when the out-param is null.

## 2026-07-18 — Web: fix session-bricking crash on project load (itch)

- **Fixed the `bufferOnUnmaps ... is undefined` TypeError** that killed the frame
  when loading models on the itch web build and left the session broken until a
  hard reload. Root cause: dropping an in-flight readback ticket (screen-plane
  re-kicks during load/level-switch) unmap-aborted a pending `mapAsync`; the
  emdawnwebgpu glue's late rejection handler then deleted the map-tracking entry
  of whatever buffer had reused that pointer, poisoning it permanently. Tickets
  dropped/taken mid-flight are now orphaned and reaped after the map settles
  (`webgpu_backend.cpp`) — no more aborts.
- **Post-link glue hardening** (`cmake/patch_webgpu_glue.py`, auto-run on the web
  build): the generated `chisel.js` mapped-range getter now recreates a missing
  tracking entry instead of throwing, so any residual glue race self-heals
  instead of frame-crashing.

## 2026-07-18 — Colour picker (eyedropper)

- **C in paint mode toggles a colour picker**: click the model and the pure
  stored albedo under the cursor (barycentric mix of the vertex colours — no
  matcap/shading baked in) becomes the active paint colour, then the picker
  disarms and the paint brush is back. C again or ESC cancels; the toolbar
  hint shows "C pick" / "C: picking...", and a "Picked #RRGGBB" toast confirms.
  Density target unaffected (no colour to pick on the heatmap — C is a no-op
  there). Outside paint mode C still switches to Crease — first deliberate
  per-mode shortcut split.
- While armed, the cursor becomes an **eyedropper glyph** (tip on the pick
  point, dimmed off-model) in place of the brush ring; the ring returns the
  moment the pick lands. Drawn via ImGui's foreground list, so it's identical
  on GL / WebGPU / web with no OS-cursor plumbing.
- Verified end-to-end with a scripted XTest run: paint red, pick white →
  #FFFFFF exact, pick the blob → its unshaded red, C-after-1 → Crease again;
  rerun after the cursor change confirmed dropper while armed, ring after.

## 2026-07-17 — Drag-and-drop open

- **Drop a `.chisel` / `.obj` / `.ply` onto the window** (native builds) to
  open it. A prompt guards the current sculpt: **Y** opens without saving,
  **N**/**ESC** cancel. (A "save & open" third option was built, then cut —
  two choices feel more natural.) Unsupported files get a notification
  instead of a prompt, and drops are ignored while another dialog is up.
- **No prompt on an untouched scene**: a drop on the default sphere (empty
  undo record, single mesh, never saved) opens instantly — there is nothing
  to protect.
- Verified end-to-end with a scripted XDND drop (open-discard and cancel)
  plus hand-testing of the fresh-instance instant open.

## 2026-07-16 — CLI open + subdivision cap flag

- **Open a file from the command line**: `chisel foo.chisel` (or `.obj`)
  loads it on launch, replacing the default sphere — the functional half of
  double-click file association. Rides the same first-frame import as the
  `CHISEL_AUTO_IMPORT` dev hook; a bad path shows a notification instead.
- **`--max-level=N`** raises the subdivision cap past L9 (up to 12) on
  native builds. Level switches, merge, and remesh get roughly 4x heavier
  per level, and the GPU-limit guard still refuses what the device can't
  hold. Verified: with `--max-level=5` the auto-subd hook stops at L5.
- README gains a "Command line" section documenting all flags.

## 2026-07-16 — Sculpt name in the info panel

- The bottom-right info panel now shows the current sculpt's filename at the
  bottom of the list under a "Filename:" label (basename, `.chisel` suffix
  stripped, truncated to fit). A never-saved sculpt reads
  **"Unsaved Project"**; the name updates on save/load and resets with a
  new sculpt.

## 2026-07-15 — Voxel merge chains the adaptive remesh

- **Merge output now follows the heatmap directly.** When any merged mesh
  carries a painted density field, the merge automatically chains the
  adaptive remesh — paint the heatmap, merge, and the result comes out
  density-adaptive in one go (no separate `/` press). Works for the
  single-mesh "SDF as auto-remesher" workflow too.
- New line in the merge dialog when density is painted: "Adaptive remesh
  after: ON/OFF (D toggles)" — defaults ON, opt out per merge.
- The chained pass runs through the normal remesh path: same GPU-limit
  guard (refuses with a toast instead of crashing the device), same
  spatial-mirror handoff. Merges with no paint anywhere are unchanged.
- Verified via `CHISEL_AUTO_DENSITY_MERGE=1`: merge carries the field
  (0.983/0.004 above/below), chained remesh restructures 135k → 202k tris
  following the paint, 0 unpaired mirror verts throughout.

## 2026-07-15 — Density paint (chunk 3 of 3): carry through the voxel merge

- **Painted density now survives the SDF voxel merge.** The merged mesh's
  vertices copy density from the nearest source vertex, riding the same
  world-space lookup that already carries vertex paint (one search, both
  attributes). Unpainted sources contribute neutral 0.5, so bridge surface
  between a painted and an unpainted blob comes out neutral. Merge a painted
  blob, hit remesh: the adaptive remesher takes over from there — red zones
  keep the merge's full resolution, green zones collapse to coarse.
- Merges with no density painted anywhere stay exactly as before (no field
  is created).
- Dev hook `CHISEL_AUTO_DENSITY_MERGE=1`: paints half/half, fires a mirror
  merge, prints the merged mesh's density means above/below the centroid
  (verified 0.981 / 0.006 on the default sphere at R=128).

## 2026-07-14 — Density paint (chunk 2 of 3): the adaptive remesher

- **Remesh now obeys the painted density field.** Target edge length becomes
  local: green (0) → auto target × coarse mult (default 2.0), red (1) → ×
  fine mult (default 0.5), interpolated in log-space so unpainted 0.5 lands
  exactly on today's uniform target. Split/collapse thresholds localize to
  the mean of the endpoints' targets; flips and relaxation are unchanged.
- **Gradient limiting**: before sizing, a grading pass (factor 1.3) sweeps a
  working copy of the field until no edge jumps more than 30% in target
  length — hard green/red boundaries get their yellow transition band
  manufactured automatically. The paint itself is never mutated.
- Two sliders in the density paint panel set what the painted extremes mean
  (green ×1–4, red ×0.2–1).
- **Guard**: before an adaptive remesh, the predicted triangle count is
  checked against granted GPU buffer limits (same check + toast as the
  subdivision guard) — a red-everywhere field can't crash the device.
- Fixed a chunk-1 gap: the remesh mirror step now carries density across
  seam-crossing splits and onto reflected verts (previously the -x half
  reset to neutral 0.5 on every remesh).
- Verified headless (new `CHISEL_AUTO_DENSITY_REMESH` dev hook): half-red
  half-green sphere remeshes watertight, dense/coarse halves differentiate
  ~2.8× in mean edge length with a smooth mid band, mirror stays fully
  paired, 311 ms for 5.1k→8.6k tris; refusal path verified under
  `CHISEL_LIMITS_MB=1`. An unpainted mesh remeshes exactly as before.

## 2026-07-14 — Density paint (chunk 1 of 3): the field + painting

- Paint mode gains a **Colour | Density** target. Density paints a per-vertex
  remesh-density field (0 = coarse, 1 = dense, unpainted = neutral 0.5) that
  the upcoming adaptive remesher will consume — artist paints where the
  triangle budget goes. While the density target is active the viewport shows
  the field as a green→yellow→red colormap instead of albedo; Ctrl lowers,
  Shift smooths, alphas apply, X-mirror works — the brush pair is a clone of
  the mask kernels (GLSL + WGSL).
- Full fidelity plumbing from day one: the field rides its own finest-level
  multires plane (like colour/mask since v0.1.18), survives level switches,
  subdivision, isotropic remesh (edge ops interpolate it), has its own undo
  category, and serializes in `.chisel` **v6** (older files load as unpainted;
  v6 files refuse cleanly in older builds).
- Not yet consumed: remesh output is unchanged until chunk 2 (adaptive sizing)
  lands. Headless tests green (`density-plane-test.cpp`: plane fold, cascade
  round-trip, empty-field invisibility, v6 byte-exact round-trip; both
  existing paint/mask tests still pass); density pipelines compile on GL,
  native WebGPU, and web.

## 2026-07-14 — Subdivision guard: refuse over-limit levels instead of crashing

- Going up a subdivision level now predicts the largest resulting GPU buffer
  (index/adjacency, tris × 12 B) against the limits the device actually
  granted, and refuses with a notification ("Subdivision would exceed GPU
  limits") instead of attempting the allocation. On WebGPU an over-limit
  buffer is a validation error that kills the whole device — this was the
  "browser tab dies at high subdivision" failure.
- Level-switch input queued while a slow level build froze the frame is now
  dropped: keymashing Ctrl+D can no longer stack a pile of multi-second
  builds behind the freeze.
- The granted device limits are captured at startup on both backends
  (`gpu::device_limits()`), logged at boot, and are what the guard checks —
  correct on discrete cards and UMA iGPUs alike. Dev hooks for testing:
  `CHISEL_LIMITS_MB=<n>` clamps the limits, `CHISEL_AUTO_SUBD=<n>` requests
  level-ups without the UI; verified live on GL and WebGPU (guard refuses
  L7→L8 under a 4 MB clamp, app keeps running).

## 2026-07-14 — Web: `~` debug console now works on itch

- The on-page debug console (quake-style `~` toggle) was gated behind a
  `?debug=1` URL param that itch's iframe never passes through, so it was
  dead exactly where devtools are least handy. The overlay is now always
  wired (hidden until `~`); `?debug=1` just auto-opens it at boot, and the
  panel keeps only the last 400 lines. Deployed to itch as 0.1.19-dbg with
  the paint-audit instrumentation baked in — a colour-jumble repro attempt
  on this build came back clean (native and web), so it stays live as a
  tripwire.

## 2026-07-12 — Colour-jumble hunt prep: upload clamp + paint audit logs

- Partial colour/mask VBO uploads now skip vertex ids beyond the current
  level's vertex count. Undo entries recorded at another level could hand the
  uploader out-of-range ids; on WebGPU an out-of-bounds buffer write is a
  validation error that can take down the whole GPU device (a candidate for
  the reported crash-like event). When the clamp fires it logs a
  `[paint-audit]` line — that alone confirms one of the jumble leads.
- `[paint-audit]` instrumentation for the colour-jumble live-debug session:
  every cascade logs its paint-plane sizes, every paint sync logs how many
  verts changed and how many descendants were re-interpolated, and every
  paint/mask undo apply logs the entry size and max vertex id vs the current
  vertex count. Visible in the browser console (F12) on the web build.

## 2026-07-11 — Full paint/mask fidelity across subdiv levels

- Vertex paint and the sculpt mask now keep their exact shape across multires
  level changes. Instead of folding down to the base cage and interpolating
  back up (which clamped everything to ~base resolution on a down-and-up round
  trip), one array at the stack's finest level carries paint for every level —
  canonical Loop numbering nests vertex ids, so a coarser level is simply a
  prefix of it. Fine-level detail survives level switches untouched.
- Coarse repaints still cover cleanly: before each cascade the working surface
  is diffed against the stored plane and only the descendants of changed verts
  are re-interpolated — no stale speckle over repainted regions, no blur
  anywhere else.
- Mask clear/invert stay consistent with the fine plane (clear drops it
  entirely; invert flips it elementwise — exact, since midpoint averaging is
  linear).
- Project format bumped to v5: the paint planes are saved per locked mesh, so
  fidelity now survives save/load too. Older files load as before at
  current-level fidelity.
- Fixed along the way: on multi-entity level switches the active entity kept a
  stale wrong-sized colour array (same latent bug the mask had before v0.1.17).

## 2026-07-11 — Mask persists across subdiv level changes

- The sculpt mask now survives multires level switches (D / Shift-D), riding
  the same rails as vertex paint: it's folded into the multires base before a
  cascade and carried up through Loop subdivision (originals keep their exact
  value, midpoints average their two parents). Previously any level change
  silently dropped the mask.
- Clearing the mask sticks: an empty mask clears the base copy too, so a
  cleared mask can't resurrect on the next level switch.
- Same-level rebuilds (undo below view level, projection) keep the mask
  verbatim — no interpolation blur where none is needed.
- Fixed along the way: on multi-entity level switches the active entity kept a
  stale wrong-sized mask; the cascade output is now authoritative.
- Same trade-off as paint (model B): mask detail painted at a fine level blurs
  to base resolution on a down-and-back-up round trip.

## 2026-07-11 — Alphas restricted to Draw/Mask/Paint; per-brush spacing

- Brush alphas (stamps) now apply to Draw, Mask, and Paint only. Every other
  brush always runs the classic round falloff — a stamp picked while painting
  no longer leaks into Crease/Pinch/Inflate/Smooth and wrecks their strokes.
  The toolbar alpha picker is hidden for non-alpha brushes; the selection is
  kept, so it's right where you left it when you return to an alpha brush.
- Brush spacing is now a per-brush setting (was global), joining strength and
  hardness in the per-brush stash/restore on every brush switch and smooth-lock
  toggle. Stamp-heavy Paint can keep wide spacing while Draw stays dense.
  Held-Shift transient smoothing now uses Smooth's spacing mid-stroke too.

## 2026-07-08 — Fix: Linux AppImage "Failed to create window" on rolling distros

- The AppImage's lib-bundling step (`linux.yml`) copied every non-allowlisted
  `ldd` dependency into `usr/lib`, which swept in `libstdc++.so.6` + `libgcc_s.so.1`
  from the Ubuntu 20.04 build container. `AppRun` puts `usr/lib` first on
  `LD_LIBRARY_PATH`, so that old libstdc++ (GLIBCXX_3.4.28) shadowed the host's
  newer one — and Mesa's DRI driver, dlopen'd during GL-context creation and built
  against the host libstdc++, then failed to load → `glfwCreateWindow` returned
  NULL → "Failed to create window" on any distro newer than the build container.
- Fix: never bundle `libstdc++`/`libgcc_s` (standard AppImage practice). Building
  on 20.04 already floors the required GLIBCXX low enough for every current host to
  satisfy from its own system copy. Windows/web builds were unaffected.

## 2026-07-08 — Brush alphas (stamp textures) for every dab brush

- Brushes can now be modulated by a grayscale alpha "stamp": the sampled alpha
  multiplies the brush falloff per vertex, so the dab takes the texture's shape
  and intensity. Applies to draw, crease, pinch, smooth, mask, and paint — every
  falloff-computing dab kernel, GL and WebGPU in lockstep. (Move/limb are drag
  tools, not stamps, so they're excluded by design.)
- Toolbar picker (Edit mode): Round + built-in presets (Soft / Ring / Square /
  Grunge), plus a "＋" swatch that loads any grayscale image (PNG/JPG/TGA/BMP via
  stb) as a new pool entry. Round = no stamp (classic radial brush). Shares the
  "pool" UI pattern with the insert-mesh shape picker.
- Implementation: a single shared binding pair — one SSBO for the selected
  bitmap (BIND_ALPHA_TEX=40) + a 48-byte per-dab stamp-frame UBO
  (BIND_ALPHA_PARAMS=62) — added only to the deposit kernels, so no existing
  Params UBO layout changed. The stamp plane is the surface tangent plane at the
  anchor, screen-aligned via the camera basis; mirror-side dabs reflect the
  frame across X. New files: brush_alpha.{h,cpp} (pool + stb load),
  compute_alpha.cpp (buffers + per-dab frame upload).
- Custom-image loading works on both targets: native file dialog on desktop,
  and on web the browser's `<input type=file>` picker (twin of the import
  bridge — bytes land in MEMFS, decode via stb, join the pool). Verified in a
  local browser build. Presets are procedural, so they ship as zero bytes and
  work everywhere.

## 2026-07-08 — Import: "Append to scene" option (add as new object)

- The import file dialog now has a side-panel "Append to scene" checkbox. On:
  the loaded OBJ/PLY is added as a new scene entity at its authored scale,
  leaving existing objects, the camera, and their undo untouched (same commit
  path insert uses: add_preview → commit_preview → multires/mirror init). Off:
  unchanged replace-scene behaviour. .chisel projects always replace.
- Reuses the existing Mesh::import_obj/import_ply parser (fan-triangulates
  quads/n-gons) — no second importer, per the "extend, don't duplicate" call.
  Reposition an appended object with Select mode.
- Caveats: import is literal (no vertex welding), so a seamed OBJ export comes
  in non-watertight; the web file picker can't host the checkbox, so append is
  native-dialog only for now.

## 2026-07-08 — Insert: primitive shape pool (sphere / box / cylinder)

- Insert mode now spawns a box or cylinder in addition to the sphere. A
  Sphere/Box/Cylinder picker of small vector-icon swatches (drawn like the paint
  colour boxes — filled disc, isometric cube, capped cylinder) appears in the
  toolbar while Insert mode is active and drives which primitive the next click
  places. The swatch style is deliberately distinct from the text mode-buttons
  so it reads as a picker rather than blending into the row above it.
- Box and cylinder are generated procedurally (`box_primitive` /
  `cylinder_primitive` in sphere.cpp), matching the icosphere approach: welded,
  watertight, triangulated, and normalised to the same unit bounding-sphere
  radius so insert-mode radial scaling behaves identically across shapes.
  Verified closed-manifold (0 boundary/non-manifold edges), outward winding,
  and outward normals via a standalone geometry test.
- InsertController now stores canonical vertex *positions* (was normalized
  directions, which would have spherized a box/cylinder) and scales them
  uniformly on drag — the sphere path is unchanged. Snap-to-centre, mirror
  symmetrize, and multires lock are all shape-agnostic and unchanged.

## 2026-07-08 — Web: swallow Alt so it can't pop Firefox's menu bar

- Windowed (non-fullscreen) Firefox activated its menu bar on a bare Alt tap,
  stealing keyboard focus from the canvas — it took a second Alt to get it
  back. The shell now preventDefaults Alt on both keydown and keyup while the
  page is focused and not fullscreen (Firefox arms the menu on Alt keyUP).
  Mirrors the existing F-key suppressor: preventDefault only, no
  stopPropagation, so GLFW still sees Alt and Alt-modified brush gestures keep
  working. Guarded by document.hasFocus()/fullscreenElement so it never fights
  the browser when the app is backgrounded or fullscreen.
- Unverified locally (no emcc/node in this env); confirm on the itch build.

## 2026-07-08 — HUD: toolbar box to bottom-right, version folded into the header

- The black toolbar/info panel moved from the bottom-left corner to the
  bottom-right. Its header now reads "CHISEL <version>" — the version sits next
  to the logo, smaller (1.1× vs 1.5×) and dimmer. The version string strips the
  leading 'v' and the git-describe suffix (-N-gHASH), so a local build reads
  like a clean tag (e.g. 0.1.13) and CI-tagged builds show the tag as-is.
- Removed the standalone bottom-right version readout (draw_version) — it now
  lives in the box.

## 2026-07-08 — Reverse pinch biased subtractive (asymmetric flatten)

- The reverse-pinch (Ctrl/subtract) branch used to be a symmetric flatten: it
  pulled every vert onto the anchor's tangent plane, raising the valleys as much
  as it lowered the peaks. On a convex form the neighborhood sits below that
  plane, so it built a plateau *on top* of the surface — additive. Reworked the
  `pinch_amount < 0` branch of pinch_accum (both wgsl + glsl twins) into an
  asymmetric flatten: cut plane sunk a touch below the anchor (0.08·radius),
  peaks above it shaved at full strength, valleys below filled at only 0.4×.
  Nets subtractive (scrape-like) while keeping the flatten feel. Forward pinch
  untouched. Tuning knobs: `depth` (0.08·radius) and the 0.4 valley factor.

## 2026-07-07 — SDF merge: anti-pimple field smoothing

- Merge output used to carry a uniform sprinkle of voxel-scale bumps
  ("pimples"): the distance field is exact at grid corners but trilinear
  between them, so the zero level set scallops at lattice frequency — and the
  relax faithfully reprojects every vertex back onto that lumpy surface, so it
  could never fix them. Now fixed at the source: smooth_field_band() runs two
  gentle Jacobi blur passes over the in-band field corners (off-band sentinels
  excluded) right after the sign flood-fill. 1–3-voxel bumps flatten out; the
  large-scale form is untouched (sub-voxel shrink). All merge flavours benefit
  (MC, Surface Nets, mirror, subtract), and the cross-field Hessian gets
  cleaner curvature directions from the smoother field as a bonus.
- Tuning knobs at the call site in the Mesh phase: passes (2) and blend (0.5).

## 2026-07-07 — Wireframe overlay (Y): antialiased fat lines, auto-rebuild, new colour

- The Y-key wireframe now auto-rebuilds when the topology changes underneath
  it (multires level switch, remesh, merge): stale-cache guard on the tri
  count in the draw + invalidate on every full mesh upload. No more toggling
  Y off/on after a rez change.
- Lines are drawn as screen-space ribbons expanded in the vertex shader — no
  vertex buffer, edge pairs pulled from SSBOs by vertex id — with an ~1px
  alpha feather in the fragment stage. Antialiased at any width on EVERY
  backend; the browser build gets thick lines for the first time (WebGPU has
  no native line width, GL wide lines are capped/deprecated).
- 3px base width, swelling up to 2.5× as the model's projected diameter
  shrinks below ~600px, so the wireframe stays readable zoomed out.
- Colour: Aegean blue with a cypress-green tinge (0.08, 0.33, 0.42). Edge
  list deduplicated (shared edges used to double-blend their AA fringes);
  the anti-z-fight depth bias moved from glPolygonOffset into the shader
  (the geometry is fill now, and it's backend-portable).

## 2026-07-07 — SDF merge: cross-field flow (quad-remesher-style edge alignment)

- The post-merge relax is now steered by a curvature-aligned cross field:
  principal directions come straight from the SDF Hessian (we own the signed
  field — no noisy mesh-based curvature estimation), smoothed as a 4-RoSy
  field so its singularities (the poles) migrate to curvature concentrations.
  That's the quad-remesher pole-placement effect, emerging from smoothing
  rather than from any explicit placement step.
- relax_to_field gained a confidence-weighted alignment force: 1-ring edges
  are pulled onto the nearest cross axis while every pass still reprojects
  onto the zero level set — silhouette and watertightness untouched by
  construction. Umbilic/flat regions (confidence → 0) behave exactly as
  before, so a sphere merge is unchanged.
- New valence-flip pass between the two relax halves (target valence 6
  interior / 4 on the mirror seam) with existing-edge + fold-over guards.
  Flips move no vertices, so mirror pairing (position-based) and the H-D
  watertight gate are unaffected. Validated standalone: torus with randomized
  diagonals — 337 flips, valence energy 1154 → 248, still manifold and
  orientation-consistent.
- Both merge paths get it (mirror-MC relaxes the +x half pre-reflection;
  faithful and SN-mirror relax the whole mesh). Console: "[sdf-flow] ...
  N valence flips".

## 2026-07-07 — Fix: masked iso remesh — border crunch gone, watertight at the mask patch

- Mask-border crunch fixed, three parts: (1) collapse can now eat border
  slivers — a free vert collapses INTO a mask pin instead of the old blanket
  guard that blocked every collapse near the border (only splits were legal
  there, so crunch accumulated); (2) fully-masked verts (mask >= 1.0) are hard
  pins and the smooth weight is mask-proportional (1 - mask) instead of the
  2-ring quantized ramp that hit zero exactly where the border needed
  relaxing; (3) the selection border is frozen at remesh entry (binarized
  sel_mask carried through splits/compaction) — split-midpoint mask averaging
  used to shift the border every iteration, so the loop rarely converged
  early. Masked remeshes are faster now for that reason.
- Crack fixes at the preserved mask patch (the "cracked tris on the left"):
  the mirror step carries fully-masked tris as "present on both sides", which
  is only true if the protected tri set never changes during the remesh. Now
  enforced: a collapse may not rewire a falloff tri into an all-masked one,
  fully-masked edges are never split (was possible on the seam), and
  seam-decimation collapses skip masked seam verts. Masked spatial pairing is
  closest-first and one-to-one (an orphaned border vert mints a mirror vert
  instead of grabbing a neighbor's twin). Where the mask crosses x=0, a
  clipped neighbor's cut vert on a shared straddling edge left a zero-width
  T-junction slit — protected tris are now stitched at the same cached cut
  vert.
- Remesh self-audits watertightness (pre- and post-mirror) and prints any
  open edges with position + mask class; confirmed watertight on masked +
  mirrored + seam-crossing remeshes at 5k and 22k tris.
- Pushed to itch as 0.1.14-remesh1 after local validation (audit clean,
  mirror map fully paired post-remesh). Push now stages only the web files
  (html/js/wasm/data + assets) — earlier pushes shipped the whole build dir,
  CMake droppings included.

## 2026-07-06 — Fix: web shortcut capture is now keyboard-layout independent

- The browser-shortcut suppressor matched on e.key, so under a non-Latin
  layout (e.g. Greek) Ctrl+D arrived as 'δ', missed the list, and Chrome
  bookmarked the page. Now matches on e.code (physical KeyD/KeyS/…) — same
  shortcut set, same Shift+Z redo exception, devtools untouched. Confirmed
  live on itch (0.1.14-seamtest2) in both English and Greek layouts.

## 2026-07-06 — Fix: X-mirror seam zipper — systemic symmetry enforcement

- The midline seam no longer breaks under sculpting (the pinched sliver /
  zipper band that smoothing amplified). Root cause was structural: the mirror
  map self-mapped unpaired verts identically to seam verts and was rebuilt
  from sculpted positions, so any drift got reclassified into a class the
  mirror machinery ignores — permanent, invisible, self-amplifying.
- Fix, two parts: (1) persistent 3-class mirror map — unpaired verts now carry
  an explicit sentinel, and the map only rebuilds when topology actually
  changes (stamped via build_adjacency), never from position-only edits;
  (2) new mirror_project kernel (GLSL+WGSL) runs after every geometry dab and
  the pen-up autosmooth, projecting touched verts back onto exact symmetry:
  seam verts snap to x=0, pairs average with their reflected twin, fully
  masked verts stay pinned. One sink corrects all producer kernels instead of
  per-brush symmetry patches. Confirmed on the itch web build
  (0.1.14-seamtest1): the draw+smooth midline repro holds clean.

## 2026-07-06 — Build: default to Release when no build type is set

- build-gl and build-wgpu had an empty CMAKE_BUILD_TYPE, i.e. -O0 — all
  CPU-side mesh/brush code ran unoptimized (the "perf feels slow" report).
  CMakeLists now defaults an unset build type to Release with a status
  message; both native trees reconfigured and rebuilt. Web build was
  already Release and is unaffected.

## 2026-07-06 — Fix: centered inserted meshes X-locked without catching mirrored pairs

- Select-move classified "centered" purely by bounding centre at x≈0, which is
  also true for a symmetrized pair — so pairs were wrongly X-locked (symmetry
  off) instead of translating freely. Now the plane test also checks whether
  geometry is continuous across x=0 (any triangle touching/crossing the plane):
  centered single meshes are X-locked regardless of the symmetry toggle; pairs
  keep the mirrored lobe spread/converge with symmetry on and translate freely
  with symmetry off. User-confirmed.

## 2026-07-06 — Fix: mask undo chronology + smooth gesture now smooths the mask

- Shift-smooth while the mask brush is active ran the GEOMETRY smooth, but pen-up
  commits undo entries by brush type (MASK → mask deltas only) — the geometry edit
  was never recorded, so Ctrl+Z skipped it and "ate" earlier strokes, and the edit
  itself was permanently un-undoable.
- Smooth gesture in mask mode now blends mask values toward the 1-ring neighbour
  average (new mask_smooth GLSL+WGSL kernel pair, modeled on the paint-blend one):
  softens mask outlines, never touches geometry. Degrades to the old geometry
  smooth when compute is unavailable, same as paint.
- Structural plug: pen-up now commits an undo entry per category the stroke
  actually changed (geometry / mask / colour), not what the brush type claims.
- Undo console trace now labels MASK/PAINT entries (previously printed as STROKE).
- User-confirmed: mask-smooth blurs, undo with mask is chronological.

## 2026-07-06 — Web: cursor hides while sculpting; F-keys no longer leak to the browser (v0.1.13)

- The web build now hides the mouse pointer during sculpting, matching native
  (Emscripten GLFW lacks GLFW_CURSOR_HIDDEN — the canvas CSS cursor is driven
  from the same condition instead; visible again over UI panels and dialogs).
- F1–F3/F9/F10 browser defaults are suppressed in the shell. F3 opened the
  find-in-page bar, which stole keyboard focus — that's why F1 worked once,
  then opened browser help after an F3. User-confirmed fixed on live itch.
- v0.1.13 pushed to itch (html5) + tagged.

## 2026-07-05 — Docs: README rewritten + full MANUAL.md; repo merge; v0.1.12 live

- README rewritten as the go-public front door: play-now itch link up top, one
  codebase / three targets (GL, native WebGPU, web), cross-platform .chisel files,
  current feature list (8 brushes, paint mode, boolean subtract, Surface Nets,
  per-object undo), real build commands, refreshed AI-credits table.
- New MANUAL.md: full controls/workflow reference; README links to it. All facts
  verified against source (redo is Ctrl+Shift+Z only; paint does live on the
  multires base cage).
- Repo merge: chisel-webgpu history fast-forwarded onto `t4paN/chisel-sculpt`
  (canonical again); GL-era tip preserved as `native-gl` branch + v0.1.5 release.
- v0.1.12 pushed to itch (html5) and released on GitHub (AppImage + Windows zip):
  cross-platform .chisel v4 + camera zoom fix now live for web players.

## 2026-07-05 — Fix: camera sliced the model open when zooming close (WebGPU backends)

The ortho camera's near_plane=-100 lets GL draw everything up to 100 units behind the
camera plane — that's why you could never zoom *inside* a model. WebGPU clips NDC z in
[0,1] (GL: [-1,1]) and the shaders got the GL-style matrix raw, so behind-plane
geometry landed at negative depth and was discarded: the camera plane itself became
the near plane, slicing the mesh open on close zoom. `get_projection_matrix` now
remaps the z row (z' = 0.5z + 0.5w, the standard GL→WebGPU conversion) under
CHISEL_BACKEND_WEBGPU; GL builds unchanged. User-confirmed: zoom behaves like the old
GL builds again on web + native wgpu.

## 2026-07-05 — Cross-platform .chisel compatibility: canonical multires numbering, format v4

Root cause of "old multires models shred on web": `loop_subdivide` numbered its
edge-midpoint vertices in `std::unordered_map` iteration order — a stdlib detail, so
native (libstdc++) and web (Emscripten libc++) produced different vertex numberings.
Multires disp layers are indexed by those numbers and persist in .chisel files, so a
file opened on the other platform decoded its displacements against the wrong
vertices: spikes where displacement was strong, fine where it was ~zero. Each platform
was self-consistent (files round-tripped locally), which is why it hid — and why a
web-saved scene opened in old native GL shredded only the active entity (the only one
with nonzero disp layers).

- `loop_subdivide` now numbers midpoints canonically (sorted edge keys): the whole
  cascade is bit-identical on every platform (verified — native and web produce
  identical FNV checksums for subdivision, frames, and cascade output).
- .chisel format v4 (byte layout unchanged): marks disp layers canonically numbered.
- v≤3 loader: replays the cascade under the legacy numbering, self-validates against
  the current-level surface cached in the file, then re-encodes every layer to
  canonical — existing libraries migrate transparently on their origin platform, and
  the next save writes portable v4.
- v≤3 file on a *foreign* platform: validation catches the mismatch; the cached
  surface (always correct) is kept and the stack is flattened at the current level,
  with a notification — no silent shards, OBJ/re-save escape hatches intact.
- Dev hook: `CHISEL_AUTO_IMPORT=<path>` imports a file on the first frame.

Verified with knavi1.chisel (v3 native-born, base L4 + one layer, sculpted at L5):
native migrates (mirror rebuild 0 unpaired, matches pre-fix baseline bit-for-bit);
web takes the flatten fallback with correct geometry (0 unpaired).

## 2026-07-04 — WebGPU refactor complete; backwards save/load compatibility intact

All three targets (web / native WebGPU / native GL) now build and run from the one
codebase. Save/load and import kept working across every version along the way —
models from the earliest saving builds still open fine on the live itch.io deploy.

## 2026-07-04 — Fix: native WebGPU build crashed on startup (wgpu-native panic)

`build-wgpu/chisel` aborted right after the first frame: `staging_release` verified
buffer idle-ness with `wgpuBufferGetMapState`, which is an unimplemented panicking stub
in wgpu-native (fine on web via Emscripten). Dropped the runtime query — idle-ness is
already tracked by the ticket's `done` flag; `ticket_take` now destroys instead of
pooling a staging buffer whose map callback hasn't landed (same rule as `ticket_drop`).
Confirmed: native wgpu build starts and sculpts normally.

Same day: full-app GL backend re-validated on this tree (`cmake -B build-gl
-DCHISEL_GPU_BACKEND=gl`) — built clean first try, user-confirmed working in-app. All
three targets (gl / native wgpu / web) now green from the one codebase.

## 2026-07-04 — itch.io feedback round 1: CLOSED (all confirmed on live v0.1.11)

User confirmed on the live itch deploy: save/open round-trip works, exports carry real
stroke volume, insert-mesh places + prompts correctly, and a triple multi-mesh SDF merge
(two centered + mirrored) works in-browser. showSaveFilePicker is indeed blocked by
itch's cross-origin iframe — saves fall back to the plain download + ImGui name prompt,
accepted as the itch behavior. All 6 round-1 reports fixed and verified; perf is good up
to ~300–500k tris on a modest machine (browser-tab RAM is the ceiling, not GPU).

## 2026-07-04 — Fix: mesh export shipped stale geometry ("spheres with normal maps") + web save gets the browser's real save dialog

Exported .obj/.stl/.ply had no stroke volume — silhouette stayed the base sphere while
the normals carried sculpt detail. Root cause: GPU-resident sculpting/undo leave the
CPU-side `mesh.pos` stale; project save pulls the live surface back via
`scene.materialize_active_cpu()` before writing, but the export path never did — on
native OR web (latent native bug too, exposed by the web round-trip test). Fix:
materialize before export on both paths. Also: `web_download_file` now tries
`showSaveFilePicker` first — the browser's real save dialog with folder browsing and an
editable, prefilled name (user request) — falling back to the plain anchor download when
the API is missing (Firefox/Safari) or refused (Chrome blocks it in cross-origin iframes,
which is how itch embeds games — so on itch it may still be a plain download; the
browser-side "Ask where to save each file" setting is the itch-proof alternative).
A user-cancelled picker saves nothing. **Needs in-browser confirm on itch (v0.1.11).**

## 2026-07-04 — Web save/open bridge: browser downloads + file picker [itch feedback, last of round 1]

The web build's file dialogs browsed Emscripten's MEMFS — an empty RAM disk that dies
with the tab; host files are invisible to it by browser design. Now (web only, native
ImGuiFileDialog untouched): **save/export** open a small name-prompt modal, write through
the normal writers into MEMFS, and hand the bytes to the browser as a download (Ctrl+S
re-saves under the same name, straight to download); **open/import** skip ImGui entirely
and fire the browser's own `<input type=file>` picker (.chisel/.obj/.ply) — the picked
file's bytes land in MEMFS, the normal loaders read them, then the RAM copy is freed.
Plumbing: `web_download_file` / `web_open_file_picker` EM_ASM helpers + a
`chisel_web_import_done` JS→C callback (needs `-sEXPORTED_RUNTIME_METHODS=ccall`);
the shared open/import processing got extracted into `do_import_path`, used by both
targets. The same `*_dialog_active` flags drive the web modals, so sculpt-input and
hotkey gating work unchanged. Bonus: with no ImGuiFileDialog references left in the web
path, the linker strips it + std::filesystem — wasm 2.2 MB → 1.8 MB. Boot-smoked clean
in WebGPU Chrome (all pipelines, zero errors); **needs in-browser confirm on itch
(v0.1.10)**. No IDBFS persistence by design (user decision 2026-07-04).

## 2026-07-04 — Fix (web): insert-mesh dead in browser — one-shot input flags eaten before consumers [itch feedback]

Insert mode couldn't place on empty canvas and the Y/N mirror prompt ignored keys — web
only, native fine. Root cause: `InputState::begin_frame()` cleared the one-shot event
flags (`mouse1_just_pressed`, `key_y_pressed`, `key_n_pressed`, …) at the top of the
frame. On native that's harmless — events arrive later in the frame via `glfwPollEvents`.
On Emscripten `glfwPollEvents` is a no-op; GLFW callbacks fire from DOM handlers *between*
rAF frames, so every press landed before the top-of-frame clear and was wiped before any
consumer ran (JS is single-threaded — eaten 100% of the time, not a race). Insert was the
sole consumer of these edge flags, which is why only it broke: empty-canvas placement
needs `ORBIT + mouse1_just_pressed`, the Y/N prompt needs `key_y/n_pressed`; on-model
placement worked because it keys off the level-state `drag_mode == SCULPT`. Fix: clear
the one-shot flags in `end_frame()` instead — set-after-clear, read-before-next-clear on
both targets. **Needs in-browser confirm on itch (v0.1.9).**

## 2026-07-03 — Fix: brush collided with ghost (undone) geometry after undo [itch feedback, top priority]

Sculpting over a previously-sculpted-then-undone area deflected strokes as if the undone
bumps were still there. Root cause: the brush picks depth/normal/tri-id from the offscreen
screen-buffer pass, which renders a **flat expanded "soup" copy** of the mesh
(`screen_vbo_pos/norm`, filled by the screen-expand compute) — and that soup was only
re-expanded on stroke commit / entity sync (`update_screen_positions`). The in-place
GPU-resident undo/redo writes the working VBO directly and never touched the soup, so
`render_screen_buffers` kept re-rendering pre-undo geometry into the pick planes: the
visible mesh reverted (matcap draws the live VBO), brush picking didn't. Fix:
`render_screen_buffers` now always re-expands the soup from the live working VBO first
(one tri-count/64 compute dispatch, idle-path only — the same pass the stroke path already
runs). Affects native GL/wgpu builds of this tree too, not just web. **Needs in-browser
re-confirm on itch.**

## 2026-07-03 — Fix (web): ImGui got the desynced pointer too — buttons/dialogs missed clicks [itch feedback]

The DOM-pointer fix (below) fed corrected CSS-pixel coords to the app's input only;
ImGui_ImplGlfw kept consuming GLFW's backing-store coords through its own chained cursor
callback, so subdiv +/-, undo/redo buttons and the file dialogs hit-tested against a
phantom cursor (offset grows with resize/itch scaling). Fix: on web the app re-takes the
GLFW cursor callback after ImGui init (`input_web_take_cursor_callback`) and
`chisel_set_pointer` feeds the DOM position to ImGui through
`ImGui_ImplGlfw_CursorPosCallback` — one position source for everything. Likely also fixes
the phantom `WantCaptureMouse` eating clicks (suspected cause of "can't place insert-mesh
on empty canvas"). **Needs in-browser re-confirm on itch, incl. insert-mode Y/N +
empty-canvas placement.**

## 2026-07-03 — Fix (web): S/A/W slider drags — grab jump, wrong scale, wandering cursor [itch feedback]

Three symptoms, one root: slider deltas came from GLFW's cursor callback (backing-store
space) while the drag anchor was the DOM-fed CSS position — the first callback delta was
`glfw_x − css_x` (instant value jump on grab), subsequent deltas were scaled by the
canvas/CSS ratio (needed a much bigger stroke), and with no pointer lock the OS cursor
wandered off while the ring stayed frozen. Fix: on web, slider deltas now come from the
DOM listener's `movementX` (CSS-consistent by construction) and the canvas grabs the
**browser pointer lock** for the drag (S/A/W/O keydown → `requestPointerLock`, key release
→ exit; Chrome restores the cursor to the grab point, matching the native warp-back). If
the browser refuses the lock, deltas still work — only the visible cursor roams. Slider
math extracted to `apply_slider_delta`, shared by the native GLFW path (behavior unchanged)
and the web feed. Files: `input.cpp/h`, `main.cpp` listener.

## 2026-07-03 — Fix (web): browser shortcuts fired during sculpting (F1 help, Ctrl+D bookmark, …) [itch feedback]

Emscripten's GLFW only `preventDefault()`s Backspace/Tab, so app-owned combos leaked:
F1 opened browser help, Ctrl+D (level up) bookmarked, Ctrl+S (save) saved the page. Added
a capture-phase `keydown` listener that `preventDefault()`s F1 and Ctrl/Cmd+`d s o i z y p`
(no Alt; Ctrl+Shift combos untouched except Shift+Z redo, so Ctrl+Shift+I devtools still
works). The app still receives the keys — preventDefault stops the browser default, not
propagation. Known open (itch feedback, needs design): the save/open dialog on web browses
MEMFS (`/home/web_user/Desktop/chisel-sculpts`) — saves vanish on reload and host files
are invisible; needs a download/upload bridge instead of a filesystem dialog.

## 2026-07-03 — Fix (web): undo did nothing on WebGPU (buffer-aliasing in multires apply)

**Undo/redo silently did nothing on the web build** — the stack popped, but the mesh never
reverted. A base-level stroke undo showed no change at all; strokes made above the base only
appeared to revert in a lump when you undid back across the level-change entry (that's the
CPU-side cascade rebuild — a different, working code path). Root cause: `dispatch_multires_apply`
binds the working positions VBO as a **read-write** storage buffer, but reused that *same*
buffer as the read-only filler for whichever bind slots the current mode leaves idle
(`stage`/`ring`, and `disp`/`base`/`frames` when absent). WebGPU forbids one buffer being
writable **and** readable in a single compute pass (`usage (Storage(read-write)|Storage(read-only))
… in the same synchronization scope`); it invalidated the whole command buffer and dropped the
submit, so the apply shader never ran and the VBO was never written. GL has no such rule, which
is why native undo always worked. Confirmed with a before/after VBO readback (`before == after`)
and the verbatim validation error in the Chrome log.

Fix: stop using the writable VBO as a filler. Idle **read** slots now borrow `dirty_verts_ssbo`
(already bound read-only, always present); the single idle **read-write** slot (guards guarantee
only one of `disp`/`base` is ever idle) gets a small dedicated `multires_filler_ssbo` the shader
never touches for that mode. Files: `compute_multires.cpp`, `compute.h`. Capture (`multires_diff`)
was unaffected — there `pos` is read-only, so its filler never aliased. Also folded in: an
in-place-undo → cascade path now `materialize_active_cpu()`s before `cascade_to_level`/
`splice_active` (`main.cpp`), matching every other rebuild path, so a GPU-resident undo that
then cascades doesn't index stale/oversized adjacency. **Validated in-app (user):** base + higher-
level stroke undo now revert live in the browser; `Invalid CommandBuffer` spam gone. **This also
closes the high-multires-level undo OOB crash** (the `memory access out of bounds (in promise)`
release-blocker): the full walk — sculpt up several subdiv levels, then Ctrl-Z all the way back to
empty — now completes cleanly on web (user-confirmed). The dropped submits from the aliasing error
were leaving GPU/CPU state inconsistent, which is what the async-readback trap fell out of.

## 2026-07-03 — Fix (web): cursor/pick offset after window resize

The brush ring and pick point drifted from the real pointer after resizing the browser
window, the offset growing with the resize. Root cause: on web, GLFW reports pointer
coords in canvas backing-store space (scaled by `canvas.width / boundingRect.width`, off
an internally-cached bounding rect that goes stale across a resize), while rendering,
picking and the cursor ring all run in CSS-pixel space. The two only agree at the startup
size. Debug trace confirmed everything is a clean 1:1 at rest (`win/fb/client/backing/plane`
all equal) — purely a resize-time seam desync. An earlier per-frame `clientWidth/canvas.width`
correction was a no-op whenever the two are equal (the normal state) and couldn't touch
GLFW's cached rect, so it didn't hold. Fix: **bypass GLFW's coordinates on web entirely** —
a DOM `pointermove`/`pointerdown` listener reads a *fresh* `getBoundingClientRect` per event
and feeds the canvas-relative CSS-pixel position straight into input via an exported
`chisel_set_pointer` (`main.cpp` listener + `input.cpp`); GLFW pointer coords are ignored
under `__EMSCRIPTEN__`. Correct through any resize/DPR by construction. Verified in Chrome.

## 2026-07-03 — Fix: mask invert (Ctrl+I) is now undoable

Ctrl+I flipped `mesh.mask` in place without pushing anything onto the undo stack, so
Ctrl+Z silently skipped over the invert (the mask-clear path right beside it always did
record an entry — invert was the odd one out). It now builds a `MASK` undo entry
capturing every vertex whose value actually changes (`mask != 0.5`) as old→new before
flipping, mirroring mask-clear. Verified on web: undo steps back through an invert and
past masks. (Still open: strokes applied *after* a mask aren't fully reverting — separate
from the invert gap, and from the high-multires-level undo OOB.)

## 2026-07-03 — Web: itch.io packaging script

`packaging/web/pack-itch.sh [version]` stages the three runtime files into a flat zip with
`chisel.html` renamed to `index.html` (itch's HTML player opens `index.html` at the zip root)
and writes `dist/chisel-itch-<version>.zip`. Build is single-threaded ASYNCIFY, so there are
no `.data`/`.worker` sidecars — just html + js glue + wasm (~2.4 MB). First itch upload is a
draft/private smoke test (SharedArrayBuffer OFF — no COOP/COEP needed).

## 2026-07-03 — Web: debug console overlay is now `~`-toggled, hidden by default

The `?debug=1` on-page console used to eat half the screen from load. It now starts hidden
and toggles with the `~` key (quake-style). The keydown is captured on `window` and swallowed
(`preventDefault`+`stopPropagation`) so the backtick never reaches the app; log mirroring stays
wired up while hidden, so nothing before the first open is lost. `?debug=1` still gates whether
the console exists at all. Verified in Chrome (WebGPU): clean boot, overlay hidden on load.

## 2026-07-03 — Web: the brush finally lands in the browser (readbacks return real data)

The keystone's async readbacks were silently returning all-zeros on the web build — so
`sample_depth/normal/triid` never got valid data: the on-model latch read *false* over
the mesh (left-drag orbited instead of sculpting), the cursor ring never tilted to the
surface, and no brush could anchor. Two bugs, both in `webgpu_backend.cpp`:

- **Read-mapped buffers were read with `wgpuBufferGetMappedRange` → NULL.** For a buffer
  mapped `MapMode::Read`, WebGPU requires `wgpuBufferGetConstMappedRange` (const pointer);
  the mutable `GetMappedRange` is only valid for `MapWrite`/`mappedAtCreation` and returns
  **null** on a read map. The map succeeded (status Success, correct sizes) but the getter
  handed back null every time, so every readback memset its output to zero. **`wgpu-native`
  is lenient and returns the pointer anyway — which is exactly why the native build worked
  and masked this the whole time.** Fixed all four read-map sites (the async ticket take +
  the three blocking one-shot readbacks used by SDF merge / entity pick). Confirmed in-app
  (user): plane cache lands `ok=1` with real depth/triid/normal, and **strokes sculpt the
  sphere in Chrome** — draw/mask/paint verified.
- **`ticket_drop` returned still-map-pending staging buffers to the reuse pool.** Unmapping
  a buffer whose `mapAsync` callback hasn't been delivered doesn't make it reusable that
  frame under Dawn, so the next kick reused it in a submit + re-map → a storm of
  "used in submit while mapped" / "already mapped" validation errors (fired ~14×/s the
  moment a stroke started, corrupting the per-dab readbacks). Drop now destroys a
  not-yet-resolved buffer instead of pooling it, and `staging_release` guards with
  `wgpuBufferGetMapState` so no path can pool a non-`Unmapped` buffer. GL path unchanged
  (its tickets resolve immediately). No behavioral change on native.

Known follow-up filed same session: **undo across a multires level-switch entry throws
`memory access out of bounds` (in a promise / async readback) on web** — see
`wgpu-undo-oob-crashlog.txt` and the handoff backlog.

## 2026-07-02 — Web keystone: zero GPU→CPU readbacks inside the frame

The frame loop no longer blocks on any GPU readback — the root cause of the brush not
landing on the web build (each in-frame readback was a full event-loop round-trip under
ASYNCIFY) and the prerequisite for the JSPI perf flip. Also finally honors the native
architecture rule "no GPU readback during strokes" on every backend. Four pieces:

- **Async read-ticket API on the `gpu::` seam** (`read_buffer_async` /
  `read_target_region_async` / `process_events` / `ticket_ready` / `ticket_take`): kick a
  copy now, poll across frames, take the bytes when they land. GL implements it as the
  same immediate reads as before (tickets ready at once — zero behavior change); WebGPU
  uses a pooled MapRead staging + `mapAsync`, pumped once per frame without blocking.
  Also fixed a latent bug: `pump_until_mapped`'s native branch was infinite self-recursion
  instead of `wgpuDevicePoll(wait=true)`.
- **CPU plane cache for the screen buffers.** `render_screen_buffers` kicks async
  full-plane reads of depth/normal/triid; `set_anchor` (three 1×1 reads *per dab*), the
  on-model latch, and the cursor-normal sample now index the CPU copy. The latch keeps its
  last value while the cache is in flight so rapid consecutive strokes don't misfire into
  orbit; `begin()` reuses fresh idle buffers instead of re-rendering, so the first dab
  still lands immediately.
- **Per-dab dirty-list readbacks → tickets.** Each dab kicks its dirty-list copy; the
  undo-snapshot + partial-normals bookkeeping lands a frame later in
  `drain_dab_readbacks` (run from `post_frame`). Correct because the CPU mesh stays
  pen-down-stale for the whole stroke — the delayed snapshot reads the same pre-stroke
  values. Move/limb keep applying via GPU-side weights while their capture list is in
  flight, so no drag input is lost.
- **Pen-up reconcile state machine.** `finalize` now ticks per frame: drain dab tickets →
  autosmooth + GPU undo-ring diff → kick full-buffer async reads (pos/mask/color/norm) →
  commit when they land. One call on GL, a few frames on web, frames keep rendering
  throughout; `app_state` stays SCULPTING during the reconcile, which blocks undo/new
  strokes exactly like an active stroke.

Verified: both native builds green (wgpu-native + GL), native smoke boot clean, web build
boots in Chrome with zero validation errors. Interactive brush-lands verification still
pending (needs a human hand). Also: the web shell gained a `?debug=1` on-page console
overlay for devices without devtools.

## 2026-07-02 — WebGPU web target: FIRST INTERACTIVE BROWSER RENDER

Chisel now runs interactively in the browser on WebGPU (AMD Vega 8 / Mesa RADV / Chrome):
all compute + render pipelines compile, the sphere renders, the ImGui UI draws and is
clickable, fullscreen works. Five bring-up fixes in `main.cpp` got us from "compiles" to
"runs", each a distinct blocker found by reading Chrome's `--enable-logging=stderr` console:

- **Main loop → `emscripten_set_main_loop_arg`.** The native `while(!glfwWindowShouldClose)`
  never yields to the browser. Wrapped the ~890-line body in a `[&]` lambda: native still
  spins it in the blocking while; web hands it to `emscripten_set_main_loop_arg(cb,&frame,
  0,/*simulate_infinite_loop=*/true)` — `true` throws to keep `main()`'s stack (hence every
  captured local + the lambda) alive across RAF-driven frames. The one loop-level `continue`
  (zero-size skip) became `return`.
- **Window creation failed on the web.** Emscripten's GLFW shim returns a NULL video mode
  (`libglfw.js: glfwGetVideoMode => 0`), so `mode->width/height` read 0 and
  `glfwCreateWindow(0,0)` returned null ("Failed to create window"). Now sizes the initial
  window from the browser viewport (`EM_ASM_INT window.innerWidth/Height`, fallback 1280x720)
  on web; native keeps the primary-monitor video mode. `GLFW_NO_API` was never the problem.
- **`wgpuSurfacePresent` aborted the runtime every frame.** emdawnwebgpu auto-composites the
  canvas when the RAF callback returns and aborts if `wgpuSurfacePresent` is called at all;
  gated it to native (`#ifndef __EMSCRIPTEN__`). This was what killed frame 0.
- **Startup adapter/device requests now yield on the web** — the two `wgpuInstanceProcessEvents`
  spins got the `emscripten_sleep(10)` ASYNCIFY yield (same bug/fix as the probe), so the
  requestAdapter/requestDevice promises actually resolve.
- **Cursor-hide spam gated off.** Emscripten's GLFW can't hide the cursor and warned every
  frame; the `glfwSetInputMode(GLFW_CURSOR_HIDDEN)` block is native-only now (browser cursor
  stays visible).

Native `build-wgpu` rebuilt green throughout (all web paths are `__EMSCRIPTEN__`-gated).

**Known-not-yet-good (next thread — see `../wgpu-finishline.md`):** brush strokes don't land
and FPS drops on stroke/orbit/idle. Root causes identified: (1) global `-sASYNCIFY=1` with no
allowlist taxes the whole hot path; (2) the brush reads GPU→CPU per dab, and on the web each
readback is a full event-loop round-trip that also stalls the stroke mid-RAF. Fixes deferred
to the perf thread (JSPI/ASYNCIFY-narrowing + batch stroke readback to once-per-stroke).
File I/O on web is in-memory MEMFS only (no host folder, wiped on reload) — real import/export
needs a preload or browser file-picker (was checklist step 4).

## 2026-07-02 — WebGPU web target: async readback gating → full app compiles + links for the web

- **`webgpu_backend.cpp`'s three map-read readbacks now yield to the browser event loop
  on the web instead of busy-polling `wgpuDevicePoll`.** `wgpuDevicePoll` and its
  `<webgpu/wgpu.h>` header are wgpu-native-only; on emdawnwebgpu the async map is a JS
  promise that only resolves once control returns to the event loop. Factored the three
  identical `while(!done) wgpuDevicePoll(...)` spins into one `pump_until_mapped` helper:
  native keeps `wgpuDevicePoll`, web does `wgpuInstanceProcessEvents` + `emscripten_sleep`
  under ASYNCIFY (the pattern proven by the adapter probe). The instance is handed to the
  seam via a new `webgpu_set_instance()` setter (called once at startup; a no-op on native).
- **Result: the full `chisel` app now compiles AND links for the web** →
  `chisel.html` + `.js` + `.wasm` (~2.1 MB). The anticipated ImGui-flavor (step 3) and
  project-save/load (step 4) blockers didn't materialise at compile time — the DAWN ImGui
  backend auto-selects under `__EMSCRIPTEN__` and `project_file.cpp` builds against
  Emscripten's filesystem shims. Native `build-wgpu` rebuilt green (unchanged behaviour).
- **NOT yet runnable in a browser:** the main loop is still the native
  `while(!glfwWindowShouldClose)`, which never returns control to the browser event loop.
  Converting it to `emscripten_set_main_loop_arg` (handoff step 5) is the next step before
  a first frame.

## 2026-07-02 — WebGPU web target: CMake full-app Emscripten branch

- **The Emscripten `webgpu` config now builds the full `chisel` app, not just the probe.**
  The `if(EMSCRIPTEN AND webgpu)` branch no longer `return()`s after the probe — it sets
  up the web-flavored deps (imgui built with the DAWN/emdawnwebgpu ImGui flavor, i.e. *no*
  `IMGUI_IMPL_WEBGPU_BACKEND_WGPU`) and falls through to the shared `chisel` target. The
  native-only paths are guarded off web: no wgpu-native FetchContent, no
  `find_package(glfw3/OpenGL/X11)`, no glad, no `-no-pie`, no X11 tablet libs. The web app
  target gets `--use-port=emdawnwebgpu` (compile+link), `-sUSE_GLFW=3`, `-sASYNCIFY=1`,
  `-sALLOW_MEMORY_GROWTH=1`, and an `.html` suffix. Configures clean and compiles the whole
  CPU/app layer (through ~59%) before hitting the first genuine web-port gap: the async
  readback path still `#include`s the wgpu-native-only `<webgpu/wgpu.h>` (for
  `wgpuDevicePoll`) — that's the next step (async event-loop-yield gating). Native
  `build-wgpu` config path unchanged / still green.

## 2026-07-02 — WebGPU web target: platform-gate main.cpp for the browser (canvas surface)

- **`main.cpp`'s WebGPU init now compiles for both native (X11) and the browser.**
  Split the surface/instance setup: the Emscripten path binds the surface to the page
  canvas by CSS selector (`WGPUEmscriptenSurfaceSourceCanvasHTMLSelector`, `"#canvas"`)
  instead of the native `WGPUSurfaceSourceXlibWindow`; drops the wgpu-native-only
  `<webgpu/wgpu.h>` and the `GLFW_EXPOSE_NATIVE_X11` headers on web; and skips the X11
  `WM_CLASS` window hints (no window manager in a browser). Confirmed the exact
  emdawnwebgpu canvas-surface struct against the installed port header (the previous
  "TBD until emsdk" unknown). Native `build-wgpu` rebuilt + linked clean — behaviour
  unchanged. First of the platform-abstraction steps toward the full app building under
  emdawnwebgpu; the CMake full-app Emscripten branch + async-poll gating are next.

## 2026-07-02 — WebGPU: request portable baseline limits, not the adapter's maxima

- **Device creation now requests an explicit baseline-fits limit set instead of
  copying the adapter's full supported limits verbatim.** Audited the kernels:
  every compute shader fits the WebGPU baseline — storage buffers ≤8 (baseline 8,
  since `remesh_smooth` was consolidated), workgroups ≤256 invocations (baseline
  256), and zero `var<workgroup>` shared memory. The only thing large sculpts need
  above baseline is buffer size, so `main.cpp` now leaves every limit at its
  baseline default (`WGPU_LIMITS_INIT`) and bumps **only** `maxBufferSize` +
  `maxStorageBufferBindingSize` to the adapter-supported value (128MB baseline
  binding is too small for big meshes).
- **Why:** the old verbatim copy demanded *this* GPU's high limits, which a baseline
  WebGPU implementation (some browsers/devices expose only the spec floor regardless
  of hardware) can't satisfy → device creation fails. The tightened request creates
  a device on any conformant implementation. Native `build-wgpu` rebuilt + smoke-run
  clean (device creates, zero validation errors). Prep for the Emscripten web target.

## 2026-07-02 — WebGPU web target: first hardware adapter reached inside a browser (Emscripten probe)

- **The `chisel-wgpu-probe` (emdawnwebgpu / Emscripten) now reaches the real GPU
  adapter in a browser tab** — `vendor: amd, architecture: gcn-5` (Vega/Raven via
  the browser's Dawn), `[probe] OK`. First end-to-end proof that the web toolchain
  chain works: emcc 6.0.1 → `--use-port=emdawnwebgpu` → async adapter/device request
  → hardware. Confirmed in both Chrome and Firefox.
- **Fix — the wait loop never yielded to the browser event loop.** The probe
  busy-called `wgpuInstanceProcessEvents` in a tight C `for`-loop after
  `wgpuInstanceRequestAdapter`. On native wgpu-native that pumps synchronously, but
  on the web `requestAdapter` is a JS promise that only resolves once control returns
  to the event loop — so `res.done` stayed false through all 100 spins, the probe
  gave up and `wgpuInstanceRelease`d the instance, and the promise *then* resolved
  against a freed instance → `status=2 "A valid external Instance reference no longer
  exists."` Fix: `emscripten_sleep(10)` inside the loop (ASYNCIFY, already enabled)
  unwinds to the event loop each poll, lets the promise + `ProcessEvents` deliver the
  callback, then rewinds. Guarded `#ifdef __EMSCRIPTEN__` so the native path is
  untouched. This validates the "Option A" async strategy for the whole port: web
  WebGPU waits (adapter/device/mapAsync) need the event loop to turn; the full app
  gets this for free via the browser main-loop, the busy-wait was a probe-only shape.
- Environment: emsdk installed at `~/emsdk`; a "Chrome (WebGPU dev)" launcher forces
  WebGPU on (the AMD Raven APU is on Chrome's default blocklist, needs
  `--enable-unsafe-webgpu --enable-features=Vulkan`).

## 2026-07-01 — feat(select): a scene can now be fully deselected (peel out the active entity too)

- **You can now ctrl+click your way down to an empty selection — a genuinely
  fully-deselected scene.** Before, deselection was "preloaded" with one stuck
  model (usually the last-created / active one): `toggle_selected` refused to drop
  `active_id_` ("there must always be one active mesh"), so ctrl+click could peel
  every *other* mesh out but never the last one.
- **Design: decouple the *visible selection* from the *active* entity.** The
  always-a-valid-active invariant (four `assert`s + the main loop's live `mesh`/
  `multires` pointers) is untouched — `active_id_` stays bound in the working
  buffers the whole time. Ctrl+click on the active mesh only removes it from the
  *highlight/group set* (`selected_ids_`), not from `active_id_`. Peeling out the
  last member yields a legitimately empty set.
- **Three edits:** (1) `toggle_selected` drops its `entity_id == active_id_`
  early-out; (2) `select` drops the same guard so a plain click on the now-
  unhighlighted active mesh **re-highlights** it (`set_active` rebuilds the set;
  `bind_active_` already no-ops when it's the same buffer → no working-buffer
  churn); (3) the render tint's dead `bool selected = sel.empty()` branch (empty
  was never reachable before, and meant "all editable") is repurposed to
  `false` → an empty set now tints **every** entity: the fully-deselected look.
  Notification reads "Deselected all" on the last peel.
- Empty-selection is safe for the other consumers: `delete_selected` and the
  MOVE_OBJECT drag key off `active_id_`/`selected()`, not the set; project
  save/load re-seeds the active into an empty set on reload. Same fix mirrored to
  `chisel-public-src` (shared logic). Built clean on both backends; validated
  in-app on `build-wgpu` — pick / unpick / deselect-all all correct.

## 2026-07-01 — fix(select): SELECT-mode ctrl+click couldn't deselect an already-selected mesh

- Clicking an already-selected mesh always latched a `MOVE_OBJECT` drag, regardless of
  Ctrl, so `scene.toggle_selected()` (the removal path) was unreachable for anything
  already in the selection — ctrl+click could add to a multi-selection but never
  remove from it. `main.cpp`'s SELECT-mode click handler now checks `ctrl_held`
  before the `MOVE_OBJECT` branch: ctrl+click on an already-selected mesh toggles it
  out instead. Preexisting bug, not a WebGPU-port regression — same fix applied to
  `chisel-public-src`. Confirmed in-app.

## 2026-07-01 — perf/refactor(compute): remesh_smooth down to 8 storage buffers (Emscripten blocker)

- **Cleared the last blocker before standing up the Emscripten web target.** WebGPU's
  web baseline guarantees only 8 storage buffers per shader stage; `remesh_smooth`
  was the sole kernel over that line, at 9 (confirmed via `CONVENTIONS.md`'s
  per-kernel audit — no other kernel, including SDF's 9 `BIND_SDF_*` slots spread
  across 5 kernels, ever co-binds more than 8).
- Fix: CSR-concatenate the shared `adjacency_offset_ssbo`/`adjacency_list_ssbo` into
  a new `remesh_adj_csr_ssbo` scratch buffer (offsets first, list appended at
  element `vertex_count+1`), built via two `copy_buffer` calls inside
  `dispatch_remesh_smooth` each time it runs (cheap — remesh fires at drag-release,
  not per-frame). Only `remesh_smooth`'s own bind group and its two shader siblings
  (`remesh_smooth.wgsl`/`.comp`) changed; every other remesh kernel still binds the
  original shared adjacency buffers untouched.
- Both backends build clean and smoke-run with zero validation errors; the smoothing
  math itself is unchanged (same values addressed through a merged buffer).

## 2026-07-01 — fix(sdf): WGSL voxel-merge sign shader crashed on `meta` reserved word

- **Voxel-merge (J) crashed the WebGPU build on every attempt** — `sdf_sign.wgsl`'s
  `FwnNode` struct had a field named `meta`, which WGSL reserves as a keyword.
  `wgpuDeviceCreateShaderModule` rejected the shader at pipeline creation
  (`voxel_merge_begin`), and the resulting uncaptured-error panic aborted the
  process (non-unwinding panic in the wgpu-native error handler). Renamed the
  field to `meta_` (and its five call sites) in the WGSL shader only — purely a
  buffer layout on the host side (`sdf.cpp`'s `FwnNodeGPU`, matched positionally,
  not by name), so the GLSL sibling shader (`sdf_sign.comp`, unaffected by the
  WGSL reserved-word list) didn't need touching.
- **Validated in-app** (user): voxel-merge no longer crashes.

## 2026-07-01 — SELECT mode: click-to-select on any entity (was active-mesh-only)

- **Clicking another (non-active) mesh in SELECT mode now selects it** — previously
  the SCULPT-vs-ORBIT on-model latch (`input.on_model`) only reflected the *active*
  entity's screen-target depth (`upload_screen_mesh` only ever uploads the active
  mesh), so hovering any other entity always read `on_model = false` and the click
  latched ORBIT — the scene-wide entity pick in `main.cpp` (`scene.render_pick`,
  which does draw every entity) never got a chance to run. `input.cpp`'s
  `mouse_button_callback` now latches `drag_mode = SCULPT` unconditionally while
  `interaction_mode == SELECT`, deferring the ORBIT-vs-pick decision to that
  per-frame block instead of the on-model latch. Its miss case (`clicked_mesh == 0`)
  now falls back to `drag_mode = ORBIT` — without this, a SELECT-mode drag over empty
  space went dead instead of orbiting (regression caught in interactive testing).
- **Fixed the entity-id pick buffer itself** (`renderer.cpp`/`renderer.h`): pick
  used one shared `pick_ubo` for every entity's id; WebGPU's `writeBuffer` runs on
  the queue timeline at submit, so N writes into one buffer all collapse to the
  last value — every pixel in the pick buffer read back as whichever entity was
  drawn last, regardless of what was actually under the cursor. Replaced with a
  growable pool of per-draw UBOs + bind groups (`pick_ubos`/`pick_bgs`, indexed by
  `pick_slot`), persisted across picks since picking is user-paced, not a hot path.
- **Validated in-app** (user): selection now flips correctly between two entities
  by clicking either one.

## 2026-07-01 — WebGPU port Stage 5 item 2: on-model latch + first real strokes + colour



- **The WebGPU build can now sculpt.** `read_depth_at` (the per-frame on-model
  test that decides SCULPT vs ORBIT on left-press) was stubbed to `return false`
  on WebGPU, so `input.on_model` was always false and left-drag *always* orbited —
  no brush could ever start. It now samples the screen-target's linear-depth
  attachment (0, `-viewPos.z`, cleared to 1000) via the existing
  `read_depth_region`/`read_target_region` async readback — the same idle-refreshed
  offscreen buffer the cursor-normal sampling already reads, so the freshness
  domain matches (the latch only fires when stationary, when the buffers are
  current). On-model = `depth < 500` (clear 1000 ≫ geometry depth, far plane ~100).
  GL path unchanged (still reads the default framebuffer depth). Turns out the
  async MAP_READ machinery the handoff flagged as "missing" was already implemented
  and in use — the only gap was wiring this one caller.
- **Seam robustness: `read_target_region` (webgpu) guards an unbuilt/out-of-range
  target.** `read_depth_at` runs every frame from frame 1, before the first
  offscreen render creates the screen target, so it hit a null texture →
  `copyTextureToBuffer` → wgpu-native non-unwinding abort. The readback now returns
  early (leaving the caller's pre-init) when the attachment isn't built or the
  region straddles the edge (covers the resize-race frame too). The normal path
  never tripped this — it's guarded by `!screen_buffers_dirty`.
- Builds clean both backends (`-j2`); WebGPU boots + sustains the loop for 8 s with
  zero validation errors/panic. **Confirmed in-app (user, 2026-07-01):** left-drag
  on the mesh sculpts, orbit off-mesh still orbits — the latch works.
- **Perf gate applied:** `read_depth_at` was firing a full readback (GPU sync) every
  frame, even mid-orbit/mid-stroke when the on-model value isn't consumed — a wasted
  `glReadPixels` on GL, a blocking `wgpuDevicePoll` on WebGPU. Folded it into the
  existing `!camera_moving && !screen_buffers_dirty` block (next to the cursor-normal
  sampling), so it only reads when stationary over fresh buffers — exactly when the
  press latch fires. Orbiting/mid-stroke, `on_model` keeps its last value (not
  consumed then). One path for both backends.
- **First real WebGPU strokes: buffers now default to `COPY_SRC`.** Stage C only
  *compiled* the compute/stroke paths — this is the first time they *ran* on WebGPU,
  and the very first brush stroke aborted: `snapshot_stroke_normals` does
  `copy_buffer` from `vbo_norm` (created `Vertex|Storage`, no `COPY_SRC`), and
  WebGPU rejects a copy whose source lacks that flag (GL ignores usage entirely, so
  every earlier A/B was blind to it). ~15 buffers across 8 files are used as copy /
  `read_buffer` sources. Fixed at the seam instead of annotating each: `to_wgpu_usage`
  now auto-adds `COPY_SRC` to every non-mappable buffer — symmetric with the always-on
  `COPY_DST` ("every buffer can be written" → "…and read"). MAP_READ buffers early-out
  (WebGPU only lets MAP_READ pair with COPY_DST). Zero cost, no whack-a-mole, explicit
  `Usage::CopySrc` becomes a no-op. **Confirmed in-app (user):** basic sculpting works.
- **Colour fix: linear surface format (no double sRGB encode).** Background + matcap
  rendered washed-out/too-light because the surface was configured as
  `caps.formats[0]`, which wgpu-native lists as the *sRGB* variant
  (`BGRA8UnormSrgb`) — so the GPU re-encoded our already-display-ready colours. GL
  writes shader output straight to the (linear) default framebuffer with no such
  encode. `main.cpp` now scans the surface caps for the plain `BGRA8Unorm`/`RGBA8Unorm`
  twin and configures that (pipelines key off the same `g_surface_fmt`, so they match).
  **Confirmed in-app (user):** colours now match the GL build.
- Known regression to chase (separate from bring-up): the **GL build in this tree
  sculpts 1.3M tris noticeably slower than `chisel-public-src`'s GL build** (user).
  Both are GL — so the `gpu::` seam refactor added stroke-path overhead to the GL
  path itself. Suspects: per-dab bind-group create/release, added barriers, or a
  readback/materialize that crept into the hot path. Needs a profile pass.

## 2026-07-01 — WebGPU port Stage 5: runtime bring-up — first full frame renders

- **WebGPU build now boots and sustains the render loop** (native wgpu-native,
  Vulkan/X11), all pipelines compiling clean with zero validation errors. GL
  build kept green throughout.
- **Frame clear wired** (Stage-5 item 1): `Renderer::draw_background` now owns the
  colour+depth clear on WebGPU via the first pass's `loadOp=Clear` (the backend
  keys both off `RenderTarget.clear`). GL keeps its explicit `glClear`.
- **Render shaders ported to WGSL.** All eleven render programs (bg, matcap, pick,
  cursor, shadow, crosshair, screen-MRT, debug-edge, text, panel) plus the
  `screen_expand` compute kernel now ship inline WGSL (`vs_main`/`fs_main`)
  alongside their GLSL; the seam compiles the matching side. Params blocks mirror
  the std140 `*ParamsGPU` layouts byte-for-byte. No clip-Z remap needed — the
  orthographic camera's symmetric (-100,100) near/far keeps clip-z inside both
  GL's [-1,1] and WebGPU's [0,1]. The pick fragment writes all 4 declared MRT
  attachments (WebGPU rejects partial writes).
- **Crash fixes uncovered during bring-up:** `move_apply.wgsl` used the WGSL
  reserved word `target` (→ `dst`); the device was created with default limits
  (8 storage buffers/stage) but compute kernels bind 9 → now requests the
  adapter's full supported limits (NOTE: baseline web only guarantees 8, so those
  kernels need consolidation for the Emscripten target); and the seam's
  `create_bind_group` now maps a 0 ("whole buffer") binding size to
  `WGPU_WHOLE_SIZE`, which WebGPU requires instead of a zero-sized binding.

## 2026-06-30 — WebGPU port Stage C: first full-app `CHISEL_BACKEND_WEBGPU` compile

- The whole `chisel` app now **compiles + links on the WebGPU backend** (clean
  from-scratch build, against `libwgpu_native` + `libglfw`), with the GL build
  kept green at every step.
- **main.cpp** windowing is now dual-backend: under `CHISEL_BACKEND_WEBGPU` it
  creates a wgpu instance/surface(X11)/adapter/device inline, configures the
  surface + depth, and per-frame acquires the swapchain view, injects it as the
  seam's default colour target, then presents. ImGui swaps `imgui_impl_opengl3`
  → `imgui_impl_wgpu`.
- **Seam:** `app_device()`/`set_app_device()` (backend-agnostic process device,
  set once at startup; renderer/compute read it instead of `gl_device()`); plus
  `webgpu_set_default_color()` (the per-frame swapchain view default-screen
  passes render into).
- **compute_common:** GL capability probe + `compile_program` guarded per
  backend; the WebGPU `init()` advertises sane limits + CAS float atomics.
- **Deferred A-batch finished:** compute_remesh / brush / remesh raw-GL uploads →
  `gpu::write_buffer`, barriers → `gpu::barrier`; sdf error-drain / finish-flush
  / state-cleanup guarded; chisel_debug GL output gated to the GL backend.
- **CMake:** the webgpu branch builds the full app (no early `return()`),
  selecting backend source / libs / defines; `GLFW_INCLUDE_NONE` + ImGuiFileDialog
  added for the webgpu target. Runtime bring-up / A-B is Stage 5.

## 2026-06-30 — Fix Stage 3B render regression: depth clear gated by leftover depthMask

- **Root cause was NOT buffer corruption** (the WIP entry below guessed the
  flat-soup expand path). `glClear(GL_DEPTH_BUFFER_BIT)` is silently gated by the
  GL depth write-mask. Every original renderer pipeline deliberately keeps
  `depth_write=true` (even depth-test-off ones like bg/cursor) so the mask stays
  TRUE for the per-frame clear. The two new B2 `TextOverlay` pipelines
  (`text_pipeline`, `panel_pipeline`) set `depth_write=false`; being drawn last
  each frame (FPS/notification HUD) they left `depthMask=FALSE`, so the next
  frame's `glClear(DEPTH)` was a no-op. Stale depth → mesh rejected by `GL_LESS`
  when idle (re-projects to identical depths), partially passing only while the
  camera moved → "garbled/clipped while orbiting, blank at rest."
- **Fix:** `depth_write=true` on both TextOverlay pipelines (matches the existing
  convention), **plus** a defensive `glDepthMask(GL_TRUE)` immediately before the
  `glClear` in `main.cpp` so the clear can never again be gated by a leftover mask.
- Same stale-depth buffer was also breaking `read_depth_at` → `on_model` (brush
  latch / cursor-tilt feedback reads the default depth buffer); fixed by the same
  change. Verified: sphere stable when idle, cursor follows surface tilt, sculpt
  registers.

## 2026-06-30 — WebGPU port Stage 3 (section B): renderer + TextOverlay off raw GL, sampled-texture seam — ✅ render regression fixed (see entry above)

> **RESOLVED 2026-06-30 — see the entry above.** (The diagnosis in this note was
> wrong: it was a depthMask-gated depth clear, not the flat-soup expand path.)
> The GL build
> compiles clean and launches with zero pipeline failures / zero GL errors, **but
> the active mesh no longer renders correctly**: the sphere flashes garbled
> triangles while the camera orbits, shows nothing when idle, and looks clipped;
> the brush cursor no longer takes the surface's tilt on hover (the screen-buffer
> MRT that feeds back-projection + `on_model` is suspect). The matcap draw path
> (`draw_mesh`/`draw_background`/`draw_cursor`) is byte-for-byte unchanged from the
> last good commit (`7555a18`) and there are no GL errors, so the regression is
> almost certainly in the **screen-buffer / flat-soup expand path** or
> buffer-ownership corrupting shared GPU data (`vbo_pos`/`vbo_norm`) — not the draw
> itself. See `webgpu-stage3b-render-bug-handoff.md` in the working root.

- **B1 — renderer fully off raw-GL buffers.** EntityGpu display buffers, the
  flat-soup `screen_vbo_*`, and `debug_edge_vbo` converted from raw `GLuint` to
  seam-owned `gpu::Buffer`; the `buf_view` shim and the renderer-level `vao`
  removed (the draw-time VAO already lives on each render pipeline). `pick_draw`
  takes `const gpu::Buffer&`. The dead `triid_tex`/`bary_tex` params of
  `dispatch_smooth` + the `screen_triid_tex()`/`screen_bary_tex()` getters removed
  (no compute kernel samples a texture — that feared "second texture gap" was
  vestigial). GL-only render-state niceties (`glLineWidth`/`glDepthFunc`/
  `glPolygonOffset`) wrapped in `#ifdef CHISEL_BACKEND_GL`.
- **B2 — sampled-texture seam (the one real texture extension).** New `gpu::Texture`
  (R8, nearest) + `create_sampled_texture`/`release_texture` in **both** backends,
  plus a `RenderPipelineDesc::sampled_texture` path (texture+sampler at bindings
  0/1, Params UBO stays at 63; GL binds to unit 0, WebGPU adds the BGL/bind-group
  entries). `TextOverlay` ported off its ~49 raw-GL calls onto the seam (font atlas
  + glyph quads + panel, std140 Params UBOs, `#version 430`); `compile_shader`/
  `link_program` deleted. The WebGPU texture code compile-checks via the
  `chisel-wgpu-window` probe.
- WGSL for the text/panel shaders is **deferred to Stage C** alongside the rest of
  the render-WGSL promotion (every render pipeline is GLSL-only today). GLSL-only.

## 2026-06-30 — WebGPU port Stage 3 (section A): internal data-movement sweep onto seam primitives

- **All raw-GL readbacks/clears/copies on seam-owned buffers routed through the new
  one-shot seam primitives.** `glGetBufferSubData → gpu::read_buffer`,
  `glClearBufferData → gpu::clear_buffer`, `glCopyBufferSubData → gpu::copy_buffer`,
  the SDF `mc_out` `glBufferData` realloc → `gpu::resize_buffer`. Touched:
  compute_smooth (smooth+accum dirty readbacks), compute_move (weight-buffer clears +
  counter reset + ping-pong copy + affected readback), compute_remesh (grow/mirror/core
  selection copies + trisel/pinned/smooth/seam-weld readbacks), compute_multires
  (undo-ring grow copy + ring readback), multires_gpu (debug + materialize_cpu banded
  readbacks + snapshot copy), sdf (dist band-sentinel clear, splat-box/field/mc-count/
  soup readbacks, mc_out resize), undo (two `CHISEL_DEBUG_MULTIRES` VBO readbacks).
- **SDF `mc_out` resize now rebuilds the extractor bind group.** `resize_buffer`
  recreates the buffer on WebGPU (new handle), so the count→write-pass bind group is
  rebuilt after the resize (factored into a `build_mgrp` lambda). GL keeps the handle,
  so the rebuild is harmless there.
- **`MultiresGPU::snapshot_positions` / `materialize_cpu` signatures flipped
  `GLuint → const gpu::Buffer&`**; callers in brush.cpp + scene.cpp drop `.handle`.
  **`reset_dirty_counter` (compute_color)** retyped to `(gpu::Device&, gpu::Buffer&)`,
  routed through `write_buffer` (single-word counter reset, not a whole-buffer clear).
- Behaviour unchanged; **GL build green**. Out of section-A scope and still raw GL:
  the `glMemoryBarrier` sites (a later `gpu::barrier` pass) and a few bulk position
  *uploads*; both swept in step B/C of the handoff before the first webgpu app compile.

## 2026-06-30 — WebGPU port Stage 3 (compile-under-webgpu): seam buffer-op primitives + compute signature flip

- **6 new gpu:: seam buffer-op primitives** (`gpu.h` + both backends), covering the
  raw-GL buffer ops the app did between batches: `read_buffer` (one-call readback —
  copy→staging→map on WebGPU via a growable backend staging buffer; `glGetBufferSubData`
  on GL), `clear_buffer` (whole-buffer 32-bit fill: `ClearBuffer` for 0, CPU-upload for
  the non-zero SDF band sentinel), a one-shot `copy_buffer(Device&,…)`, `resize_buffer`
  (GL keeps the handle; WebGPU recreates — caller must rebuild dependent bind groups),
  and `barrier` (GL memory barrier; WebGPU no-op). Both backends compile-verified (GL
  build + the `chisel-wgpu-window` probe).
- **Every renderer-VBO-threaded compute dispatch signature flipped `GLuint →
  const gpu::Buffer&`** (draw/smooth/crease/pinch/move/limb/mask/colour accum+apply,
  `compute_normals`, `stroke_smooth`). The renderer's mesh buffers were already
  seam-owned, so this was the boundary flip: callers (`brush.cpp`, `undo.cpp`) drop
  `.handle`; the per-dispatch `posView`/`idxView` shims are gone; `ring_ssbo` retyped to
  a `bool` flag (the actual buffer is the `undo_ring_ssbo` member). Texture params
  (`triid_tex`/`bary_tex`) stay `GLuint` pending the compute-texture seam path.
- **brush.cpp end-of-stroke readbacks** (positions/normals/mask/colour, + the debug
  multires check) routed through `gpu::read_buffer`; `compute_limb` scratch ping-pong
  copies through `gpu::copy_buffer`.
- Behaviour unchanged; **GL build green** throughout. This is the start of Stage 3
  (first compile under `CHISEL_BACKEND_WEBGPU`). Remaining internal data-movement
  (sdf/remesh/multires_gpu/move readbacks+clears+copies) + window/ImGui/CMake bring-up
  tracked in the working-root handoff `webgpu-stage3-compile-handoff.md`.

## 2026-06-29 — SDF voxel-merge: Fast Winding Number sign pass

- **Sign pass is now O(corners·log tris) instead of O(corners·tris).** The winding-sign kernel
  used to sum the solid angle of *every* soup triangle at *every* band corner — the dominant cost,
  brutal on heavy meshes. Replaced the per-corner inner loop with a Barnes-Hut traversal of a Fast
  Winding Number tree (Barill et al. 2018): far nodes contribute via a dipole (order-0) + order-1
  Taylor expansion; only near leaves are summed exactly. Verified significantly faster on a merge
  with a >1M-tri input mesh.
- **Mechanism.** `build_fwn_tree` (sdf.cpp) builds a median-split BVH once on the CPU at merge
  begin, precomputing each node's expansion point, `g0 = Σ area-weighted normals`, order-1 tensor
  `T`, and subtree radius. Uploaded as two SSBOs (bindings 38/39). `sdf_sign.{comp,wgsl}` traverse
  it with a fixed 64-deep stack; acceptance `|q-p| > β·radius`, β=2 (`FWN_BETA`). Near-surface
  corners still evaluate their nearby triangles exactly, so the inside/outside decision keeps full
  accuracy where it matters. Raise β if a merge ever comes out inverted/speckled.

## 2026-06-29 — SDF voxel-merge: boolean subtract (carve the reds)

- **Subtract merge.** The voxel-merge can now carve instead of only unioning. In the merge
  dialog, **`-`** confirms a subtract: the selected meshes are unioned, then every **unselected
  (red)** committed entity is carved out of them (boolean A − B). Parallels `Y` (union) / `M`
  (mirror-union); `S` still toggles the extractor. Dialog shows `- subtract N red mesh(es)` when
  reds exist.
- **Mechanism — reversed winding, no new pass.** The merge signs one pooled soup via the
  generalized winding number (`sdf_sign.wgsl` sums signed solid angles). Cutters enter the soup
  with each triangle wound backwards, so their solid-angle contribution negates and their interior
  reads as "outside" → they subtract. Unsigned distance is winding-agnostic, so cavity walls get
  correct band distances and MC tessellates them. `gather_soup` now emits selected (additive,
  normal winding) + unselected (cutter, reversed winding) when `subtract` is set.
- **Grid bounded to the kept region.** AABB spans only the additive (selected) verts; far-away
  cutters still sum into the winding correctly without stealing resolution from the carve.
- **Cutters survive** — only the selection is spliced out for the result. Guard: subtract with no
  selected mesh reports "subtract needs at least one selected (kept) mesh." `subtract` threaded
  through `voxel_merge_begin` / `voxel_merge_selected`.

## 2026-06-29 — Select mode: RMB-drag scale

- **Scale selected meshes with RMB drag in SELECT mode.** Plain right-mouse drag now uniformly
  scales the selected mesh(es) about their shared centroid — drag right to grow, left to shrink
  (exponential, so the feel is size-independent). Ctrl+RMB stays camera zoom. With symmetry on,
  X scales about the mirror plane so the piece and its -x twin remain exact mirrors. New
  `DragMode::SCALE_OBJECT` latched on RMB press in SELECT mode; application mirrors the existing
  `MOVE_OBJECT` path (materialize active CPU, scale `mesh` + multires base, `sync_partial_entity`).

## 2026-06-28 — WebGPU port: render-seam backend implemented (web target started)

- **Started the web target (wgpu-native first).** The `gpu::` render seam now has a full WebGPU
  backend (`src/gpu/webgpu_backend.cpp`), generalized from the proven `wgpu_window.cpp` probe: render
  pipelines, the `RenderPipeline` bind-group overload, render passes (`begin/set_pipeline/set_bind_group/
  set_vertex_buffer/set_index_buffer/draw/draw_indexed/end`), offscreen MRT targets (create/resize/
  release/`begin_offscreen_pass`) and `read_target_region`. Model: encoder-per-pass, submit at
  `end_render_pass`; passes after the first `Load` onto the per-frame surface view.
- **Seam API extension (deferred web-stage item, now due):** `RenderPipelineDesc` gained a
  colour-target format signature (`color_targets`/`color_target_count`) — null = a swapchain pipeline
  (one colour target = surface format), else the offscreen `TexFormat` list. WebGPU bakes
  colour+depth formats into each pipeline; GL ignores the new fields. The two offscreen pipelines
  (pick, screen-buffer) in `renderer.cpp` now declare their 4 MRT formats.
- **Backend reconciliations:** RGB16F → RGBA16Float (WebGPU has no 3-channel 16F); `read_target_region`
  expands 16F readbacks half→float and strips the 256-byte row padding so the seam's readback contract
  matches GL's (keeps `brush.cpp` back-projection unchanged). Windowing code injects the surface format
  + default depth view via new `webgpu_set_*` setters.
- Compiles clean under `CHISEL_BACKEND_WEBGPU` (`chisel-wgpu-window`) and the GL build + compute-test
  stay green. **Not yet runtime-exercised** — nothing calls the render seam under webgpu until the full
  app is wired to the backend (next: full-app webgpu build + window/surface bring-up).

## 2026-06-28 — Fix: smooth brush no longer pinches ridges/bumps (revert normal-projected apply)

- **The interactive smooth brush apply was pinching any convex feature**, not just relaxing curvature.
  Root cause: commit `0e4e365` (2026-06-23, "normal-projected smoothing with a mirror-seam region-blend")
  replaced the uniform Laplacian apply with mean-curvature flow (Laplacian projected onto the inline
  area-weighted vertex normal, faded back to the full Laplacian only inside a smoothstep band around
  x=0). Mean-curvature flow pinches every convex bump by construction — the introducing commit itself
  flagged "a faint raised ridge can still build up under prolonged smoothing"; that was the failure
  mode, not a tuning issue.
- **Fix:** restore the plain uniform Laplacian in `shaders/{glsl,wgsl}/smooth_apply.*` (matches the
  pen-up autosmooth, which was already on it and is untouched). The mirror seam crease is still handled
  by the per-iteration `smooth_mirror_apply` reflection added in `442cc77` — that is what actually keeps
  x=0 from creasing; the normal projection was not load-bearing for it.
- UBO shape kept at 16 bytes (tail slots renamed `_pad0/_pad1`) so the bind layout and `init_smooth`
  don't move; only the kernel body and two stale dispatch lines changed. GL build green,
  `chisel-gl-compute-test` PASS, confirmed in-app.

## 2026-06-26 — Fix: full-undo stale normals on the GPU-resident undo path

- **Undoing a stroke fully via the GPU-resident undo ring left the stroke's boundary ring stale-shaded**
  (positions correct, normals not refreshed). The fully-GPU `inplace_gpu_ring` arm in `UndoStack::apply`
  (`src/undo.cpp`) recomputed normals for only the reverted verts (`e.verts`), but a moved vert also
  shifts the face normals it shares with its un-moved neighbours — so those neighbours' vertex normals
  need recomputing too. The live brush already handles this (`expand_dirty_to_affected` in `post_dab`
  before `dispatch_compute_normals`); the undo arm took its early return without the expansion.
- **Fix:** expand `e.verts` to the affected one-ring via `Mesh::expand_dirty_to_affected` before the
  GPU `dispatch_compute_normals` on that path, matching the brush. The expansion reads only topology
  (CSR adjacency + indices), so it is safe with `mesh.pos` intentionally stale on the GPU-resident path.
  The CPU and `e.level == cur` GPU-apply arms were already correct (they fall through to
  `recompute_normals_partial`, which expands and re-syncs the ring). GL build green; confirmed in-app
  (a full undo now refreshes the stroke boundary's shading).

## 2026-06-25 — WebGPU port, buffer-ownership migration Step 5: SDF pool seam-owned (migration complete)

- **The SDF voxel-merge scratch pool (`src/sdf.cpp`) is now seam-owned `gpu::Buffer`s** — the last
  raw-GL buffer owner in the tree. The nine `GlBuf` RAII handles (`soup_pos` / `soup_idx` / `dist` /
  `field` / `mc_out` / `mc_cnt` / `tritab` / `splat_box` / `splat_off`) → `gpu::create_buffer`, with
  usage authored from intent (`Storage`, `+CopySrc` on the four read back to CPU: `splat_box` / `field`
  / `mc_cnt` / `mc_out`). The throwaway `GlBuf` struct is gone; `VoxelMergeJob`'s destructor releases
  them explicitly.
- **Every SDF bind group now binds the owned members directly** with their real `.size` — all the
  per-dispatch `gpu::Buffer xView{ size, id }` fabrications (count / expand / sign / mc·nets) are
  deleted. Soup/offset/field CPU uploads route through `gpu::write_buffer`; the `mc_cnt` reset is a
  `write_buffer` of zero (was `glClearBufferData`).
- **Raw GL kept via `.handle` (web-stage concern):** the `dist` far-bits clear (`glClearBufferData` —
  no seam clear primitive), the in-place `mc_out` resize between the extractor count/write passes
  (`glBufferData` — keeps the GL handle so the shared bind group stays valid; WebGPU will need a
  bind-group rebuild there), and the `splat_box` / `field` / `mc_cnt` / `mc_out` readbacks
  (`glGetBufferSubData` → `copy_buffer`+map at the web stage).
- **Buffer-ownership migration is now complete** — no raw-GL-owned buffers remain anywhere; the tree
  should compile under `CHISEL_BACKEND_WEBGPU`. GL build green, `chisel-gl-compute-test` PASS (all five
  `sdf_*` kernels compile+link through the seam), app launches clean (no GL/FBO errors). In-app
  mirror-merge (R=128/R=256, MC + Surface Nets) re-confirm is user-driven.

## 2026-06-25 — WebGPU port, buffer-ownership migration Step 4: remesh SSBOs seam-owned

- **The full remesh SSBO set (`src/compute_remesh.cpp` / `compute_common.cpp`) is now seam-owned
  `gpu::Buffer`s** (`Usage::Storage`) instead of raw `GLuint` — `ping` / `pong` / `norm` / `weights` /
  `pinned` / `trisel` / `indices` / `core_sel` / `trisel_pong`, plus `seam_weld_map`. This was the last
  raw-`GLuint` buffer owner outside the SDF pool (Step 5). `ensure_remesh_smooth_buffers` is grow-only
  (`release_buffer` + `create_buffer`); `seam_weld_map` is folded into the vertex-count grow block.
- **Bind groups point at the owned members directly** with their real sizes — every transient
  `gpu::Buffer` view fabrication is gone, including the `{0, adjacency_*.handle}` size-0 views.
  Raw-GL uploads/copies/readbacks stay via `.handle` (web-stage concern).
- GL build green; behavior unchanged. In-app remesh A/B vs native (select + grow + mirror + smooth,
  mirror on) is user-driven.

## 2026-06-25 — WebGPU port, buffer-ownership migration Step 3c: MultiresGPU residency pool seam-owned

- **The `MultiresGPU` residency pool (`disp` / `frames` / `base` / `snap_pos`) is now seam-owned
  `gpu::Buffer`s** (was the last raw-`GLuint` pool, in `multires_gpu.h`). `ensure` / `snapshot_positions`
  grow them with `release_buffer` + `create_buffer`; `upload_level` / `upload_disp_partial` push partial
  updates through `gpu::write_buffer` instead of `glBindBuffer`+`glBufferSubData`. The pool gets a
  `gpu::Device*` set alongside its `supported` flag (`main.cpp`, both residency sites), so it is non-null
  exactly when the pool is active.
- **`dispatch_multires_diff` / `dispatch_multires_apply` params flipped `GLuint` → `const gpu::Buffer&`**
  (`pos_vbo` + the pool buffers): the bind groups now bind the owned members directly with their real
  sizes — the per-dispatch `gpu::Buffer` view fabrication is gone. `pos_vbo` (always present) stays the
  harmless filler for any slot the current mode skips; `ring_ssbo` keeps its `GLuint` 0/non-zero mode-flag
  role (the ring member, seam-owned since 3b, is bound internally). Callers (`brush.cpp`, `undo.cpp`) drop
  `.handle` on the pool args.
- **Raw GL kept via `.handle` (web-stage concern):** the pen-down `snap_pos` GPU→GPU copy
  (`glCopyBufferSubData`) and the `materialize_cpu` / debug readbacks (`glGetBufferSubData`) — no seam
  copy/map primitive yet. **No raw-GL compute buffer ownership remains except remesh (Step 4) + SDF
  (Step 5).** GL build green, `chisel-gl-compute-test` PASS, app launches clean (no GL/FBO errors);
  in-app GPU-resident undo/redo re-confirm user-pending.

## 2026-06-25 — WebGPU port, buffer-ownership migration Step 3b: multires stage + undo ring seam-owned

- **`multires_stage_ssbo` + `undo_ring_ssbo` are now seam-owned `gpu::Buffer`s** (`Usage::Storage`). The
  `compute.h` members flipped `GLuint` → `gpu::Buffer`; the stage realloc and the undo-ring append go
  through `release_buffer` / `create_buffer` / `write_buffer`; both `dispatch_multires_diff` / `_apply`
  bind the owned members directly (active member when its mode is on, a pos/disp view as the live filler
  when idle).
- **Raw GL kept via `.handle`:** the ring's copy-preserving grow (`glCopyBufferSubData` old→new) and the
  `undo_ring_read` readback (`glGetBufferSubData`) — no seam copy/map primitive yet. The `dispatch_*` sigs
  still take `GLuint ring_ssbo` as a mode flag, so call sites pass `.handle`. GL build green, compute-test
  PASS, app launches clean (256 MB GPU ring up); in-app undo/redo re-confirm user-pending.
  *(backfilled — commit `419d677` shipped without its CHANGES.md entry.)*

## 2026-06-25 — WebGPU port, buffer-ownership migration Step 3a: resident paint (mask/color) seam-owned + alias refresh

- **`renderer.vbo_mask` / `renderer.vbo_color` are now owned `gpu::Buffer`s** (were the last raw-GL
  working-VAO buffers; Step 1 deferred them here). Both carry `Vertex|Storage` — bound as vertex
  attributes by the matcap draw AND written as storage by the mask gate / paint kernels. Created lazily
  by `upload_mesh` via `ensure_buffer`; all the mask/color uploaders (`update_mask*` / `update_color*`)
  now go through `gpu::write_buffer` instead of `glBindBuffer`+`glBufferSubData`.
- **The compute alias is no longer cached once at startup.** `compute.mask_ssbo` / `color_ssbo` are
  non-owning `gpu::Buffer` copies of the renderer's buffers, **re-pointed in `Scene::bind_active_`
  after every `upload_mesh`**. The old set-once alias (`main.cpp`) relied on GL reusing the same handle
  across a `glBufferData` realloc — WebGPU has no in-place resize, so a vertex-count change makes a new
  handle and the stale alias would bind a freed buffer. This was the specific GL-ism Step 1 flagged as
  the reason mask/color were held back to Step 3.
- All the mask/color dispatch sites (`compute_draw` / `compute_mask` / `compute_color` / `compute_move`
  / `compute_limb` / `compute_smooth`) bind the owned alias directly (`&mask_ssbo`); the pen-up
  mask/color readbacks in `brush.cpp finalize()` still poke `.handle` (a GL-only op, web-stage concern).
- **Verified:** gl build green; `chisel-gl-compute-test` PASS (mask kernel reproduces CPU); app launches
  clean (adjacency + mirror_map upload, all pipelines compiled, no GL errors). In-app paint/mask + sculpt
  re-confirm still user-pending.

## 2026-06-25 — WebGPU port, buffer-ownership migration Step 2 cont: smooth/move/limb scratch seam-owned

- **The remaining self-contained scratch SSBOs are now seam-owned `gpu::Buffer`s** (were raw GL
  handles wrapped in views at dispatch): the smooth family's `smooth_dirty_ssbo` + `dirty_verts_ssbo`
  + the CSR `adjacency_offset_ssbo`/`adjacency_list_ssbo`, the move family's `move_affected` /
  `move_weights` / `move_weights_pong` / `move_init_ssbo`, and the limb `limb_pos_scratch_ssbo`.
  Allocation/free go through `create_buffer`/`release_buffer` (grow-only = release + create); bind
  groups point at the owned members directly. Touches `compute_common` (ctor/dtor), `compute_smooth`,
  `compute_move`, `compute_limb`, and the shared consumers `compute_draw` / `compute_mask` /
  `compute_color` / `compute_multires` (dirty-list bind) — plus `compute_remesh` keeps `.handle` views
  on the now-owned adjacency until its own buffers migrate (Step 4).
- Raw-GL *data movement* on these buffers (counter resets, weight clears, ping-pong copy-backs, the
  dirty-list/affected readbacks) still pokes `.handle` — GL-only ops that get seam equivalents at the
  web stage, not an ownership concern.
- **Verified:** gl build green; `chisel-gl-compute-test` PASS; app launches clean (adjacency uploads
  via the owned-buffer path: 2562 verts / 15360 entries, all pipelines compiled, no GL errors). In-app
  sculpt re-confirm (smooth/grab/snakehook + paint) still user-pending.

## 2026-06-25 — WebGPU port, buffer-ownership migration Step 2: draw accum + mirror family seam-owned

- **`accum_ssbo` / `accum_sym_ssbo` / `stroke_norm_ssbo` / `mirror_map_ssbo` are now seam-owned
  `gpu::Buffer`s** (were raw GL handles wrapped in views at dispatch). These are shared sculpt
  infrastructure — `accum`/`stroke_norm` feed draw + crease + pinch + smooth, `mirror_map` drives all
  symmetry — so the whole family migrated as one unit across `compute_draw` (owner), `compute_common`
  (ctor/destructor), and the consumers `compute_crease_pinch` / `compute_smooth` / `compute_remesh`.
  Allocation/free go through `create_buffer`/`release_buffer`; bind groups point at the owned members
  directly (no more per-dispatch view-wrapping).
- **`dispatch_draw_apply`'s `accum_override` param flips `GLuint` → `const gpu::Buffer&`** — the
  symmetrize path passes `accum_sym_ssbo` (now a `gpu::Buffer`) as the accum source.
- Raw-GL *data movement* on these buffers (accum clear/readback, stroke-normal copy) still pokes
  `.handle` — those are GL-only ops that get seam equivalents at the web stage, not an ownership concern.
- **Verified:** gl build green; `chisel-gl-compute-test` PASS; app launches clean (mirror_map uploads via
  the owned-buffer path, draw pipelines compiled, no GL errors); **sculpting confirmed working in-app**
  by the user — draw/crease/pinch/smooth, mirror symmetry, remesh + re-sculpt, undo/redo.
- _Known issue (preexisting, not introduced here):_ a full undo can leave **stale vertex normals**
  (shading doesn't refresh after undoing all the way) — tracked for a later fix.

## 2026-06-25 — WebGPU port, buffer-ownership migration Step 1: mesh pos/norm/ebo are seam-owned

- **`vbo_pos` / `vbo_norm` / `ebo` are now owned `gpu::Buffer`s** (were raw GL handles wrapped in
  views at dispatch). Created via `gpu::create_buffer` with the combined usage they actually need —
  `Vertex|Storage` for pos/norm, `Index|Storage` for ebo — since each is both a render vertex/index
  buffer and a brush-kernel storage buffer (zero-copy resident mesh). This is the first slice of the
  buffer-ownership migration: foreign GL handles can't be wrapped as `gpu::Buffer` views on WebGPU, so
  shared buffers must become seam-owned before the WebGPU backend can bind them.
- **New `ensure_buffer` create-or-grow helper** in the renderer: same-size re-upload keeps the handle
  and `write_buffer`s; a size change `release_buffer`s + recreates (the WebGPU-correct realloc — no
  in-place resize). `upload_mesh` + the partial-update paths (`update_mesh_partial`/`update_mesh_verts`)
  now route pos/norm through the seam; the dead renderer-`vao` attribute setup is gone (the seam render
  pipeline owns the draw-time VAO).
- **Call sites updated** — render/screen-expand/debug binds take the `gpu::Buffer` directly; the
  still-`GLuint` `dispatch_*` params + raw `glBindBuffer` readbacks (brush/undo/scene) pass `.handle`.
  Per-entity display buffers (`g.vbo_*`) and `vbo_mask`/`vbo_color` stay `GLuint` (the latter migrate in
  Step 3 with the `mask_ssbo`/`color_ssbo` aliases).
- **Verified:** gl build green; `chisel-gl-compute-test` PASS; app launches clean (mesh uploads via the
  owned-buffer path, all pipelines `compiled (gpu:: seam)`, no GL/FBO errors); **sculpting confirmed
  working in-app** (deforming brushes + mask/paint regression + undo/redo).

## 2026-06-25 — WebGPU port, render-seam: pick pass + screen-buffer MRT on the gpu:: seam (render port COMPLETE)

- **New seam primitives** (`include/gpu/gpu.h` + GL backend): an offscreen MRT render
  target (`OffscreenTarget` + `create/resize/release_offscreen_target`), an offscreen
  render pass with per-attachment clears and a draw-buffer enable mask
  (`begin_offscreen_pass` / `OffscreenPassDesc` / `ColorOp` / `TexFormat`), and the
  readback abstraction `read_target_region` (GL: `glReadBuffer`+`glReadPixels`; WebGPU
  will use `copyTextureToBuffer`+map). `RenderPass` gained an `offscreen` flag so
  `end_render_pass` rebinds the default framebuffer.
- **Screen-buffer MRT on the seam** — the 4-attachment brush target (R32F depth /
  RGB16F normal / R32UI triid / RG16F bary) + depth RBO is now an `OffscreenTarget`;
  `render_screen_buffers` drives it via a seam render pipeline (loose uView/uProj →
  std140 UBO). `read_depth/normal/triid/bary_region` go through `read_target_region`.
- **Entity-id pick pass on the seam** — `pick_begin/draw/end` render into the shared
  offscreen target writing depth (att 0) + id (att 2) only (the pass's draw-buffer mask
  disables normal/bary). `pick_draw` now binds a pos VBO + EBO instead of a baked VAO
  (UBO carries view/proj once + per-draw entity id); `scene.cpp` updated to match.
- **`screen_expand` compute on the seam** — the indexed→flat triangle-soup expansion is
  now a `gpu::ComputePipeline` (5 storage + a tri_count UBO). **No raw-GL compute remains
  anywhere**, and `screen_vao` + the dead `compile_compute_program` helper are gone.
- **Render-seam port COMPLETE** — every renderer draw/readback path is on `gpu::`; the
  only raw GL left is the deliberately-deferred depth-func/polygon-offset state on the
  debug wireframe (folds into the pipeline desc at the web stage).
- **Verified:** gl build green; `chisel-gl-compute-test` PASS; app launches with the
  `pick` / `screen` / `screen_expand` pipelines all `compiled (gpu:: seam)`, no
  FBO-incomplete, no GL errors. **Functional sculpt/pick correctness is user-driven**
  (the brush back-projection + entity pick readbacks can't be self-verified headless).

## 2026-06-25 — WebGPU port, render-seam: brush cursor + debug wireframe on the gpu:: seam

- **Brush-cursor overlay on the seam** (`draw_cursor`) — the ring, the footprint-shadow disc
  and the centre crosshair become three `gpu::RenderPipeline`s, each with its loose `glUniform`s
  folded into a std140 `Params` UBO at binding 63 (shaders bumped to `#version 430`). The overlay
  geometry is camera-independent (unit ring / unit disc / fixed crosshair), so it is built **once
  at init** into persistent `gpu::Buffer`s instead of regenerating VAOs/VBOs every frame as before.
- **Footprint disc fan → triangle list** — WebGPU has no triangle-fan topology, so the disc is
  emitted as an explicit `Triangles` list (centre, rim[i], rim[i+1] per segment); identical
  coverage + winding to the old `GL_TRIANGLE_FAN`.
- **Debug wireframe overlay on the seam** (`draw_debug_mesh`) — the edge-lines pass moves to a
  `Lines` `gpu::RenderPipeline` with a view/proj std140 UBO; the GL-owned edge index buffer is
  built lazily and bound through the seam. Depth-compare `LEQUAL` + polygon-offset (the seam
  doesn't model depth-func / depth-bias yet) stay as raw GL around the seam draw, restored after.
- **Dead points-path removed** — `debug_vert_program` / `debug_vert_vao` / `debug_vert_frag_src`
  were created but never drawn; deleted while porting the edge path.
- **Verified:** gl build green; `chisel-gl-compute-test` still PASS; app launches with all six
  `[renderer] … pipeline compiled (gpu:: seam)` lines (bg, matcap, cursor, shadow, crosshair,
  debug edge), no GL errors. Visual eyeball is the user step. **Remaining render slice: the
  entity-id pick pass + the screen-buffer MRT** (offscreen `RenderTarget` + async readback).

## 2026-06-25 — WebGPU port, render-seam: background + matcap on the gpu:: seam (render port started)

- **Render-side primitives added to the `gpu::` seam** (`include/gpu/gpu.h`): `RenderPipeline`
  / `RenderTarget` / `RenderPass` + vertex-layout descriptors (`VertexAttr` / `VertexSlot` /
  `VertexFormat` / `Topology`) and the draw ops `begin_render_pass` → `set_pipeline` /
  `set_vertex_buffer` / `set_index_buffer` / `set_bind_group` / `draw` / `draw_indexed` →
  `end_render_pass`. Implemented on the GL backend (`src/gpu/gl_backend.cpp`); the WebGPU
  render backend lands with the web target (the app isn't compiled under webgpu yet).
- **Render bind groups are UBO-only** and reuse the compute `BindGroup` — confirmed *none*
  of the renderer's shaders sample a texture (matcap/bg/cursor are procedural; the picking
  MRT is written then read back, never sampled), so no texture-bind seam extension is needed.
- **Background gradient on the seam** — `bg_program`/`bg_vao` → `gpu::RenderPipeline` +
  `gpu::Buffer`; `draw_background` drives the seam.
- **Matcap mesh draw on the seam** — `draw_mesh` + `draw_display`: `matcap_program` →
  `gpu::RenderPipeline` with the pos/norm/mask/color vertex layout (locations 0/1/2/4),
  depth-tested. The loose `glUniform`s (uView/uProj/facing/objMask/paintVisible) become a
  std140 `Params` UBO at binding 63 (matcap shaders bumped to `#version 430`), uploaded per
  draw via a shared `upload_matcap_params`. The still-raw working/display VBOs are wrapped in
  transient `gpu::Buffer` views at draw, same pattern as the compute port.
- **GL backend detail:** each render pipeline owns a VAO; its vertex layout is replayed onto
  that VAO at draw time from the buffers bound on the pass — mirroring WebGPU's no-VAO model.
- **Verified:** gl build green (`chisel` + `chisel-gl-compute-test`, compute test still PASS);
  app launches, `[renderer] bg pipeline compiled` + `[renderer] matcap pipeline compiled`,
  no GL errors / FBO-incomplete. Visual eyeball is the user step as always.

## 2026-06-24 — WebGPU port, Seam Step 2b: SDF voxel-merge on the gpu:: seam (compute path complete)

- **The whole SDF subsystem ported onto `gpu::`** — the last raw-GL compute subsystem.
  Its 5 GL programs (`count` / `expand` / `sign` / `mc` | `nets`) become job-owned
  `gpu::ComputePipeline`s + per-kernel std140 Params UBOs (binding 63: count 32 B,
  expand 32 B, sign 48 B, mc/nets 32 B). All dispatches — count, expand, the chunked
  winding-sign, and the two-pass MC-or-Nets extractor — now go through
  `begin_compute`/`dispatch`/`submit`; the SDF SSBOs stay GL-owned and are wrapped in
  transient `gpu::Buffer` views at dispatch. Readbacks/uploads stay raw GL (one-shot
  op — the no-readback rule is stroke-only).
- **10 new lockstep shaders** — `shaders/{glsl,wgsl}/sdf_{count,expand,sign,mc,nets}.*`.
  The shared GLSL snippets that `sdf.cpp` used to string-concatenate (`pt_tri_dist` /
  degenerate / band-AABB / `linear_gid`) are now **inlined into each stem** so each is
  self-contained (the build-time embedder does no include injection). ~450 lines of
  inline shader strings + `build_prog` + `set_grid_uniforms` deleted from `sdf.cpp`.
- **Seam `dispatch` gained an optional `groups_y`** (default 1) in `gpu.h` + both
  backends, so SDF's 2D workgroup split past the 65535 per-dim limit (R>=128) routes
  through the seam. Transparent to every existing 1D caller.
- **Myth busted:** SDF needs no group(1)/group(2) split — no single kernel binds more
  than 5 storage buffers (`remesh_smooth`'s 9 stays the high-water mark). CONVENTIONS.md
  corrected.
- **Verified:** clean `-j2` build green; `chisel-gl-compute-test` extended with an SDF
  compile smoke check — all 5 `sdf_*.comp` compile + link through the seam on a real GL
  4.6 context, mask regression still PASS. **Live in-app mirror-merge (R=128/R=256, MC
  + Surface Nets) is user-driven and still pending.**
- **Seam Step 2b is now code-complete** (all brushes + shared helpers + limb + remesh +
  multires/undo + SDF). Next stage: the render-seam port + buffer-ownership migration.

## 2026-06-24 — WebGPU port, Seam Step 2b: multires/undo on the gpu:: seam

- **Both GPU-resident undo kernels ported onto the seam** — `multires_diff` (pen-up
  diff: reproject the world stroke delta into the active level's tangent frames,
  accumulate onto the resident disp; base-level strokes write the live pos; optional
  (old,new) capture into the undo ring) and `multires_apply` (undo/redo: scatter the
  (target,source) disp and reproject the delta into the working VBO; base strokes
  write the absolute target). `multires_*_program` GLuints → `gpu::ComputePipeline`
  + std140 Params UBOs (diff 16 B, apply 32 B); `has_multires_diff()`/
  `has_multires_apply()` gate the dispatches.
- **2 new lockstep shader pairs** (`multires_diff`, `multires_apply`), embedded at
  build time. 7 storage + 1 uniform binding each — under the default WebGPU storage cap.
- The persistent **undo ring** (`undo_ring_*`) stays raw GL buffer management — it
  owns the SSBO the kernels read/write via a view at dispatch. Dirty-vert + stage
  uploads stay raw GL; the seam barriers after dispatch cover the debug readback /
  follow-up normals. Every declared binding is filled (pos_vbo as the harmless filler
  for slots the current mode skips) so no slot is ever left unbound.
- **Verified:** gl build green; gl-compute-test PASS; both pipelines compile at
  runtime. In-app undo/redo correctness is user-driven.
- **Multires/undo done — only SDF left** of the heavy subsystems. SDF is the last
  raw-GL compute subsystem (most buffers; likely needs group(1)/group(2) splits).

## 2026-06-24 — WebGPU port, Seam Step 2b: remesh subsystem on the gpu:: seam

- **All 9 remesh GPU helper kernels ported onto the seam** — the first heavy subsystem.
  `select_stretched`, `select_unmasked`, `grow_selection`, `mirror_selection` (atomicOr),
  `find_pinned`, `smooth_weights`, `remesh_smooth` (tangential ping-pong, 9 storage buffers),
  `seam_snap`, `seam_weld` now dispatch through `gpu::`. The CPU edge split/collapse/flip ops
  (remesh.cpp) are untouched; these run around them. Remesh is one-shot / user-paced, so the CPU
  readbacks are kept (the no-readback rule is stroke-only).
- `remesh_*_program` GLuints → `gpu::ComputePipeline` + per-kernel 16-byte std140 Params UBOs;
  the external guard in remesh.cpp goes through new `has_remesh_smooth()`. The remesh scratch SSBOs
  stay GL-owned (wrapped in views at dispatch); uploads/copies (grow/mirror snapshots, core-sel)/
  readbacks stay raw GL, with the pre-dispatch barriers after each raw-GL copy kept explicit (the
  seam only barriers after dispatch). Ping-pong (grow rings, remesh_smooth 3-step) = two bind groups
  swapping the in/out slots, matching the move/limb pattern.
- **18 new lockstep shader pairs** in shaders/{glsl,wgsl}/, embedded at build time. `remesh_smooth`
  binds 9 storage buffers — at the default WebGPU `maxStorageBuffersPerShaderStage`; if a browser
  caps lower it'll need a group(1)/group(2) split (noted in CONVENTIONS.md).
- **Verified:** gl build green; gl-compute-test PASS; all 9 remesh pipelines compile at runtime
  (20 seam pipeline groups total). In-app remesh correctness pending (user-driven).
- **First heavy subsystem done.** Remaining raw GL: multires/undo · SDF.

## 2026-06-24 — WebGPU port, Seam Step 2b: limb (snakehook) brush on the gpu:: seam

- **Limb drag + relax ported onto the seam** — the last brush-adjacent kernels. `limb_drag`
  (per-dab incremental grab: `pos += (delta*w.x + mirror_delta*w.y)*(1-mask)`) and `limb_relax`
  (ping-pong tangential normal-stripped Laplacian over the captured set, with the tip-bias drift)
  now dispatch through `gpu::`. The capture side already rode on the seam via grab (move_capture /
  move_weight_smooth / readback_move_affected).
- Loose uniforms → std140 Params UBOs: drag 16 B `{delta}`, relax 32 B `{vertex_count, lambda,
  tip_bias, tip_dir}`. `limb_*_program` GLuints → `gpu::ComputePipeline` + UBO `gpu::Buffer`; checks
  go through new `has_limb()` (gates both kernels). The relax ping-pong is two bind groups swapping
  slots 29 (src) / 0 (dst) each iteration — same shape as move_weight_smooth; the scratch snapshot
  and even-iter copy-back stay raw GL (`glCopyBufferSubData`), buffers GL-owned, wrapped in views.
- **New lockstep pairs** `limb_drag.{comp,wgsl}` + `limb_relax.{comp,wgsl}`, embedded at build time.
  relax uses 8 storage buffers — at the default WebGPU `maxStorageBuffersPerShaderStage`, no split.
- **Verified:** gl build green; gl-compute-test PASS; both limb pipelines compile at runtime
  (11 seam pipelines total). In-app sculpt confirmation pending (user-driven).
- **All brushes are now on the seam.** Remaining raw GL: remesh · multires/undo · SDF.

## 2026-06-24 — WebGPU port, Seam Step 2b: stroke_smooth (pen-up autosmooth) on the gpu:: seam

- **Pen-up autosmooth ported onto the seam** — `stroke_smooth_apply` (single mild uniform Laplacian
  over a dirty-vert id list, mask-shielded; no normal projection by design) now dispatches through
  `gpu::`. `u_dirty_count`/`u_strength` uniforms → a 16-byte std140 Params UBO; checks go through new
  `has_stroke_smooth()` (brush.cpp call site updated). Shares the `dirty_verts_ssbo` upload (raw GL)
  with compute_normals.
- **New lockstep pair** `stroke_smooth_apply.{comp,wgsl}`, embedded at build time.
- **Verified:** gl build green; pipeline compiles at runtime (9 seam pipelines total).
- All of `compute_smooth.cpp` is now on the seam (smooth brush + compute_normals + stroke_smooth).

## 2026-06-24 — WebGPU port, Seam Step 2b: compute_normals on the gpu:: seam

- **Shared per-stroke normal recompute ported onto the seam** — `compute_normals` (one thread per
  dirty vertex, area-weighted 1-ring face normals) now dispatches through `gpu::`. The `u_dirty_count`
  uniform → a 16-byte std140 Params UBO; truthiness checks go through new `has_normals()` (call sites
  in scene.cpp + brush.cpp updated). First **non-brush** kernel on the seam, and the most-exercised
  one — it runs after every deforming brush (and on undo/redo), so all brush shading now routes the
  normal recompute through the seam.
- **New `.comp` sibling** `compute_normals.comp` (the `.wgsl` already existed from a Stage-3 probe;
  now a real lockstep pair, embedded at build time).
- The dirty-vert id list (`dirty_verts_ssbo`, shared with `stroke_smooth`) stays GL-owned — upload
  stays raw GL; only the dispatch moved.
- **Verified:** gl build green; pipeline compiles at runtime; exercised after every brush stroke.

## 2026-06-24 — WebGPU port, Seam Step 2b: paint (color) on the gpu:: seam

- **Paint ported onto the seam** — both kernels now dispatch through `gpu::`: `color_paint`
  (per-dab world-distance gate, dual-anchor mirror, lerp-to-colour on the packed RGBA8 buffer +
  dirty list; 64-byte std140 Params UBO) and `color_smooth` (paint-smooth gesture: blend each
  colour toward its 1-ring neighbour average; 48-byte UBO, 7 storage buffers). Loose uniforms gone;
  checks go through new `has_color()` / `has_color_smooth()` (4 call sites in brush.cpp/main.cpp).
- **New shader pairs:** `color_{paint,smooth}.{comp,wgsl}`, lockstep, embedded at build time. WGSL
  uses `pack4x8unorm`/`unpack4x8unorm` (the WGSL spelling of GLSL `packUnorm4x8`).
- Colour / mask / dirty / adjacency buffers stay GL-owned (views at dispatch); dirty-counter reset
  stays raw GL.
- **Verified:** gl build green; both pipelines compile at runtime; paint + paint-smooth confirmed
  in-app (incl. mirror + mask-shield).
- **This clears the brush list** — every sculpt + paint brush now runs through the seam. Remaining
  raw-GL is all non-brush: `compute_normals`, `stroke_smooth`, limb drag/relax, remesh, multires, SDF.

## 2026-06-24 — WebGPU port, Seam Step 2b: grab/move + smooth on the gpu:: seam

- **Grab/move ported onto the seam.** Three stateful kernels now dispatch through `gpu::`:
  `move_capture` (32-byte std140 Params UBO), `move_weight_smooth` (no UBO — sized to the affected
  set, ping-pong driven host-side by two bind groups), `move_apply` (16-byte UBO). Limb rides along
  free — it reuses `move_capture` + `move_weight_smooth` + `readback_move_affected` verbatim. Loose
  uniforms gone; checks go through new `has_move()`.
- **Smooth ported onto the seam** — and it turned out **buffer-only**, contra the handoff: the
  triid/bary pick read is CPU-side back-projection in `brush.cpp`, *not* a compute input, so no
  texture-bind seam work was needed. Three kernels: `smooth_accum` (32-byte UBO), `smooth_apply`
  (16-byte UBO; dropped the dead `u_iteration` uniform), `smooth_mirror_apply` (16-byte UBO). The
  per-iteration mirror reflection (the seam-pinch fix) is preserved. Checks go through `has_smooth()`.
- **New shader pairs:** `move_{capture,weight_smooth,apply}.{comp,wgsl}` and
  `smooth_{accum,apply,mirror_apply}.{comp,wgsl}`, lockstep, embedded at build time.
- Move/affected/weights/init and accum/dirty/mirror-map buffers stay GL-owned (wrapped in views at
  dispatch); clears, counter resets, the odd-iteration weight copy-back stay raw GL.
- **Verified:** gl build green; all pipelines compile at runtime ("pipeline compiled (gpu:: seam)");
  grab confirmed sculpting in-app; smooth confirmed matching the untouched `chisel-public-src`
  reference (incl. the known normal-projection distribution behavior over grabbed/stretched geometry).
- Seam'd brushes so far: mask, draw, inflate, crease, pinch, grab/move, smooth. Remaining raw-GL:
  limb's own kernels (drag/relax), color, plus `compute_normals` / `stroke_smooth` / remesh / multires
  / SDF. Next: color or limb.

## 2026-06-24 — WebGPU port, Seam Step 2b: crease + pinch on the gpu:: seam

- **Crease + pinch ported onto the seam.** Both are accum-only kernels — they deposit into the shared
  accum buffer and reuse the already-seamed `draw_apply` / `symmetrize` / `mirror_apply` for the apply
  side, so only the two accumulate dispatches needed porting. Loose uniforms → std140 Params UBOs
  (crease 112 B, pinch 96 B); checks go through new `has_crease()` / `has_pinch()`.
- **New shader pairs** (neither had `.wgsl` before): `crease_accum.{comp,wgsl}` and
  `pinch_accum.{comp,wgsl}`, lockstep, embedded at build time.
- **Verified:** gl build green; both pipelines compile at runtime ("pipeline compiled (gpu:: seam)");
  crease + pinch (incl. the negative/flatten pinch direction) confirmed sculpting in-app.
- Seam'd brushes so far: mask, draw, inflate, crease, pinch. Remaining raw-GL: grab/move, smooth,
  limb, color (+ remesh / multires / SDF). Next: smooth or grab.

## 2026-06-24 — WebGPU port, Seam Step 2b: draw + inflate brush on the gpu:: seam

- **Draw/inflate ported onto the seam** — all four kernels now dispatch through `gpu::`:
  `draw_accum` (112-byte std140 Params UBO), `draw_apply`, `draw_accum_symmetrize` and
  `draw_mirror_apply` (the latter three share a 16-byte vertex-count UBO). Inflate rides along —
  it's the same `draw_accum` kernel with the `inflate` flag, not a separate shader. Loose uniforms
  are gone; availability checks go through new `has_draw()` / `has_draw_symmetrize()` accessors.
- **Wrote the missing WGSL siblings.** `draw_accum_symmetrize.wgsl` and `draw_mirror_apply.wgsl`
  didn't exist; added both (lockstep with their new `.comp` files) so the WebGPU side has the whole
  draw path. Plus the `.comp` siblings for `draw_accum` / `draw_apply` (which already had `.wgsl`).
- Accum / stroke-normal / mirror-map buffers stay GL-owned for now (wrapped in `gpu::Buffer` views
  at dispatch); they migrate to `gpu::Buffer` with the buffer-ownership pass. The seam's GL backend
  issues a superset of the old `glMemoryBarrier` calls, so ordering is preserved.
- **Verified:** gl build green; `chisel-gl-compute-test` still PASS; all four draw pipelines compile
  at runtime ("pipeline compiled (gpu:: seam)"); draw + inflate + mirror-mode sculpting confirmed
  in-app, and the untouched brushes (grab/crease/pinch/…) still behave (no regression from the
  shared-`ComputeState` struct surgery).
- Next: crease + pinch onto the seam (structurally closest to draw).

## 2026-06-24 — WebGPU port, Seam Step 2b (start): mask kernel in the real app on the gpu:: seam

- **First real `ComputeState` kernel ported onto the seam.** `init_mask` / `dispatch_mask_paint` no
  longer touch raw GL — they build a `gpu::ComputePipeline` + bind group and dispatch through the
  `gpu::` seam, so the *full chisel app* now runs the mask brush via the same RHI the WebGPU port
  uses. Loose `glUniform`s are gone: a persistent std140 Params UBO (binding 63, `BIND_PARAMS`) is
  uploaded per dab, byte-identical to the kernel's `Params` block. Hot path stays allocation-free on
  GL (the transient bind group is a POD fill + `glBindBufferBase`).
- **Shaders are embedded at build time now.** `cmake/embed_shaders.cmake` turns `shaders/{glsl,wgsl}/*`
  into a generated `gpu_shaders_generated.h` exposing `gpu::embedded_shader(name)` — the app compiles
  the canonical `mask_paint.comp` straight in (no runtime shader dir, no inline copy to drift). The
  `chisel` target gains `CHISEL_BACKEND_GL` + links `gl_backend.cpp`.
- **Verified:** gl build green (`chisel` + `chisel-gl-compute-test`); the compute test still matches
  the CPU reference (touched 135 / masked 74 / max 1.000, PASS); the app launches and runs.
- **Fixed a latent gl-build break:** the `imgui` static lib globbed `external/imgui/*.cpp`, which
  swept in `imgui_impl_wgpu.cpp` (vendored in Stage 3) and failed for lack of webgpu headers — the GL
  build just hadn't been recompiled since. The glob now excludes the WGPU backend.
- Next: port the remaining brushes onto the seam one at a time (draw → smooth → crease/pinch → …),
  each a lockstep `.comp`+`.wgsl` pair behind `gpu::embedded_shader`.

## 2026-06-24 — WebGPU port, Seam Step 2a: gpu:: GL backend (seam is now dual-backend)

- **The seam now has two backends.** New `src/gpu/gl_backend.cpp` implements the `gpu::` compute RHI
  on OpenGL 4.3 (immediate-mode: dispatch/copy run on the spot, `glMemoryBarrier` between dependent
  steps stands in for WebGPU's automatic inter-pass sync). Backend is a build-time choice —
  `CHISEL_BACKEND_GL` vs `CHISEL_BACKEND_WEBGPU`; the header stores GL handles as plain `unsigned int`
  so it never pulls in glad.
- **Per-backend shader sources.** `create_compute_pipeline` now takes a `gpu::ShaderSources{ wgsl, glsl }`;
  each backend compiles its own. Added `shaders/glsl/mask_paint.comp` — the GLSL 430 sibling of
  `mask_paint.wgsl`, same ComputeBinding bindings + the same std140 Params UBO at binding 63 (the GL
  kernels move from loose uniforms to the UBO so both backends share the `*ParamsGPU` upload structs).
- **GL backend proven independently** by `chisel-gl-compute-test` (the native sibling of the WebGPU
  probe's compute check): runs the mask kernel through `gpu::` on a real headless GL 4.3 context and
  compares against a CPU reference of the same kernel — **GPU touched 135 / masked 74 / max 1.000 ==
  CPU**, PASS, exit 0. WebGPU probe unchanged (draw 148/2562 max 0.4407, no validation errors).
- This is the chosen **dual-backend** model: native + web will run the *same* `gpu::`-based
  `ComputeState` through different backends (one codebase, no drift).
- **Next: Seam Step 2b** — rewrite the real `ComputeState` compute dispatches onto `gpu::`, kernel by
  kernel (each gets a `.comp` + `.wgsl` lockstep pair and a Params UBO), native `gl` build staying green.

## 2026-06-24 — WebGPU port, Seam Step 1: gpu:: compute RHI + probe routed through it

- **The GPU seam exists.** New `include/gpu/gpu.h` (interface) + `src/gpu/webgpu_backend.cpp`
  (wgpu-native impl) introduce the thin `gpu::` RHI from the port plan, sized to exactly what
  Chisel's compute path does: `Buffer` (create/write/release), `ComputePipeline` (WGSL + bind-layout
  keyed on the ComputeBinding enum), `BindGroup`, `ComputeBatch` (begin → dispatch* → copy → submit),
  and a one-shot `map_read`. Backend is chosen at **build time** (`CHISEL_BACKEND_WEBGPU` from CMake)
  — no runtime polymorphism; each type holds raw backend handles guarded by the backend macro.
- **The probe's whole compute path now goes through the seam.** `chisel-wgpu-window` creates its
  brush buffers, the mask + draw_accum/apply/compute_normals pipelines, bind groups, per-dab
  dispatches and readbacks via `gpu::` instead of raw `wgpu*`. Shared mesh buffers (pos/nrm/idx/mask)
  are `gpu::Buffer`; the still-raw render/pick path binds them via `.handle` (the documented Stage-3
  bridge). ~200 lines of inline pipeline/bindgroup/encoder boilerplate collapsed into seam calls.
- **First consumer validates the abstraction against known-good numbers.** Headless output is
  byte-identical to the pre-seam runs: **Draw** → per-dab ~117–131 touched, final 148/2562 displaced
  max 0.4407; **Mask** (`CHISEL_PROBE_BRUSH=mask`) → per-dab 128→34, final 108/2562 max 1.000. Both
  exit 0, no validation errors. (X11's `glfw3native.h` `#define None` forced dropping the enum's
  `None` member — noted in the header.)
- **Deferred (not blocking):** dual-backend question (whether native GL `ComputeState` also rewrites
  onto the seam, or the seam stays WebGPU-only) — decided when Seam Step 2 wires the real `ComputeState`.
- **Next: Seam Step 2** — port the real `ComputeState` compute path onto `gpu::` under
  `CHISEL_GPU_BACKEND=webgpu`, reusing the canonical `.wgsl` kernels.

## 2026-06-24 — WebGPU port, Stage 5 (draw): first deforming brush end-to-end

- **Draw/inflate brush running on WebGPU** — the first brush that mutates geometry. Three new WGSL
  kernels ported 1:1 from `src/compute_draw.cpp` / `compute_smooth.cpp`: `draw_accum.wgsl`,
  `draw_apply.wgsl`, `compute_normals.wgsl`. The dab is one compute pass of three sequential
  dispatches (accum → apply → normals); WebGPU serializes the storage deps between dispatches, so
  no explicit barriers (per `shaders/wgsl/CONVENTIONS.md`).
- **Portable float-atomic accumulation proven.** WGSL has no float atomics, so `draw_accum` deposits
  displacement via the uint-bits + `atomicCompareExchangeWeak` CAS loop (the GL
  `!has_native_float_atomics` path) into a 4-u32-per-vertex accum buffer `{disp.xyz, weight}`;
  `draw_apply` bitcasts it back, scales by `(1 - mask)`, adds to the position SSBO, and appends to the
  dirty list. `DrawAccumParamsGPU` is a 112-byte std140 UBO (static_assert-guarded).
- **Position writeback + renormalize visible next frame.** `posVB` doubles as the compute positions
  SSBO (`Vertex|Storage|CopySrc`); `compute_normals` recomputes vertex normals over CSR
  vertex→triangle adjacency (uploaded from `mesh.vert_tri_*`) so the deformed cap shades correctly.
  Draw reads its push direction from a **frozen** stroke-normal snapshot (separate from the live
  normals `compute_normals` overwrites), avoiding the GL feedback loop. The probe recomputes all
  normals each painting dab (identity dirty list); the partial-list path the `.wgsl` already supports
  is a later step.
- **Brush is toggleable in the UI** (Draw default / Mask radio). Headless auto-paints center with the
  selected mode. Mask path unchanged.
- **Verified:** `CHISEL_PROBE_FRAMES=8` (Draw) → accum+apply+normals pipelines ready; per-dab
  ~117–131 verts touched; final one-shot position readback = **148/2562 verts displaced, max 0.4407
  world units** (proves the GPU writeback persisted), exit 0, no validation errors.

## 2026-06-24 — WebGPU port, Stage 5 (start): mask brush end-to-end

- **First compute brush running on WebGPU.** `chisel-wgpu-window` now drives the mask-paint kernel
  (`shaders/wgsl/mask_paint.wgsl`, the already-translated reference) as a real compute pipeline:
  bind group `{positions(0,ro), mask(12,rw), dirty(6,rw), params UBO(63)}`, dispatched
  `ceil(vcount/256)` workgroups. Params UBO is a 48-byte `MaskParamsGPU` laid out byte-identical to
  the WGSL std140 `Params` (static_assert guards the size).
- **Pick FBO (Stage 4) feeds the brush.** Each frame the pick pass renders triid; the brush point's
  triangle id is read back, and its **centroid** (CPU, from the mesh) becomes the world-space anchor —
  no depth unprojection needed. Headless (`CHISEL_PROBE_FRAMES`) auto-paints screen-center; interactive
  paints under the cursor on LMB (gated by `io.WantCaptureMouse`).
- **Mask doubles as storage + vertex attribute.** The mask SSBO has `Storage|Vertex|CopySrc` usage, so
  a compute dab is visible on the very next mesh draw with no copy: the matcap fragment now reads
  `@loc2` mask and applies the GL tint `val *= mix(1.0, 0.4, mask)`. ImGui panel shows under-cursor
  triangle, last-dab masked count, and a Clear-mask button.
- **WGSL loaded from the canonical `.wgsl` file at runtime** (CMake injects `CHISEL_WGSL_DIR`) — no
  inlined copy to drift. Build-time embedding lands with the gpu:: seam.
- **Verified:** `CHISEL_PROBE_FRAMES=8` → mask pipeline ready; per-dab masked count decays
  128→34 as the center cap saturates (kernel's no-op early-out); final whole-mask readback =
  **108/2562 verts masked, max 1.000**; 8 frames, exit 0, no validation errors. The one-brush
  milestone is met — the remaining ~29 kernels follow this same pattern.

## 2026-06-23 — WebGPU port, Stage 4: picking FBO (MRT + async readback)

- **`chisel-wgpu-window` now runs the pick-FBO render path** — an offscreen MRT pass that ports
  renderer.cpp's `screen_buf_*` shaders: three color targets `{linear depth R32Float, world normal
  RGBA16Float, triangle-id R32Uint}` plus a private `Depth24Plus` z-buffer. The mesh is de-indexed
  into a flat per-triangle-vertex layout (3 unique verts/tri, each carrying its triangle index, via
  `buildExpanded` — the same data renderer.cpp's `screen_expand` compute kernel produces) so the flat
  `triid` attribute is well-defined. Reuses the existing camera bind group.
- **Async `MAP_READ` readback proven.** After submit, `wgpuCommandEncoderCopyTextureToBuffer` stages
  the center pixel's triangle id (256-byte `bytesPerRow` alignment honored) into a `MapRead|CopyDst`
  buffer, then `wgpuBufferMapAsync` + a `wgpuDevicePoll(device, true, …)` busy-wait fires the map
  callback — a synchronous one-shot, legal because (like the real app) the probe only reads back at a
  discrete moment, never mid-stroke. Triangle-id target clears to `0xFFFFFFFF` ("no triangle").
- **Verified:** `CHISEL_PROBE_FRAMES=8 ./build-wgpu/chisel-wgpu-window` → pick pipeline ready, each
  frame reads back the center-pixel triangle id (settles to **1442** of 5120 — a real front-facing
  triangle, not the background sentinel), 8 frames presented, exit 0, no validation errors. **Stage 4
  is complete.** Next: Stage 5 brushes, starting with mask end-to-end.

## 2026-06-23 — WebGPU port, Stage 3 (finale): Dear ImGui via imgui_impl_wgpu

- **`chisel-wgpu-window` now renders a full Dear ImGui frame over the 3D scene.** Vendored
  `imgui_impl_wgpu.{h,cpp}` from the matching ImGui **1.92.8** tag into `external/imgui/`. New CMake
  `imgui_wgpu` static lib (core + GLFW platform backend + WGPU renderer backend) — sources listed
  explicitly, **not** globbed, so `imgui_impl_opengl3.cpp` (needs a GL loader) is excluded. Compiled
  with `IMGUI_IMPL_WEBGPU_BACKEND_WGPU`.
- **UI drawn in its own `loadOp=Load` pass with no depth attachment** (the renderer pipeline carries
  `DepthStencilFormat=Undefined`), composited after the 3D pass in the same command encoder — the
  clean UI-last order the app will use. Platform init is `ImGui_ImplGlfw_InitForOther` (chains to the
  pre-installed framebuffer-resize callback). Demo window + a small Chisel panel (FPS, mesh stats, a
  pitch slider bound to the camera) exercise the font-atlas texture, scissor, and dynamic vtx/idx
  buffers.
- **Patched the vendored backend for wgpu-native v29 (3 spots, each marked `// CHISEL PATCH`).** v29
  ships the *unified* webgpu-headers, which the stock `_WGPU` path doesn't yet assume: (1)
  `WGPUProgrammableStageDescriptor` → `WGPUComputeState` alias now also applied on `_WGPU`; (2)
  `WGPUVertexAttribute` gained a leading `nextInChain`, so use the DAWN-style initializers; (3)
  surface-status `_OutOfMemory`/`_DeviceLost` → `_Error`/`_Lost`. In every case the backend's DAWN
  branch already matched v29; the patches just route `_WGPU` to it.
- **Verified:** `CHISEL_PROBE_FRAMES=8 ./build-wgpu/chisel-wgpu-window` → ImGui ready, 8 frames
  presented, exit 0, no wgpu-native validation errors. **Stage 3 (render path) is complete.**
- Next: Stage 4 — picking FBO (MRT depth/normal/triangle-id + async `MAP_READ` readback at
  pen-down/up), the groundwork the brush stages depend on.

## 2026-06-23 — WebGPU port, Stage 3 (sub-step 2): real mesh, camera UBO, overlay passes

- **`chisel-wgpu-window` now renders a real, camera-transformed mesh.** Pulls the GL-free CPU
  sources (`sphere.cpp`, `mesh.cpp`, `camera.cpp`) into the probe target and builds an icosphere
  (4 subdivisions, 2562 verts / 5120 tris), `build_adjacency` + `recompute_normals`. SOA is
  repacked into **two separate vertex buffers** (position `@location 0`, normal `@location 1` —
  closest mapping to `mesh.h`'s SOA layout) plus a `Uint32` index buffer → `DrawIndexed`.
- **Camera UBO** `{ mat4 view; mat4 proj; }` driven by `camera.cpp`. A GL→WebGPU **z-clip
  correction** (`[-1,1] → [0,1]`) is pre-multiplied into the projection (`makeProjCorrected`), so
  the reference camera math is reused untouched and the NDC-z difference is absorbed in one matrix.
  Bind-group-layout / pipeline-layout / bind-group wired; depth buffer (`Depth24Plus`, `Less`),
  recreated on resize.
- **Matcap fragment ported 1:1.** The GL "matcap" is *procedural* (view-space-normal shading, no
  texture), so it carries over verbatim — there is no matcap texture to load. The handoff's "load
  matcap texture" item was therefore moot.
- **Two overlay pipelines composed in the same render pass:** a world-space wireframe cube via
  **line-list topology** (reuses the camera bind group, depth-tested / no depth-write → front edges
  show, back edges occluded by the mesh) and a screen-space **alpha-blended disc** (the brush
  "shadow" footprint; own blend state, depth-ignored). Proves blend state, line topology, and
  multi-pipeline depth compositing — the primitives the cursor/shadow and ImGui passes will need.
- **Verified:** `CHISEL_PROBE_FRAMES=5 ./build-wgpu/chisel-wgpu-window` → mesh + overlay pipelines
  ready, 5 frames presented, exit 0, no wgpu-native validation errors. (No XWD→PNG tooling on this
  box, so no screenshot — headless frame-count is the proof, same as prior steps.)
- Next (Stage 3 finale): ImGui via `imgui_impl_wgpu` (must vendor — only glfw+gl3 backends are in
  `external/imgui/` now), then Stage 4 picking FBO (MRT + async readback).

## 2026-06-23 — WebGPU port, Stage 3 (sub-step 1): first triangle

- **`chisel-wgpu-window` now draws a triangle, not just a clear.** Added a `RenderPipeline` from one
  inline WGSL module (`vs_main`/`fs_main`), with the color target format matched to the surface
  format and `writeMask=All`, `multisample.count=1`, `TriangleList`. Frame loop does
  `SetPipeline` + `Draw(3,1,0,0)` inside the existing clear pass — Chisel-orange triangle on the
  teal clear. Vertices are baked in the shader via `@builtin(vertex_index)` (no vertex buffer yet).
- **Verified:** `CHISEL_PROBE_FRAMES=5 ./build-wgpu/chisel-wgpu-window` → pipeline ready, 5 frames
  presented, exit 0, no wgpu-native validation errors. Proves the pipeline/shader-module/draw path
  independently of mesh + buffer plumbing.
- Next (Stage 3 sub-step 2): vertex-buffer layout + one MeshEntity's SOA buffers + camera UBO
  (std140), then the matcap fragment, then ImGui via `imgui_impl_wgpu`.

## 2026-06-23 — WebGPU port, Stage 2 (Step 2): first on-screen cleared frame

- **`chisel-wgpu-window` probe presents a cleared swapchain frame.** GLFW window
  (`GLFW_NO_API`) → `WGPUSurface` from the X11 window (`WGPUSurfaceSourceXlibWindow`) →
  surface-compatible adapter → device + queue → format from `wgpuSurfaceGetCapabilities` →
  `wgpuSurfaceConfigure` (RenderAttachment, Fifo) → per-frame render pass `loadOp=Clear`
  (Chisel teal) / `Store` → `wgpuSurfacePresent`. Framebuffer-resize reconfigures the surface;
  Outdated/Lost current-texture is handled by reconfigure-and-skip. New CMake target in the
  `webgpu` branch links glfw + X11; the `gl` build stays untouched.
- **Verified on this box:** `CHISEL_PROBE_FRAMES=5 ./build-wgpu/chisel-wgpu-window` → surface
  created, device+queue ready, surface format selected, 5 frames presented, exit 0. Written
  against the real v29 `webgpu.h` (Surface/SurfaceTexture/RenderPass C API).
- Next: Stage 3 — render path (first triangle via a RenderPipeline + WGSL vert/frag, then the
  matcap mesh + camera UBO; ImGui via `imgui_impl_wgpu`, still to vendor).

## 2026-06-23 — WebGPU port, Stage 2 (Step 1): wgpu-native toolchain proven

- **`CHISEL_GPU_BACKEND=webgpu` now builds + runs.** CMake fetches the wgpu-native v29.0.0.0 prebuilt
  (FetchContent, platform-selected URL, into `build*/_deps` — gitignored) and builds the bring-up
  probe `chisel-wgpu-probe` (`src/gpu/wgpu_probe.cpp`); the `gl` build is skipped via `return()` and
  is byte-for-byte unchanged. `IMPORTED_NO_SONAME` on the SONAME-less prebuilt so the probe runs from
  any cwd.
- **Verified on this box:** probe creates a WGPUInstance, requests an adapter, and reaches the real
  GPU — *AMD Radeon Vega 8 (RADV RAVEN), Mesa, Vulkan backend, integrated*. Native WebGPU dev is
  therefore fully buildable+runnable locally (only the browser/Emscripten target needs a separate
  setup). Probe written against the real v29 `webgpu.h` (Future/callback-info API), not a guess.
- Next: Stage 2 Step 2 — GLFW window + WGPUSurface + swapchain + clear frame.

## 2026-06-23 — WebGPU port, Stage 1: foundation

- **CMake `CHISEL_GPU_BACKEND` option (`gl` | `webgpu`), default `gl`.** Inert scaffold: the `gl`
  reference backend configures exactly as before (verified); selecting `webgpu` fails loudly
  ("not buildable yet, Stage 2") rather than silently producing a GL build under a webgpu label.
- **`shaders/wgsl/` established with the reference translation.** Ported the mask brush kernel
  (`compute_mask.cpp` GLSL 430 → `mask_paint.wgsl`) as the worked example, plus `CONVENTIONS.md`
  codifying the GLSL→WGSL rules: keep the `ComputeBinding` enum as `@group(0) @binding(N)`, loose
  uniforms → a `Params` UBO at reserved binding 63 (std140 layout), drop `glMemoryBarrier`, keep the
  uint-bits+CAS accum path (no WGSL float atomics), async readback only at pen-down/pen-up/one-shot.
- Full staged plan tracked in `../webgpu-port-plan.md` (Stages 1–9). Native build untouched.

## 2026-06-23 — Fork: WebGPU edition (chisel-webgpu)

- **Forked `chisel-public-src` → `chisel-webgpu`** to start the WebGPU/itch.io port. Git history kept; `origin` renamed to `native-upstream` so the WebGPU tree can't accidentally push to the native repo.
- **README rewritten for the WebGPU edition.** Reframed as browser-first (Dawn-backed WebGPU, one C++ codebase → native + web), browser-only itch.io distribution, browser-appropriate file I/O / pen-pressure / fullscreen notes, and a WIP status banner. Native OpenGL 4.3 build remains the reference implementation upstream.

## 2026-06-23 — Multimesh sync: stop stale CPU mesh from clobbering live GPU edits

- **Inserting a mesh after a GPU brush stroke no longer makes the previous entity's strokes vanish, switching to paint no longer breaks its normals, and a full undo no longer breaks normals.** All three were the same bug. Since the blood-moon GPU-resident "flip", a stroke deliberately leaves the active entity's CPU mesh stale (`mark_cpu_dirty`) — the truth lives in the working VBO + disp/base SSBOs, reconciled lazily by `MultiresGPU::materialize_cpu`. Two readers acted on the stale CPU copy without reconciling first.
- **Fix 1 — `Scene::bind_active_` (`scene.cpp`):** the outgoing-entity flush (and its `materialize_cpu`) only ran on a *real* active-entity switch (`bound_active_id_ != id`), but `upload_mesh(in->mesh)` ran unconditionally. A same-id rebind — exactly what `add_preview`'s `sync()` does on insert (active id unchanged) — therefore re-uploaded the *stale* CPU positions over the working VBO that still held the live stroke → strokes vanished until undo. Now a same-id rebind calls `materialize_cpu` first, so the re-upload is a faithful round-trip. Self-guards on `cpu_dirty`, so the legit CPU→GPU push paths (splice/cascade after remesh/project) are untouched.
- **Fix 2 — `MultiresGPU::materialize_cpu` (`multires_gpu.cpp`):** the choke pulled working-VBO positions back into `mesh.pos_*` but never refreshed `mesh.norm_*`, so the materialized CPU mesh carried reverted/edited geometry with stale normals — wrong the instant it fed `upload_mesh`/`upload_display` (both read `mesh.norm_*` directly). Added `recompute_normals_partial(dirty_verts)` after the position readback: partial, no heap churn, derives correct 1-ring normals from the fresh positions. This also fixes the **normals breaking on a full undo** — the in-place GPU-ring undo path marks the CPU dirty without normals, and the eventual materialize now restores them — plus normals on a genuinely-switched-away entity.
- **Validated in-app** (user): move-stroke → insert sphere keeps the strokes; paint-mode + full-undo normals are clean. Known residual: the live GPU-ring undo only re-dispatches `compute_normals` over the moved verts (not the 1-ring), so a hairline seam can sit on the working buffer until the next materialize/sync cleans it — sub-visible, candidate to tighten that one dispatch later.

## 2026-06-23 — Smooth brush: no more pinch/crease across the mirror plane

- **Smoothing across the mirror plane no longer leaves a pinch/crease at x=0.** The smooth brush's accum pass only weights the anchor-side lobe (mirror gate), so the opposite lobe stayed frozen through all 3 Laplacian iterations and was only reflected onto its twin once, at the end of the dab. A vert whose 1-ring crosses x=0 was therefore averaging against that stale, un-smoothed wall every pass → the seam band under-relaxed relative to its surroundings and stood proud as a symmetric crease ("smooths fewer tris near the x plane").
- **Fix: re-impose the mirror reflection after _each_ smoothing iteration, not just once at the end** (`dispatch_smooth` loop in `compute_smooth.cpp`). Now the cross-seam neighbours are the fresh mirror of the just-smoothed lobe, so the seam band relaxes in lockstep with the rest of the patch. Symmetry stays byte-exact (each side is still a literal reflection). Cost is 2 extra trivial full-buffer reflection dispatches per dab. The redundant end-of-dab `dispatch_smooth_mirror_apply` call in `brush.cpp::apply_smooth` is removed. Covers the dedicated smooth brush + the shift-to-smooth gesture; pen-up autosmooth was already symmetric (twins ride in `snap_list`) and is untouched. **Validated in-app** (user): seam pinch gone, mirror-off path unchanged.
- **Smooth brush is now normal-projected (directionality fix), with a seam-band fallback.** The uniform (umbrella) Laplacian's move has a tangential component that slides verts sideways toward denser parts of the 1-ring — a directional drift on irregular meshes (smoothing visibly "pulls" one way). The apply kernel (`smooth_apply_src`) now computes an **area-weighted vertex normal inline** from the same 1-ring it already walks (no new buffers, no extra passes, no readback) and **projects the Laplacian move onto the normal**, discarding the tangential slide. This is mean-curvature flow: it flattens curvature without the drift.
- **Region-blend so normal-projection doesn't re-pinch the mirror seam.** Pure normal-only smoothing reintroduced the x=0 crease — the tangential component is exactly what was relaxing the seam. So inside a band around the plane the kernel fades back to the full uniform Laplacian: `t = smoothstep(0, u_seam_band, |x|)`, `move = mix(full, normal_only, t)` — `t=0` at the seam (full Laplacian, relaxes), `t=1` beyond the band (normal-only, no drift). Band = ½ brush radius (`u_seam_band = world_radius * 0.5`, tunable). Mirror-off path is pure normal-only (`t=1`). Stays mirror-exact (twin normals are reflections; seam reflection re-imposed every iteration). Pen-up autosmooth keeps the plain uniform Laplacian (single mild pass, no brush radius to size a band from). **Validated in-app** (user): seam crease much improved over normal-only; a faint raised ridge can still build up under prolonged smoothing — candidate for a wider band or an explicit tangential seam-relax pass later.

## 2026-06-22 — SDF voxel-merge: optional Surface Nets extractor (smoother output)

- **The merge confirm dialog now has an extractor toggle (`S`): Marching Cubes (default) or Surface Nets.** Surface Nets places one dual vertex per active cell (at the average of that cell's edge crossings) and stitches the four cells around each sign-changing grid edge into a quad — smoother, more uniform, quad-dominant, far fewer slivers than MC. It's a true drop-in: it emits the same 18-float soup and reuses MC's two-pass count/cap protocol, so the tick machine's Mesh phase is unchanged and the deterministic hash-weld reshares its (bit-identical, recomputed-per-cell) vertices for free. New `NETS_SRC` shader in `sdf.cpp`; `voxel_merge_begin`/`voxel_merge_selected` gained a `surface_nets` arg; `S` toggles `input.voxel_merge_surface_nets` while the confirm dialog is up.
- **Two quality rules in the quad split (this is what made the visuals clean):** (1) **shortest diagonal** — a sheared quad (surface running ~45° to the grid) sliced on its long diagonal degenerates into sliver "lines"; splitting on the short diagonal keeps both tris well-shaped, which fixed the "clean axis-caps + messy diagonal bands" look. (2) **per-quad winding** — the flip is decided once from the quad normal vs the averaged corner field-normal and applied to both tris, so a sheared quad can't fold. Neither changes vertex positions, so the weld is unaffected.
- **MC stays the default.** Naive Surface Nets can show a few non-manifold edges (the known two-sheet-cell tradeoff), so MC remains the watertight-for-print default; SN is the smoother option for sculpting. **Validated in-app:** 3-sphere faithful merge, visibly cleaner/more-uniform than MC at the same resolution.
- **Surface Nets now works with mirror-merge (`M`) too, via a different route than MC.** MC's mirror path keeps the +x half and reflects it (its case-table diagonals aren't mirror-symmetric, so it can't just extract the whole field). SN's placement + shortest-diagonal split are purely geometric, so it extracts a symmetric mesh directly from a symmetric field — so the SN mirror path instead **symmetrises the field about x=0** (copy the kept +x half onto −x, `symmetrise_field_x`) in the Mesh phase, right at the existing flood-fill re-upload, then extracts the whole surface: vertices come out in exact mirror pairs, continuous through the plane, no seam to close. Finish skips MC's clip/reflect/H-D seam machinery for SN and does a plain symmetry-preserving relax. **Validated in-app:** mirror merge completes and is near-symmetric (good enough that the post-merge spatial mirror rebuild pairs it). Known follow-up: some slivers remain to clean up, and SN has no vertex exactly on the centerline (its nearest verts are ~½ voxel either side).

## 2026-06-21 — SDF voxel-merge is now tick-driven (spans frames, no window freeze)

- **The voxel merge no longer runs as one blocking call that freezes the window for the whole multi-second job.** It is restructured as an enqueue + per-frame advance job: `voxel_merge_begin` gathers the soup, builds the grid, allocates the SSBOs and compiles the programs; `voxel_merge_tick` advances one budgeted step per frame through a small phase machine — **Splat** (count → CPU scan → expand) → **Sign** (the dominant winding-sign pass, budgeted a few 32k-corner slices per tick) → **Mesh** (flood + marching-cubes + readback) → **Finish** (weld → relax → mirror seam → manifold gate → scene splice). The main loop keeps polling events and rendering between ticks, so the window stays responsive and the progress HUD animates (now shows a live `%`). `voxel_merge_selected` is kept as a thin synchronous wrapper (drives the job to completion in one call) for any caller that wants the old blocking behaviour.
- **Why now:** this is the structural prerequisite for the WebGPU port — on the web the two `glGetBufferSubData` readbacks become async `mapAsync` promises, so the merge *must* span frames regardless. Doing it natively first (per the strategic stance: native is the work, don't stand up Emscripten yet). The winding-sign pass was already chunked (the watchdog crash fix) so native TDR-safety was already in hand; this builds the frame-spanning job around it.
- **GL state is fully re-established each tick** (program + SSBO bindings + uniforms), because the render loop clobbers GL binding state between ticks — buffer *contents* persist in the heap-owned `VoxelMergeJob`, bindings do not. Sculpt/compute is already gated off while a merge is in progress, so nothing else dispatches mid-merge. Behaviour is otherwise identical to the old one-shot path: same passes, same degenerate filter, same H-A..H-D mirror seam handling, same overflow/`no-geometry` guards (now routed through the job's Failed phase). One micro-win: the post-flood signed field is kept on the CPU and reused by the relax, dropping a redundant field readback.
- `GlBuf`/`GlProg` moved to file scope so the header-named `VoxelMergeJob` can own them across frames. Builds clean (release, -j2, no new warnings). **Interactive merge re-confirm pending** (built + structurally validated here; needs an in-app R=128/R=256 mirror merge to confirm parity + the animated progress).
- **Sign-pass budget defaults small on purpose** (`SLICES_PER_TICK = 2`): the user prefers a responsive low-FPS window over a multi-second full freeze, so the per-frame slice budget leans toward more frames / lower per-frame cost rather than packing each tick. One number in `voxel_merge_tick` — nudge up for fewer-but-heavier frames, down for the smoothest window.

## 2026-06-21 — `imgui.ini` persists in `~/.config/chisel/` (XDG), not the launch dir

- **The ImGui layout file no longer litters whatever directory the app was launched from.** ImGui's default writes `imgui.ini` relative to the CWD, so launching from the desktop (vs. the build dir, vs. a shortcut) scattered a fresh copy each place. `main.cpp` now points `io.IniFilename` at `$XDG_CONFIG_HOME/chisel/imgui.ini` (falling back to `$HOME/.config/chisel/imgui.ini`), created lazily on launch — one stable location regardless of launch dir, and writable under a read-only AppImage mount (where a binary-relative path would fail). Falls back to ImGui's CWD default only if neither `XDG_CONFIG_HOME` nor `HOME` is set. Builds clean (release, -j2). _Runtime confirmation (file lands in `~/.config/chisel/`, none in CWD) pending a launch._

## 2026-06-21 — SDF voxel-merge: `sample_field` off-band sentinel guard (relax robustness)

- **`sample_field` (`sdf.cpp`) no longer lets the `±BAND_FAR` (1e18) off-band sentinel leak into the trilinear blend.** The field's off-band corners are marked with the ±1e18 sentinel by `flood_fill_sign`; MC is unaffected (it only interpolates band-to-band edges), but `relax_to_field` calls `sample_field` at arbitrary points — gradient central-differences and the `pn - n·sample_field(pn)` reprojection — where a single sentinel corner in the 8-corner stencil swamps the blend with a ~1e18 value and flings the relaxed vertex off toward infinity. The function now gathers the 8 corners, replaces each sentinel with a finite **sign-preserving** stand-in (the largest genuine \|distance\| in the same stencil, or a 1-voxel floor if the whole cell is off-band), then blends. **Bit-identical to the old code whenever no sentinel is present** — i.e. on every path the working R=128/R=256 merges actually hit today — so it's a pure robustness guard, not a behavior change. Step 1 of the SDF + WebGPU-portability plan. **Validated:** R=128 and R=256 mirror merges both complete with `raw MC weld boundary_edges=0 nonmanifold=0` (no regression — in-band path is bit-identical).

## 2026-06-21 — SDF voxel-merge: R=256 is now watertight (the merge completes) ✅

- **R=256 voxel-merge now produces a watertight raw MC weld (`boundary_edges=0 nonmanifold=0`) and the mirror merge completes** — previously it ran (post crash-fix) but the H-D seam gate refused it because the raw MC surface had 40 holes + 122 non-manifold edges. Root causes were two resolution-relative tolerances that shrank below what thin features need at the finer grid; both are now fixed at the source.
- **MC iso-edge canonicalization (`MC_SRC`, the real fix for the holes).** A shared edge is reached by its two adjacent cells with *opposite* endpoint order; `fa/(fa-fb)` vs `fb/(fb-fa)` are equal in exact arithmetic but not bit-identical in float, and the large integer corner coords (up to R) amplified the drift to **~1e-5 voxel** — enough to split one shared vertex into two and leave a crack. Now the edge is canonicalized by global corner coords before interpolation, so both cells emit a **bit-identical** vertex. This is what un-welding revealed: tightening the weld alone took non-manifold to 0 but exploded boundary edges to 1642 (the split shares), proving the verts were never actually coincident.
- **`hash_weld` snap `voxel*1e-3 → 1e-5`.** Safe now that shares are bit-identical: it welds the real shares at an essentially exact key while no longer false-fusing a distinct nearby sheet onto a welded pair (which was the source of the 122 non-manifold edges).
- **Sign band scaled to constant ABSOLUTE thickness.** `BAND_DILATE` (2 voxels) is the value that works at R=128; the winding-sign band is the closed separating shell the CPU flood-fill relies on, and at a fixed voxel count it thins in world units as R grows until the inside/outside sign leaks through a thin feature. Band is now `round(BAND_DILATE·(R−2·PAD)/(128−2·PAD))`, floored at `BAND_DILATE` (R=128→2, R=256→4). Thicker is only slower (the sign pass is chunked, so any duration is watchdog-safe), never wrong.
- **Validated:** R=256 raw weld `0/0`, merge completes (204,832-vert weld → 204,808-vert mirror result). R=128 unchanged (`0/0`, `band=2`, merges clean). Diagnostics extended: `band=N` added to the `[sdf][dbg] tris=…` line.

## 2026-06-21 — SDF voxel-merge: fix the GPU-watchdog crash (chunked winding-sign pass) ✅

- **The voxel merge no longer crashes the GPU.** Root cause: the winding-sign pass (`SIGN_SRC`, one thread per band corner, each summing the solid angle over all ~20k triangles — `O(band_corners × tris)`) ran as a *single* compute dispatch that took **~10 s at R=128**. That exceeds the amdgpu gfx-ring `lockup_timeout` (~10 s) → `ring gfx timeout, but soft recovered` → context lost → `Aborted (core dumped)`. Machine was idle/cold (43 °C) throughout, so never thermal — the work was simply one ring submission too long.
- **Fix: chunk the sign pass into corner slices** (`SIGN_SLICE = 32768` corners), each its own ring submission via `glFlush`, driven by a new `u_cornerOffset` uniform + a host loop. No single GPU job now approaches the watchdog. Total work / wall time is unchanged — only the submission granularity. **Validated:** R=128 merges clean (sign ~3.1 s, full 47k-vert mirror result) and **R=256 no longer crashes** (sign ~1.3 s). Note the apparent speedup is real: the old "10.3 s" figure was mostly the watchdog stall itself; true sign compute is ~3 s.
- **Diagnosis instrumentation — all `CHISEL_DEBUG`-gated, OFF in release:** wired `option(CHISEL_DEBUG)` into CMake (the `chisel_debug.h` apparatus incl. `CHISEL_ASSERT` had been dead code — never actually `-D`-defined); added a synchronous KHR_debug GL callback (`chisel_init_gl_debug()` in `main.cpp`, no-op without the flag); and per-stage `gl_check` that `glFinish()`es + prints `[sdf][dbg] stage OK: <stage> (N ms)`. This is what pinned the 10 s sign pass and exposed the trap that a **soft-recovered `glFinish` falsely reports the *next* dispatch as the culprit** (the earlier misattribution of the hang to mc-count).
- **`MC_SRC` count pass slimmed (kept):** the count-only path tallies triangles locally and does one `atomicAdd(cnt[0], ntri)` per active cell, instead of interpolating throwaway edge positions/normals (the `grad()` field reads) and hitting the global counter once per triangle. Correct optimisation; not the crash (count was never the long pole — measured 0.5 ms).
- **Removed the `g_R1` mutable global** in `MC_SRC` (now a local `R1 = u_R+1` passed to `fld`/`grad`) — clears a `[GL HIGH] g_R1 used uninitialized` warning. Geometry-identical; investigated as a hang lead and ruled out (the fix changed nothing, confirming the sign pass was the real culprit).
- **(Also landing) load-balanced distance splat:** the unsigned-distance band splat reworked count→scan→expand (per-tri voxel box in `box[]`, exclusive-scan offsets, one thread per work item, so a heavy triangle can't serialize the dab) — new bindings `BIND_SDF_SPLAT_BOX` (36) / `BIND_SDF_SPLAT_OFFSET` (37). In the tree from before this session; validated here by the working R=128 merge.
- **Known follow-up (separate, pre-existing):** at R=256 the merge now *runs* but the mirror-seam hardening refuses — `seam validate: WARNING N boundary vert(s) off the plane → merge refused`. That's the H-D gate working as designed; the underlying hole/tolerance issue (`band = voxel*1e-3` in `validate_seam_loop`) was previously **masked by the crash** (R=256 never reached seam validation before). Tracked for the mirror-hardening thread. **R=128 is unaffected.**

## 2026-06-18 — GPU-resident undo: THE FLIP validated end-to-end ✅ (blood-moon 3b-iv 2c-iii)

- **The 2c-iii flip (`00dce01`) passed the debug smoke test** (`build-dbg`, `CHISEL_DEBUG_MULTIRES=ON`). Sculpted L6/L7/L8, undo/redo within the ring, and walked the full undo stack back to a perfect base sphere. Every `multires_apply` reported `max|err| = 0.000e+00` — the undo round-trip is bit-exact — across the in-place **ring** path *and* the CPU **stage** path, and across the cross-level boundaries (L6→L7, L7→L8 with projection).
- **The CPU-stage apply path (Case 2) is now exercised:** at L8 a single stroke (~326k verts) overflows the small debug ring, so finalize falls back to the stage apply — which came back `err = 0.000e+00`. (In release the 256 MB ring holds an ~8 MB L8 stroke, so this overflow→stage is a debug-ring artifact, not the release path.)
- **Only float-noise on the diff capture at L8:** `multires_diff` reports `max|err| = 2.384e-07` (= 2⁻²², 1 ULP of float32 at the model's coordinate scale) — a CPU-vs-GPU recompute order difference, non-accumulating (identical value across strokes) and absent from every apply. Benign.
- **Debug oracle stays in the tree, compile-gated `OFF` in release** (`build/`), so the per-vertex `glGetBufferSubData` truth-check costs the shipping binary nothing — kept as the regression harness for future work on this path.
- Net: the GPU-resident undo arc (blood-moon 3b) is **validated and at the push checkpoint**. Corner not separately triggered this run: the ring `ring_evict_overlap` overwrite at a wrapped offset (the dedicated eviction-overlap spill) — covered by code review + the L8 non-ring stage validation; force with `--ring-mb=1` if a belt-and-suspenders check is ever wanted.

## 2026-06-17 — GPU-resident undo: THE FLIP — drop the pen-up readback (blood-moon 3b-iv 2c-iii) ✅ validated 2026-06-18

- **The pen-up CPU position readback is gone on the fast path.** When the diff shader captured a stroke's `(old,new)` into the GPU undo ring, `brush.cpp` finalize now just `mark_cpu_dirty(snap_list)` and leaves `mesh.pos` / `disp` / `base` stale — the working VBO and `disp_ssbo`/`base_ssbo` hold the truth, materialized lazily through `Scene::materialize_active_cpu()` only when a real CPU consumer (save / level-switch / remesh / merge / mirror / cross-level-undo / object-move) needs it. The authoritative readback is kept verbatim for the graceful-degrade case (`!ring_captured` → `!compute->supported` or a never-flipped session); `upload_disp_partial` is skipped in the flipped path so it can't clobber the GPU SSBO with stale CPU storage.
- **`commit_undo` no longer reads stale CPU storage in ring mode** — it records the unfiltered `snap_list` and sizes `old_*/new_*` to `ring_vcount` as zero placeholders (so `entry_bytes` still counts them); the real values are spilled in from the ring on eviction/park/cross-level-apply.
- **`UndoStack::apply` is now a 3-case split.** Case 1 (in-place + still ring-resident) runs *purely on the GPU* — the apply shader writes the VBO + SSBO from the ring's `(old,new)`, `compute_normals`, `mark_cpu_dirty`, and **skips** the CPU storage write / `upload_disp_partial` / `mesh.pos` recompute / `sync_partial_entity` (all of which would read/write the placeholder arrays). Case 2 (in-place, stage) and Case 3 (cross-level) prepend `materialize_active_cpu()`; Case 3 also spills a still-resident entry out of the ring first so the storage write + cascade read real values. `apply()` went non-const for the spill.
- **`ring_evict_overlap` + `ring_park_all` now do a real write-back** (was a debug-only spill *read* in 2a): new `spill_entry_from_ring()` reads the about-to-be-overwritten / outgoing `(old,new)` out of the ring into the entry's CPU arrays — the one amortized readback, only on eviction / entity-switch.
- **Fixed a CPU `mesh.pos` reader the 2b choke pass missed:** the `MOVE_OBJECT` drag (`main.cpp`) reads + writes the active entity's full `mesh.pos`, so it now materializes first (would otherwise corrupt on a post-flip stale active entity).
- **Degrade-path baseline invariant (documented inline):** the only *reachable* `!ring_captured` case is `!compute->supported`, and staleness only ever originates from the flip (which requires compute) — so a degrade stroke always has a fresh `mesh.pos` baseline. A single stroke can't exceed the 256 MB ring on any real mesh, so `reserve`'s overflow branch is unreachable in practice.
- **Debug oracle reworked:** the truth-check build materializes every stroke right after the flip (`finalize`) and forces a materialize after each Case-1 apply, so the existing `multires_diff` / `capture` err-compares stay meaningful and a new `[mgpu][debug] apply-ring materialize … max|err|` line validates the stale→materialize indexing. Release stays lazy. **Builds clean release + debug (-j2).** **⚠️ NOT yet interactively validated** — needs the debug smoke test (sculpt L6/L7, undo/redo within ring, force eviction + undo past the wrap, entity-switch + undo on each, save+reload, remesh; err lines must stay at the float-noise ceiling and the mesh stay correct throughout). Known low-risk leftover: the per-dab mirror gate (`snap_and_mirror_dirty` sign-of-x) still reads `mesh.pos` (a vert rarely crosses the mirror plane mid-stroke).

## 2026-06-17 — Brush anchor reads GPU depth, not CPU mesh.pos (blood-moon 3b-iv 2c-iii prerequisite, behavior-neutral)

- **`BrushStroke::set_anchor` now reconstructs the anchor world position from the pick FBO's linear depth, instead of barycentric-interpolating CPU `mesh.pos`.** It already read triangle-id and the world normal from the FBO per dab; only the *position* came from `mesh.pos`. The position is now unprojected from the fresh GPU depth at the cursor pixel (cursor NDC + linear depth → world). **The camera is ORTHOGRAPHIC** (`Camera::get_projection_matrix` / `world_to_screen` scale the screen by the fixed orbit `distance`, not per-pixel depth), so the reconstruction uses `distance` for the in-plane offset and the linear depth (`fwd · (world − cam_pos)`) only to place the point along the view axis — matching `world_to_screen` exactly, so it recovers the precise surface point. (Insert-mode's on-model unproject has a latent perspective-assumption bug here — uses `hit_depth` for the lateral scale — but it only nudges a sphere spawn, so left alone.) **Why this had to land before the 2c-iii flip:** once the pen-up readback is deferred, `mesh.pos` goes stale during continuous sculpting (it's only re-materialized at save/level-switch/remesh/mirror/cross-level-undo), and the staleness *accumulates* stroke-over-stroke in one area — so an anchor sourced from `mesh.pos` would drift (visible on MOVE/CREASE/PINCH, whose anchor is the drag origin / pinch center). The depth buffer is re-rendered from the live VBO every pen-down, so it always tracks the GPU surface. **Behavior-neutral today** (depth and `mesh.pos` describe the same surface point while `mesh.pos` is still fresh); same per-dab 1×1 read count (dropped the bary read, added a depth read). Builds clean release + debug. **✅ Interactively validated 17 Jun** — sculpted all brushes (MOVE/CREASE/PINCH incl.), anchoring + displacement feel identical to before. (First cut had an off-center/no-displace bug from a perspective-assumption lateral scale; fixed to the orthographic `distance` scale above.) NOTE: a second, smaller `mesh.pos` read remains in the per-dab mirror gate (`snap_and_mirror_dirty`, sign-of-x side test) — low-risk (a vert rarely crosses the mirror plane mid-stroke), folded into the 2c-iii flip consideration.

## 2026-06-17 — GPU-resident undo: surface materialize + entity-switch park (blood-moon 3b-iv 2c-i/2c-ii, behavior-neutral foundation)

- **2c-i — `materialize_cpu` now also pulls the working VBO back into `mesh.pos`.** Extended `MultiresGPU::materialize_cpu(stack, mesh, vbo_pos)` to de-interleave the working position VBO into CPU `mesh.pos` for the dirty verts (banded, same coalesced runs as the disp/base SSBO reads) — the surface arm the surface readers (remesh, sdf, mirror, bounding sphere) need once the pen-up readback stops copying it down. `Scene::materialize_active_cpu()` passes the active entity's mesh + `renderer_.vbo_pos`. Still gated on `cpu_dirty` (never set yet), so inert/behavior-neutral.
- **2c-ii — entity-switch park + ring-reset-on-clear.** New `UndoStack::ring_park_all(c)`: on active-entity switch it marks every resident STROKE entry non-resident (→ CPU stage on a future apply) and resets the GPU ring to head 0, so the incoming entity captures from a fresh ring (the ring caches the *active* entity only). Hooked in `Scene::bind_active_` for the outgoing entity (materialize-then-park, *before* the working VBO is overwritten by the incoming entity — the spot the old "CPU mesh is authoritative at pen-up" comment used to cover). `UndoStack::clear` gained an optional `ComputeState*` that resets the ring too — passed at the three active-entity callers (remesh-select clear, new-project clear, merge `keep->undo`), nullptr-guarded so a non-active clear never wipes the live ring. Pre-flip the CPU arrays are still authoritative, so parking (→ stage, which holds the same values) is behavior-neutral. Builds clean (debug). Next: **2c-iii**, the flip (drop the pen-up readback) — see handoff.

## 2026-06-17 — Deferred-CPU-writeback choke point wired at every consumer (blood-moon 3b-iv part 2b, behavior-neutral)

- **New `Scene::materialize_active_cpu()` — the single choke point that pulls the active entity's GPU-resident truth back into its CPU arrays before any CPU consumer reads them.** It calls `MultiresGPU::materialize_cpu()` (the 3a banded readback that syncs the mirrored level's `disp`/`base` from SSBO into `stack`). Wired ahead of all six CPU readers of the active entity's disp/base/pos: **save** (`do_save_project`, copies mesh+multires to disk), **multires level switch** (`project_down_to_level` / `cascade_to_level` read disp/base), **remesh** (reads the live surface), **voxel-merge** (reads the live surface), and **mirror rebuild** (`refresh_mirror_map` → `build_mirror_x_map` reads `mesh.pos`, called internally). **Fully behavior-neutral** — `materialize_cpu()` early-returns while `cpu_dirty` is false, and nothing sets it yet (the pen-up readback in `brush.cpp` still keeps the CPU copy fresh), so every call is a no-op today. The point is to place the call sites now so 2c can (a) drop the pen-up position readback and (b) start `mark_cpu_dirty()`-ing, with the consumers already pulling fresh data and **no consumer touched again**. The choke lives on `Scene` (which holds `renderer_`/`compute_`), so 2c extends the *body* to also pull `renderer_.vbo_pos` → `mesh.pos` for the surface readers — the call sites stay put. Builds clean (debug + release).

## 2026-06-17 — GPU undo ring goes circular + eviction (blood-moon 3b-iv part 2a, validated)

- **The GPU undo ring is now a bounded circular buffer with consumer-driven eviction**, the groundwork for dropping the pen-up readback. (1) **Budget decoupled**: the ring gets its own VRAM ceiling — `UndoStack::ring_max_bytes`, **256 MB default / 64 MB `--toaster`** — separate from the CPU history budget (`max_bytes`, still 1 GB / 256 MB). The ring is just a *hot cache for the active entity's recent strokes*; deep history stays in CPU RAM. Startup print now reads `history budget: N MB CPU / M MB GPU ring`. (2) **`undo_ring_reserve` wraps**: it still grows copy-preserving (doubling) toward the cap, but once the buffer reaches the cap the bump cursor wraps to 0 instead of returning `SIZE_MAX`. Spans never straddle the end (a reserve that won't fit before the end wraps first, leaving a little dead padding). `undo_ring_append` is now reserve+upload (dedup). (3) **`UndoStack::ring_evict_overlap`**: called from `brush.cpp` finalize right after a span is reserved and before the diff fills it — it invalidates (`ring_offset = SIZE_MAX`) any older STROKE entry whose ring bytes that write overwrites, so the entry falls back to the CPU stage on a future apply. Under `-DCHISEL_DEBUG_MULTIRES` it first spill-reads the about-to-be-clobbered `(old,new)` and compares against the CPU arrays (`[undo-ring][debug] evict old|err|=… new|err|=…`), validating the read path P2c will turn into a write-back. **Still fully behavior-neutral** — the CPU arrays remain authoritative (apply re-syncs CPU positions over the GPU result), so a stale ring read can't corrupt the mesh yet. **Consequence:** entity-switch ring handling + wiring `undo_ring_reset` into `UndoStack::clear` are NOT correctness-critical until P2c drops the readback, so they're deliberately deferred (no per-entity-stack vs global-ring decision forced here). **Validated interactively** (Vega 8 debug build): sculpted L6/L7 to wrap a tiny ring, observed `[undo-ring][debug] evict old|err|=0 new|err|≤5.96e-8` (a single big-stroke reserve evicted four older entries at once), then undid all the way back to the base sphere — recent strokes replayed via `ring` (`max|err| ≤ 2.384e-7`, the GPU float-ordering ceiling at L7), the four evicted entries replayed via `stage` (CPU fallback) at **exactly 0.000e+00**, mesh correct across the wrap boundary the whole way down. Test aids added alongside (debug-only, see below): a `--ring-mb=N` CLI override + a 1 MB ring floor (was 16 MB) so the wrap/evict path is reachable in a few strokes, and debug builds (`-DCHISEL_DEBUG_MULTIRES`) now default to a 4 MB ring so no flag is needed to exercise eviction.

## 2026-06-17 — GPU undo ring drives undo/redo apply (blood-moon 3b-iv part 1, validated)

- **`multires_apply` now reads each stroke's `(old,new)` straight from the persistent GPU undo ring instead of a CPU-built stage** — the consumer half of pure-GPU undo, the counterpart to 3b-iii's capture. `commit_undo` records the ring float-offset + vert count on the `UndoEntry` (and, when capture succeeded, skips the no-op-vert filter so `verts[k]` aligns with ring slot `k`); `undo.cpp` apply picks the ring path when the entry's span is still resident (`ring_offset != SIZE_MAX`, vcount matches), else falls back to the 2c CPU stage. The apply shader gained a ring-read mode (`BIND_UNDO_RING=35`, `u_ring_mode`/`u_ring_base`/`u_forward` — `target=new` on redo, `old` on undo); `dispatch_multires_apply` skips the stage upload in ring mode and binds disp as a harmless filler for whichever of stage/ring is idle. **CPU readback + revert loop stay authoritative — behavior-neutral, dual-bookkeeping** (Part 2 drops the pen-up readback, which needs ring wrap/FIFO-eviction + CPU spill + `materialize_cpu` wiring at every CPU consumer, plus the per-entity-stack vs global-ring question — deliberately deferred). The debug `[mgpu][debug] multires_apply` line now tags `ring`/`stage` so a validation run shows the ring path was taken. **Validated interactively** (Vega 8 debug build): a full undo→redo chain across L6 disp strokes drove every apply via `ring` with `max|err| ≤ 5.96e-8`. NOTE: ring-mode apply is no longer *exactly* 0 like the 2c stage path was — it now propagates 3b-iii's capture error (the ring's `new` is the GPU diff-shader value, ~1.49e-8 off the CPU's, which the frame projection roughly doubles). That's expected GPU-vs-CPU rounding, an order of magnitude under float epsilon (~1.2e-7), not a regression. Builds clean (debug + release).

## 2026-06-17 — GPU undo ring capture at pen-up (blood-moon 3b-iii, validated)

- **The pen-up `multires_diff` shader now writes each stroke's `(old,new)` deltas straight into the GPU undo ring** — the capture half of pure-GPU undo. For a displacement stroke `old` is the pen-down disp the shader reads before accumulating and `new` is the result; for a base stroke `old`/`new` are the pen-down snapshot / live position. They're packed float6/vert at a span reserved by the new `undo_ring_reserve()` (bumps the ring head + grows copy-preserving without uploading, hands the shader a float offset; new `BIND_UNDO_RING = 35`). `brush.cpp` finalize reserves the span and passes it to the dispatch, skipping gracefully if the ring is full (CPU stays authoritative). **CPU readback + `commit_undo` remain authoritative — dual-bookkeeping, behavior-neutral.** Under `-DCHISEL_DEBUG_MULTIRES` a new `[undo-ring][debug] capture … old|err|=… new|err|=…` line compares the GPU-captured `(old,new)` against the CPU `snap_*` / post-stroke disp/pos. **Validated interactively** on the `-DCHISEL_DEBUG_MULTIRES` build (Vega 8): across base (L4) and displacement (L6) strokes plus a full undo chain to empty, every captured `old|err|=0.000e+00` and `new|err|` ≤ **2.98e-8** (tracking the `multires_diff max|err|` line-for-line, all under float32 noise ~1.2e-7); ring self-test `offsets_ok=1 max|err|=0.000e+00`. The ring still has no consumer or eviction (those land in 3b-iv, which flips `multires_apply` to read the ring and drops the CPU readback).

## 2026-06-17 — GPU undo ring buffer (blood-moon 3b-ii, WIP)

- **New persistent GPU-resident undo ring on `ComputeState` — the history buffer for pure-GPU undo capture.** A single grow-only SSBO bump-allocates per-vert `(old,new)` STROKE deltas (float6/vert); it resizes copy-preserving (GPU→GPU `glCopyBufferSubData` of the live region into the bigger buffer) up to a cap taken from `UndoStack::max_bytes`, so `--toaster` shrinks the GPU history too. API: `undo_ring_set_budget` / `undo_ring_reset` / `undo_ring_append` (returns the byte offset, or `SIZE_MAX` on cap overflow — no wrap/eviction yet, that lands in 3b-iv) / `undo_ring_read` / `undo_ring_selftest`. Budget + self-test wired at compute init. Distinct from the transient `multires_stage_ssbo` (per-apply scratch). **No stroke-path consumer yet — behavior-neutral.** Debug self-test validated live: `offsets_ok=1 max|err|=0.000e+00 (cap=1024MB, alloc=16MB)` (and `cap=256MB` under `--toaster`); the 2a/2b/2c chain runs clean alongside it up to L7/327k tris. Next: 3b-iii wires the pen-up diff shader to write real stroke deltas into the ring.

## 2026-06-17 — Undo budget: runtime-configurable + `--toaster` CLI flag (blood-moon 3b-i)

- **`UndoStack`'s 1 GB history budget is now a runtime value, and `--toaster` drops it to 256 MB.** `UndoStack::max_bytes` changed from a compile-time `constexpr` to a settable static (default 1 GB); the `--toaster` command-line flag (low-VRAM / thermally-limited machines) caps it at 256 MB. Startup logs `[undo] history budget: N MB`. No UI — CLI only for now. Foundation for the GPU-resident undo ring (blood-moon 3b), which will size itself from the same budget so the GPU-side history honors `--toaster` too.

## 2026-06-17 — GPU-resident undo Phase 3a: materialize_cpu primitive (groundwork, WIP)

- **`MultiresGPU` gains `mark_cpu_dirty()` / `materialize_cpu()` + `cpu_dirty`/`dirty_verts` state** — the deferred-CPU-writeback groundwork. `materialize_cpu()` is the inverse of `upload_disp_partial`: a banded `glGetBufferSubData` that pulls the GPU-resident `disp`/`base` for the dirty verts back down into CPU `stack` storage (coalesced contiguous runs, same idiom as the upload side), then clears the dirty set; `mark_cpu_dirty()` cheaply accumulates touched verts with no readback. **Inert scaffolding — no call sites yet**, so `materialize_cpu()` always early-returns on `!cpu_dirty` and the build is behavior-neutral (the 2a/2b/2c debug `max|err|` output is unchanged). Wired in the next pass. Committed `de675e5`.

## 2026-06-17 — GPU-resident undo Phase 2a/2b/2c: validated interactively (debug max|err|≈0)

- **The whole 2a→2b→2c chain ran clean on the debug build (`-DCHISEL_DEBUG_MULTIRES`) for the first time.** Sculpted base + L5/L6, cross-level switches with projection, and a full undo/redo chain (depth 1→10): every pen-up `multires_diff` came back ≤ **1.49e-8** and every undo/redo `multires_apply` **exactly 0.000e+00** — all an order of magnitude under float32 noise (~1.2e-7), across both base (`targets_base=1`) and displacement (`disp_index=0/1`) strokes. The GPU diff/apply shaders are confirmed bit-faithful to the CPU path; the chain was previously verified by inspection only (the harness had blocked every debug build/launch on 16 Jun). 
- **Release-build reality check: the pen-up path is already fast.** A release build (debug truth-check compiled out) holds smooth up to ~**1.3M tris** on a 2GB Vega 8 iGPU before a brief pen-up hitch — the earlier "7fps minifreeze" was the `-DCHISEL_DEBUG_MULTIRES` per-vertex `glGetBufferSubData` truth-check loop, not the real path. Confirms the deferred-writeback work is an architectural/principle pursuit (GPU as source of truth) rather than a fix for a real-world stall.

## 2026-06-16 — GPU-resident undo Phase 2c: undo/redo apply shader (validated, WIP)

- **New `multires_apply` compute shader (`compute_multires.cpp`) runs same-level STROKE undo/redo on the GPU.** For each touched vert it scatters the target disp into `disp_ssbo` and reprojects the storage delta `(target − source)` through the resident tangent frames into the working VBO (the GPU twin of the CPU revert loop in `undo.cpp` apply, `:166-175`); base-level reverts write the absolute target straight into `base_ssbo` and the VBO. Fed by a grow-only staging SSBO (the "delta ring") holding `(target, source)` pairs built from the existing `UndoEntry` arrays; caller follows with `compute_normals`. Wired in `undo.cpp` for the `e.level == cur` STROKE case, active entity only, via two new `Scene` accessors (`renderer()`/`compute()`). **CPU stays authoritative** (it recomputes `mesh.pos` and re-syncs the VBO right after, overwriting the GPU result), so behavior-neutral; under `-DCHISEL_DEBUG_MULTIRES` the GPU VBO is snapshotted and compared to the CPU positions (`[mgpu][debug] multires_apply … max|err|`). Also fixed a latent 2b bug: `multires_diff_program` was never zero-initialized in the `ComputeState` ctor (garbage read in the `!supported` path); added it + the 2c members to ctor/cleanup. New binding 34; `init_multires_apply()` wired in `main.cpp`. **WIP / untested interactively** — the win lands in 2d.

## 2026-06-16 — GPU-resident undo Phase 2b: pen-up multires diff shader (validated, WIP)

- **New `multires_diff` compute shader (`compute_multires.cpp`) reprojects the stroke on the GPU at pen-up.** For each touched vert it forms the world delta `live_vbo_pos − snap_pos` and either writes it straight to `base_ssbo` (base-level stroke) or projects it into the resident tangent frames and accumulates onto `disp_ssbo` (which still holds the pen-down disp) — the GPU twin of the CPU readback loop in `brush.cpp` finalize. Reads the Phase-1 (`disp`/`frames`) + Phase-2a (`snap_pos`) resident snapshots plus the live working VBO; dispatched over the stroke's `snap_list`. **CPU readback stays authoritative in 2b** (it re-syncs `disp_ssbo` via `upload_disp_partial` right after), so this is behavior-neutral; under `-DCHISEL_DEBUG_MULTIRES` the GPU result is snapshotted before that re-sync and compared to the CPU result (`[mgpu][debug] multires_diff … max|err|=…`, expect ~float noise). New SSBO bindings 30–33; `init_multires_diff()` wired in `main.cpp`. **WIP / untested interactively** — the actual win lands in 2d (drop the CPU position readback).

## 2026-06-16 — GPU-resident undo Phase 2a: pen-down position snapshot (capture infra, WIP)

- **`MultiresGPU` gains `snap_pos_ssbo` + `snapshot_positions()`** — a pen-down GPU→GPU copy of the working VBO positions, taken in `BrushStroke::begin` for geometry brushes (all but MASK/PAINT), gated on compute support. The GPU brush overwrites the VBO in place during a stroke, so the pre-stroke world position is gone by pen-up; this captures it so the Phase-2b pen-up diff shader can reproject world deltas into disp/base on the GPU (alongside the already-resident `disp_ssbo` snapshot and `frames_ssbo`). **Pure capture — no consumer yet, behavior-neutral.** Also closed a Phase-1 gap: the voxel-merge path now calls `refresh_active_gpu_residency()` so the disp/base mirror tracks the freshly merged active entity. `begin()` signature gains `MultiresGPU&`. **WIP / untested interactively** — bisectable checkpoint in the GPU-undo chain.

## 2026-06-16 — Select-mode object move: mirror twins on X (symmetry-gated) / lock-X

- **Dragging a centered (symmetric) piece sideways now mirrors its motion across x=0 — its two lobes (the mesh and its −x twin) spread/converge symmetrically — when X-symmetry is on; with symmetry off the piece locks X and stays centered.** Resolves the long-undecided "Bug 2" from `selectmove.md` / `chisel-current-state.md`: the per-lobe move math lives inside the single welded symmetric entity (`+x` verts get `+delta.x`, `−x` verts `−delta.x`, seam pinned at 0), so symmetry is exact by construction with no `mirror_x_map` walk, no map rebuild, and no resurrection of the deleted twin-entity layer. Gated on the existing `input.mirror_x` toggle (`centered = |bounding-centre.x| < 1e-3·radius`); off-centre entities still translate freely on all axes; the multires base shifts the same way. **Subject to change** — the spread-on-X feel is on trial and may not stay the default (could move behind a modifier or its own toggle); not yet undoable. `main.cpp` `MOVE_OBJECT` handler only.

## 2026-06-16 — Select-mode object move: fix inverted drag

- **Object-move now tracks the cursor 1:1.** The `MOVE_OBJECT` view-plane drag was sign-inverted on both screen axes (cursor up → mesh down, cursor right → mesh left — a "lever" feel) because the delta negated `dx` and used raw `dy` despite GLFW's y-grows-downward. Flipped to `right*(dx*scale) + up*(-dy*scale)` so the mesh follows the cursor on both axes from any camera orientation. The X-symmetry behavior for centered/mirror entities (Bug 2) is a separate, still-undecided design choice — see `chisel-current-state.md`.

## 2026-06-16 — SDF mirror-merge: seam hardening (H-D gate + H-C manifold-safe weld + H-A band weld + H-B pre-reflect seam validate)

- **H-B — validate (and lightly repair) the seam loop before reflecting.** New `validate_seam_loop` runs on the clipped +x half after relax and before `reflect_across_x`: it builds an edge→tri-count map, finds every boundary edge (used by exactly 1 tri), and for each endpoint not already flagged `seam` either snaps+flags it (still on the plane, `|x| < voxel*1e-3`) so reflection shares it and the loop closes by construction — caught earlier/cleaner than the post-reflect H-A band weld — or, if it's genuinely off-plane, logs it as a real hole in the +x half and leaves it for the H-D gate to refuse. Acceptance: every boundary edge ends with both endpoints `seam`. Completes the literal coverage of `sdf-mirror-hardening-spec.md` (H-A/H-B/H-C/H-D). Not yet exercised on a model that actually trips it — the rest of the chain is confirmed clean.
- **H-A — post-reflect seam-band weld.** Final safety net under H-C: after `reflect_across_x`, `weld_seam_band` snaps every vertex in the `|x| < voxel*1e-3` slab onto x=0 and welds the ones that coincide in (y,z) — a reflection pair shares (y,z) exactly, so any boundary vert that *should* have been on the plane but slipped the seam flag (and got a fresh ±ε twin instead) collapses into one self-symmetric seam vertex. Independent of the seam flag, so it catches whatever clip / classification / H-C leaks; symmetric by construction. Confirmed on a real model that previously SDF-merged fine without mirror but refused to mirror-merge afterwards — now clean. Implements H-A of `sdf-mirror-hardening-spec.md`.
- **H-C — `weld_near_seam` is now manifold-safe.** The near-seam sliver weld used to collapse a vert `P` onto the closest seam vert `S` purely on distance, with no topology check — which could fold `P`'s umbrella and leave an edge in 3+ triangles after `reflect_across_x` (the silent non-manifold seam that then crashed/corrupted the next remesh or voxel-merge). Each collapse now passes `collapse_is_seam_safe`: a link-condition guard (`P` and `S` must share exactly the 2 verts opposite the `P–S` edge — same rule as the remesher's `link_condition`, applied to the adjacency the pass already builds) plus a seam-degree guard (`P` may only touch `S` and `S`'s existing seam-loop neighbours, so the reflected seam loop can't branch). Unsafe collapses are skipped, not performed. Order-independent (evaluated against pre-remap adjacency). Mirror merges that previously came out non-manifold now come out clean. Implements F1 / H-C of `sdf-mirror-hardening-spec.md`.
- **H-D — gate the scene splice on the manifold report (mirror path).** A closed mirror-merged mesh must be watertight by construction, so in mirror mode any `boundary_edges`/`nonmanifold_edges` from `manifold_report` now means the seam failed to close. Instead of splicing corrupt topology into the scene to detonate on the next op, the merge refuses-and-surfaces (`mirror seam did not close (N bnd, M nonmf) — merge refused`), leaving the selection untouched. Non-mirror "faithful union" merges are unaffected. Implements H-D of the spec.

## 2026-06-10 — Banded pen-up readback (positions/mask/color/normals)

- **Pen-up GPU→CPU sync now reads coalesced runs, not one giant span.** The four deferred readbacks in `BrushStroke::finalize` (positions, mask, paint colour, normals) each issued a single contiguous `glGetBufferSubData` over `[min_v, max_v]` of `snap_list`, but `snap_list` is unsorted/sparse — mirror twins land in a far index cluster, so a symmetric stroke spanned the gulf between clusters and dragged the whole gap across the bus (worst case: the entire VBO, ~60 MB blocking, to recover a few KB of useful verts). New `coalesce_snap_runs` sorts the touched indices and splits them into contiguous runs (holes ≤ `READBACK_RUN_GAP`=256 bridged, since reading a few KB of filler beats an extra blocking round-trip); each run is read one at a time. Behaviour-identical: gap verts inside a bridged run are untouched this stroke (VBO == mesh), so re-applying their value is a no-op (base: same; disp: delta 0; mask/color/normals: same). Also bounds the `static` readback scratch to the largest single run instead of growing to the largest `max-min` ever seen and never shrinking. Pure perf, decoupled from entity routing. Fix #1 of `checked5jun-gpu-undo-groundwork.md`.

## 2026-06-10 — Paint persists in projects (.chisel) + PLY import

- **`.chisel` carries vertex paint.** Project format bumped to v3: every mesh body (working + multires base) now stores per-vertex packed-RGBA8 colour after the mask. v2 files still load via the same reader (colour cleared) — one `has_color` flag, no module fork. Fixed a load bug where a subdivided (multires-locked) entity dropped its paint because the post-load cascade rebuilds the working mesh from the stack and only `mask` was being carried across — `color` now rides along the same way.
- **PLY import.** `Mesh::import_ply` reads ASCII and binary-little-endian PLY: position (required), normal (recomputed if absent), and `red/green/blue` (or `r/g/b`, uchar 0–255 or float 0–1) into packed colour. Header parsed generically so extra properties are tolerated; polygon faces fan-triangulated; an all-white file imports as unpainted. `.ply` added to the Open dialog.

## 2026-06-09 — PLY export (carries vertex paint)

- **PLY export.** New `.ply` option in the export dialog writes ASCII PLY with per-vertex position, normal, and RGB unpacked from the packed paint colour (unpainted verts export white). It's the only export format that carries paint — OBJ/STL are unchanged (no vertex colour). Verified round-trip in Blender (Solid shading → Color: Attribute). Exports the active entity's working mesh, same as OBJ/STL. First half of the §8.2 gate; `.chisel` colour field still to come.

## 2026-06-09 — Paint persistence (subdivide / remesh / SDF) + paint-smooth

- **Paint survives subdivide & remesh.** Vertex colour is now carried through every topology change instead of being dropped. Loop subdivision keeps original verts' colour and gives each edge-midpoint the average of its two endpoints; remesh shadows its `mask` handling for colour at all four vertex-minting sites (split midpoint, mirror-split lerp, mirror duplication, `compact_mesh` remap). Packed RGBA8 blends via new `color_lerp`/`color_avg` helpers (alpha forced opaque).
- **Paint survives multires level changes.** Before each cascade the working colour is folded into the multires base (`stack.base.color`) via the original-vertex prefix Loop preserves, so a level switch re-derives colour by interpolating it back up. Model B (single base-resolution array, interpolate up): fine-level midpoint paint blurs toward base resolution on a round-trip, full-res paint holds while you stay at/above its authoring level.
- **SDF voxel-merge keeps colour.** The merge mints brand-new marching-cubes topology with no vertex correspondence, so paint is **reprojected in world space**: each output vertex copies the colour of the nearest source vertex (uniform-grid accelerated, exact-nearest ring search). Symmetric for free when the source paint is symmetric; skipped entirely (zero cost) when nothing in the selection was painted. Nearest-vertex, not nearest-point-on-triangle, so colour boundaries can be slightly blocky on coarse tessellation.
- **Paint-smooth.** The smooth gesture (`shift`+LMB / double-`shift` lock) now **blends colours** instead of smoothing geometry whenever a paint brush is active. New `color_smooth` compute kernel: same falloff / dual-anchor mirror / mask-shield as the paint brush, blends each vertex toward its 1-ring neighbour average by the Smooth brush's strength. Shares the paint dirty-readback and undo snap; geometry smooth is unchanged outside paint mode.

## 2026-06-08 — Limb (snakehook) brush + toolbar cursor fix

- **New Limb brush (`H`).** A snakehook that pulls a tube out of the surface and redistributes its triangles up the shaft as it grows — built on the Move brush's sticky-capture spine (`compute_limb.cpp`). Pen-down captures the affected set + falloff weights + mirror decomposition once; each dab does an **incremental** drag (`pos += dab-delta · w`, so the redistribution accumulates) followed by a few **tangential, normal-stripped Laplacian** relax sweeps over the captured set (verts flow up from the dense base to fill the stretching shaft, holding the silhouette). Mirror-aware via the same dual-lobe weights as Move; full undo. No dynamic topology — resolution is whatever was captured.
- **Top-heavy tip.** The relax centroid is tip-biased: neighbours toward the leading end are up-weighted, so the vertex distribution drifts up-shaft and the cap stays denser instead of going sparse/faceted as the limb elongates. Stays a bounded redistribution (target is still a convex combination of the 1-ring), and the mirror lobe biases toward the X-flipped pull so symmetric strokes redistribute symmetrically.
- **Toolbar no longer eats the brush cursor.** The button cluster was one ImGui window whose mouse-capture rect was the bounding box of an L-shaped layout (wide ops row + tall brush column), so the enclosed bottom-right — empty over the viewport — silently captured the mouse and hid the brush ring (the "dead square" over pulled geometry). Split into three independent auto-resizing island windows (ops / modes / brushes), each hugging its own buttons, so the gaps and the former dead zone pass clicks through to the canvas.

## 2026-06-08 — Inflate brush + paint UI: mode row, dual colour, Q/E swap

- **New Inflate brush (`I`).** Swells the surface outward — every vert in the dab pushes along **its own** normal (vs Draw, which pushes the whole dab along the cursor's single surface normal). Reuses the entire draw pipeline through one `u_inflate` shader branch (`dir = vn` vs `anchor_n`); symmetrize / mirror / mask / undo / normals all ride along unchanged. ctrl+drag deflates. Sits in the brush column after Draw.
  - Inflate skips Draw's view-facing cull so the swell is volumetric in all directions, not just the cap facing the camera (which read as the surface being dragged toward the cursor). It also snapshots its own per-vertex stroke normals at pen-down like Draw/Crease/Pinch, so it works on the first stroke of a freshly loaded model instead of needing a Draw stroke to prime the normal buffer.
- **Mode-button row.** A new toolbar row under the ops row: Edit / Insert / Select / Paint, matching keys 1–4 with live highlight. Paint moved out of the brush column to here; the paint-visibility `[ ]` toggle sits beside it. Brush column is now `Draw · Inflate · Crease · Pinch · Move · Smooth · Mask`.
- **Paint: colour box returned + an alternate.** Two colour swatches show in paint mode — the active colour plus a stashed alternate. **Q / E swap** active↔alt while the Paint brush is selected (Q/E still cycle brushes otherwise). RMB cursor picker and the downstream paint kernel are untouched — they still read the active colour.

## 2026-06-07 — Paint mode: UI, mask-shielding, swatch popup, visibility toggle

- **Key `4` enters paint** (alongside 1 edit / 2 insert / 3 select). Internally it's the edit interaction with the Paint brush forced on; pressing `1` while painting drops back to the Draw brush. The toolbar brush column is reordered `Draw · Crease · Pinch · Move · Smooth · Mask · Paint` (Smooth moved up, Paint at the bottom), and clicking any brush button now snaps you into edit mode.
- **Mask shields paint.** The paint compute kernel reads the sculpt mask and weights each dab by `(1 − mask)` — fully masked verts are protected from colour, partial mask attenuates, exactly like sculpt protection.
- **Colour picker on right-click.** Removed the always-on toolbar swatch; RMB on the canvas while the paint brush is active pops an ImGui colour picker at the cursor (ctrl+RMB still zooms).
- **Paint visibility toggle.** A `[ ]` button beside the Paint icon hides/shows vertex colour in the viewport (new `uPaintVisible` matcap uniform). The paint brush always forces colour visible so you never paint blind — the toggle only matters while sculpting.
- **LMB on empty space no longer recenters the view.** Clicking off the model used to snap the orbit pivot to the model; that's gone. Only `F` reframes now (onto the last-edited point if available, else model centre).

## 2026-06-07 — Paint mode: per-vertex albedo brush (vpaint core)

- **New Paint brush** lays per-vertex colour onto the model — the 0.1.4 north-star item. Reachable from the toolbar Paint button (Q/E to cycle); an ImGui colour swatch sets the brush albedo. GPU dab kernel, mirror-aware, full undo/redo, multi-entity correct.
- **How it works:** vpaint is the mask system with packed RGBA8 instead of a scalar. Storage is `mesh.color` (`vector<uint32_t>`, `r|g<<8|b<<16|a<<24`, `0xFFFFFFFF`=white=unpainted → renders byte-identical to an unpainted model). Rendered as a `GL_UNSIGNED_BYTE` normalized vertex attribute (loc 4) wired on **both** the working VAO and per-entity display VAOs; matcap frag multiplies shade by `vColor.rgb`. The compute kernel (`compute_color.cpp`, binding 28) **lerps** old→brush colour (`mix`, not mask's additive accumulate) so dabs converge to the target; erase lerps toward white. Pen-up reads the dirty colours back into `mesh.color` for a `Kind::PAINT` undo entry (per-entity, level-agnostic).
- **Known gaps (next):** paint does **not** yet survive subdivide / remesh (silently dropped), and is not written to `.chisel` save or OBJ export. Persistence is the next chunk.

## 2026-06-07 — SDF: optional mirror-symmetric voxel-merge (Y / M / N)

- **The voxel-merge confirm dialog now offers a mirror-symmetric merge.** `Y` = faithful merge (the existing, possibly-asymmetric union — correct for a pure print export); `M` = mirror-merge (symmetric about the app's mirror plane x=0, mirror-editable); `N`/`ESC` cancel; `[`/`]` still nudge resolution. Mirror is **not** the default — a join-for-print may legitimately need asymmetry.
- **Why M exists:** marching cubes bakes a *fixed* grid-space diagonal per ambiguous face, blind to x=0, so a +x feature and its −x twin tessellate the same world direction. Geometry can be symmetric while topology is not, which made `build_mirror_x_map`'s partner pairing approximate → mirror-aware smooth fought itself → seam artifacts on the mirrored side. The merged mesh was printable but not mirror-stack compatible.
- **How M works (self-contained in `sdf.cpp`, never via `perform_remesh`):** the x grid window is forced symmetric `[-X,+X]` and `origin.x` is snapped so a corner layer lands exactly on x=0 — so no cell straddles the plane and every +x tri has all verts at x≥0 (seam verts exactly 0). Then: `clip_to_plus_x` drops −x tris + planar seam sails and compacts; `relax_to_field` runs on the +x half with the seam pinned (new optional pin mask) so the seam loop can't drift off-plane; `reflect_across_x` appends X-negated copies of non-seam verts (seam verts shared) with swapped-winding tris. Symmetric by construction → exact partner map. `main.cpp` sets `mirror_topology(true)` for an M-merge so `refresh_mirror_map` builds the exact (not spatial) map. The `Y` path is unchanged.
- **Killed the seam sliver column on the mirror merge.** A corner-aligned grid puts the first +x vertex on a seam→interior edge at `x=voxel·t`; when the iso-crossing sits near the seam corner (`t→0`) that vert is ~coincident with its seam vert → a column of near-zero-width tris down x=0. Two passes on the +x half before reflecting (so symmetry stays exact): **(B) `weld_near_seam`** welds each +x vert within `0.30·voxel` of the seam onto its closest seam vert across a short edge (≤`0.50·voxel`), drops the collapsed tris, compacts — removes the slivers at the source; **(A)** the seam is no longer rigidly pinned during relax — each seam vert now averages only its two seam-neighbours, stays exactly on x=0, and reprojects onto the surface via the x-stripped (in-plane) gradient, so the seam loop evens out and the first interior row isn't pulled thin. User-confirmed clean; mirror merge called production-ready.

## 2026-06-06 — SDF: relax the merged triangulation onto the iso-surface

- **Voxel-merge output is now evened out without losing shape.** Marching cubes lands vertices on grid edges → blocky, axis-aligned tris with cell-corner slivers ("little triangles hiding inside the squares"). After weld, a tangential relaxation pass (8 iters) now reads the signed field back and, per vertex, moves toward the 1-ring centroid *in the tangent plane only* (normal stripped via the SDF gradient), then reprojects onto the field's zero level set. Tris spread to uniform spacing while the silhouette is held exactly — unlike the smooth brush, which deflates the form because it moves vertices off-surface. Pure vertex relaxation (topology/count unchanged), self-contained in `sdf.cpp` (never routed through `perform_remesh`). Second readback, but one-shot/user-paced like the soup readback — the no-readback rule is stroke-only.

## 2026-06-06 — Fix: edit-mode crash after merge/remesh on a single entity

- **`active_mesh(): Assertion 'e && "no active entity"'` abort fixed** — `refresh_for_edit_mode` called `set_active(0)` in the `alive_count() <= 1` branch, but entity ids start at 1 (`next_id_` inits to 1), so id 0 means "no active entity": that stranded `active_id_` and the next `active_mesh()` aborted. Latent for a lone original mesh (rarely re-entered via SELECT), but a **merge** (collapses the selection to one entity with a nonzero id) → remesh → switch to EDIT hit it every time. The pre-crash frame where "only the mirrored half renders" is the same `active_id_ = 0` state — the render loop has no active entity to draw from the working VAO. Now `refresh_for_edit_mode` resolves to a live entity (current active if it survived, else the first alive one) instead of zeroing.
- **Remesh now collapses a stale multi-selection** — remesh only rebuilds the active entity, so a leftover multi-selection (and its deselected tint) was stale afterward; `collapse_selection_to_active()` drops it back to the remeshed entity.

## 2026-06-06 — Polish: real version in the HUD, menu icon shows up

- **Release builds now show the actual version, not "dev"** — the version HUD read `CHISEL_VERSION`, set from `git describe --tags --always` at configure time. In the CI container that git call errored (workspace owned by another uid → dubious-ownership, plus a shallow checkout with no tags fetched) → empty → the `"dev"` fallback shipped in every release. Fix is two-sided: CMake now honors a pre-set `-DCHISEL_VERSION` (only falling back to git describe, then `"dev"`), and both workflows inject the tag on tag builds (`-DCHISEL_VERSION=$GITHUB_REF_NAME`), `fetch-depth: 0` so describe works on `main` too, and `safe.directory` for the container. Local tagless trees still read `"dev"`.
- **Menu entry now gets its icon** — `install_entry` (packaging/AppRun) copied the icon into `~/.local/share/icons/hicolor/256x256/apps/` but only ran `update-desktop-database`, which reindexes `.desktop` files and not icons, so XFCE never ingested the new icon. Now it also runs `gtk-update-icon-cache -f -t` (`-t` since the user-local hicolor tree has no `index.theme`) and `xdg-icon-resource forceupdate`, both guarded on availability.

## 2026-06-06 — CI: build the AppImage from packaging/, not an inline stub

- **The release AppImage now actually contains our AppRun, desktop file, and icon** — `linux.yml` was hand-rolling its own AppDir: a stub `AppRun` (just `LD_LIBRARY_PATH` + `exec`, so the start-menu auto-register never shipped), an inline `.desktop` missing `StartupWMClass`, and a *Python-generated placeholder* icon (a gray circle) instead of the real one. Every CI build/release silently discarded `packaging/`. Now CI copies `packaging/AppRun`, `packaging/chisel.desktop`, and `assets/chisel-icon.png` — same sources the local `build-appimage.sh` already used. (Also un-ignored `assets/chisel-icon.png`: `.gitignore`'s blanket `*.png` had kept the real icon out of the repo entirely, so it only existed on the dev machine — the reason CI fell back to a generated placeholder in the first place. Now committed via an `!assets/chisel-icon.png` exception.) Added `LD_LIBRARY_PATH=$APPDIR/usr/lib` to `packaging/AppRun` (CI bundles libs there; harmless no-op for local builds that don't) so the unified AppRun keeps bundled libs working. Verified the auto-register branch end-to-end into a sandbox HOME: correct rewritten `Exec=`, `StartupWMClass`, real icon.

## 2026-06-06 — Remesh: fix NaN-shredding bug, tighten the band, thin the seam

- **Fixed a NaN that silently destroyed meshes on remesh** — the GPU tangential-smooth shader did `normalize()` on the raw vertex normal. A momentarily-degenerate (zero-length) normal — far more common under heavy split/collapse load — makes that `0/0 = NaN`, which leaks into `out_pos.y/z` (the `x` slot is masked by the seam `sign()/max()` clamp, so it stays finite). A single NaN coordinate poisons `build_mirror_spatial`'s mean-edge sum → `tol=NaN` → 0 paired vertices → the whole mirror is unpaired and the model shreds. Now guard the normalize: a zero-length normal has no tangent plane, so leave the vertex put (`compute_remesh.cpp`). Fingerprint was `[mirror] spatial rebuild: 0 paired … tol=-nan, edge=-nan` with finite, balanced +x/-x.
- **Tightened the isotropic accept band toward canonical** — split now fires above `1.4·target` (was `high·1.1 = 1.54·target`) and collapse below `0.8·target` (was `0.6·target`), narrowing the "acceptable" edge-length window from 2.57:1 to the Botsch–Kobbelt 1.667:1. Hits both residuals at once: fewer oversized tris (split reaches them) and fewer ultra-fine tris (collapse clears them). Stable — `high < 2·low` holds, so no split↔collapse oscillation. Mask path, seam-border collapse guard, and pinned/seam handling unchanged.
- **Let the mirror seam decimate to target spacing** — seam verts are pinned for the whole split/collapse/smooth loop, so the center line stayed frozen at *input* density while the interior re-spaced to target, leaving a visibly finer band along x=0. The collapse boundary-edge guard treated every seam edge as a protected border (a seam pin + interior vert looked identical to a mask border), so seam edges never collapsed. Now the guard counts only **off-seam** pins (`|x| ≥ seam_tol`) as border pins, so a pure seam edge `[seam, seam, interior]` is free to collapse pinned-pinned (survivor snapped exactly to x=0), while a true mask/selection border `[off-seam-pin, interior, interior]` is still blocked. Seam thins to match the interior; center line stays watertight and symmetric.

## 2026-06-05 — AppImage: auto-register in the start menu

- **The AppImage now adds itself to the application menu on a normal launch** — previously `packaging/AppRun` only installed the `.desktop` + icon when run with an explicit `--install` flag; a double-click / plain run fell straight through to `exec`, so the app never appeared in the start menu. Factored the install into an `install_entry()` helper and call it on every normal launch (guarded on `$APPIMAGE` so running the raw AppDir in dev doesn't write a stale `Exec=` into the AppDir). Idempotent and self-healing: `Exec=` is rewritten to the current `.AppImage` path each run, so moving the file fixes the launcher automatically. Runs `update-desktop-database` when present to nudge DEs that don't watch the dir. `--install`/`--uninstall` still work explicitly.
- **Window now groups under the launcher icon** — added `StartupWMClass=Chisel` to `chisel.desktop` and set the matching X11 WM_CLASS in code (`glfwWindowHintString(GLFW_X11_CLASS_NAME/INSTANCE_NAME, "Chisel")` before window creation). Without this the running window shows as a separate generic icon in the taskbar instead of grouping with the menu entry.

## 2026-06-05 — App/window icon

- **The chisel icon now shows on the running window, not just the launcher** — added `glfwSetWindowIcon` at startup (`src/window_icon.cpp`, called from `main` right after window creation). The PNG is baked into the binary as a byte array (`include/icon_data.h`, generated via `xxd -i` from `assets/chisel-icon.png`) and decoded once from memory with stb_image (`stbi_load_from_memory`, forced RGBA) — no runtime file lookup, so the AppImage/exe stays self-contained. stb_image is vendored single-header at `external/stb/stb_image.h` (matches the existing `#include "stb/stb_image.h"` convention) and its ~280KB implementation is isolated to `window_icon.cpp` (`STB_IMAGE_IMPLEMENTATION`) so it never bloats the hot files. Missing/garbage icon decode is non-fatal (window just gets the default).
- **Fixed the AppImage icon source path** — `packaging/build-appimage.sh` sourced the icon from `$PROJECT_DIR/../chisel-ico.png`, a file that lived *outside* the repo (working root only), so a clean CI checkout would have had no icon. The icon is now committed in-repo at `assets/chisel-icon.png` and the script points there. (Window icon = embedded bytes; launcher/desktop icon = this file — two consumers, one source PNG.)

## 2026-06-05 — Remesh: don't destroy unselected meshes

- **Remesh now edits only the active entity, leaving every other mesh intact** — like the save pipeline, the remesh trigger predated multimesh and ended with `scene.reset_to_single_mesh(0)`, which tore down every non-active entity (a bust's separate eyes vanished on remesh). But `perform_remesh(*mesh, *multires)` already rebuilds the **active** entity's mesh + multires base entirely in place (adjacency, normals, mirror map, fresh level-0 stack). The scene collapse was pure collateral. Dropped the `reset_to_single_mesh` call; the one bit it still did that we need — resetting the active entity's `subdiv_level` to 0 — is now an explicit `scene.active_entity().subdiv_level = 0`. `refresh_mirror_map()` + `sync()` both scope to the active entity (inactive display VAOs only re-upload when dirty), so unselected meshes keep their geometry, multires, and undo history untouched. Active entity's undo is still cleared (its topology changed).

## 2026-06-05 — Session save: persist the whole multimesh scene

- **`.chisel` now saves every entity, not just the active mesh** — the save pipeline predated the multimesh refactor and serialized only `*mesh`/`*multires` (the active entity), collapsing a multi-mesh scene (e.g. a bust + separate eyes) to one mesh on save *and* on load (`reset_to_single_mesh`). New format **VERSION 2**: global `CAMR`/`OPTS` + a `SCEN` chunk (`active_id`, `next_id`, `mirror_use_topology`, `selected_ids`) + one `ENTY` chunk per committed entity, each carrying `{id, subdiv_level, mesh body, multires body}`. Mesh/multires byte layout is unchanged — the old chunk writers were just factored into header-less `write_mesh_body`/`write_multires_body` reused per entity. Save iterates `scene.entities()`, skipping `preview` (uncommitted INSERT) entities.
- **Load rebuilds the scene via `Scene::load_entities`** — tears down all current entities + their display VAOs, recreates each record with its saved id, cascades any locked multires stack up to `current_level` (preserving the saved mask, matching the legacy single-mesh load), rebuilds adjacency/normals/mirror per entity, then restores active + selection (sanitized against loaded ids) and bumps `next_id` past every loaded id so later inserts can't collide. Per-entity undo histories start empty (undo is intentionally not serialized). Caller does `refresh_mirror_map` + `sync()` after, exactly like `reset_to_single_mesh`. Result: a saved bust-with-eyes reloads with all meshes, multires, camera, and the *same* active/selected mesh it had at save time.
- **v1 files still load, in a removable module** — `project_file_v1.{h,cpp}` is fully self-contained (own chunk parser, no shared helpers) and rehydrates a pre-v2 single-mesh file into a one-entity `ProjectData` (id 1, selection `{1}`, `next_id` 2, mirror-topology = the stack's locked state — the old behaviour). `load_project` dispatches on version: `1` → `load_project_v1`, else v2. Dropping legacy support later is a 3-line checklist (delete the two files, the dispatch branch, the CMake entry), documented in the header. New struct `EntityRecord` (`entity_record.h`) is the GPU-free `{id, subdiv_level, mesh, multires}` shared by the file layer and the Scene rebuild so neither pulls in OpenGL.

## 2026-06-02 — Remesh: pre-mirror seam consolidation (kill clip slivers)

- **Tiny triangles at the x mirror plane** — replaced the post-mirror `cleanup_seam_slivers` with `consolidate_seam`, run on the +x-only half (after the −x drop + compact, *before* reflection) inside `mirror_positive_half`. Root cause: plane-clipping an arbitrary triangulation against x=0 mints a near-zero seam edge wherever a pre-existing vertex sits just off the plane (the cut point on its neighbor edge lands ≈ on top of it) — those are the slivers hugging the centerline. New pass snaps any +x vert with `seam_tol ≤ |x| ≤ 0.45·edge` that has a true seam neighbour joined by a short edge (`< 0.6·edge`) onto x=0; the **edge-length gate is the discriminator** — clip slivers carry a near-zero seam edge, while a legit seam-adjacent apex on a surface crossing the plane ~perpendicularly sits ~0.87·edge out with ~0.87·edge seam edges and is excluded. Then welds coincident seam verts (`(y,z)² < (0.0625·edge)²`), drops degenerate + newly-all-seam sail tris, compacts; fully-masked tris preserved. Operating on the +x half *before* reflection makes the seam a clean single edge-loop, so the mirror is symmetric by construction — no `mirror_x_map` twin-chasing — and it reaches the full `[0.1, 0.5]·edge` band the old 0.1·edge cleanup couldn't. `mirror_positive_half` gained a `target_edge` parameter. Console line: `[seam-consolidate] snapped N, welded M, culled K`. GUI-verified: seam slivers down noticeably (a few survive — the upstream brush-side seam clamp is the remaining structural fix).

## 2026-06-02 — Pen pressure: fix frozen pressure during stroke

- **Pressure now tracks for the whole stroke** — the tip-down pointer grab made Xorg deliver `XI_RawMotion` only to the grabbing client (GLFW's window), starving our separate XInput2 connection: pressure froze at the pen-down value for the rest of the stroke. Fix: `Tablet::poll(bool stroke_active)` — while a stroke is live it reads the live `Abs Pressure` valuator directly via `XIQueryDevice` (grab-independent server state) instead of trusting the raw stream. Raw events still drive hover and record the active tool (`last_sourceid`), so a stylus+eraser pair queries only the tool in use; the active query is gated to strokes, so there's no idle X round-trip. GUI-verified with a Wacom One by Wacom M.

## 2026-06-01 — Pen pressure sensitivity (X11)

- **Graphics-tablet pressure** — new `src/tablet.cpp` / `include/tablet.h`: reads the stylus `Abs Pressure` valuator straight off **XInput2** (the same layer other drawing apps and Blender use; GLFW has no tablet support). Own X display connection, raw motion selected on root (`XIAllMasterDevices`) + hierarchy events (`XIAllDevices`, separate mask — mixing the two is a `BadValue`), pressure decoded from `raw_values` and normalized by the device's reported range. `XIHierarchyChanged` triggers a device rescan, so plugging the tablet in after launch works. Stylus + eraser both tracked as pressure sources.
- **Plug-and-play, zero build dep** — `libXi` is `dlopen`'d at runtime (`libXi.so.6`, present on every X11 desktop) and the XInput2 headers are vendored under `external/xinput2/`, so **`libxi-dev` is not required to build** (only the ubiquitous libX11 dev headers; verified compiling with `libxi-dev` absent). No tablet / no lib / non-Linux → graceful no-op (`pressure()==1.0`), mouse behaviour unchanged.
- **Brush response** — pressure drives brush **strength and size** via independent floors (`PRESSURE_STR_FLOOR 0.05`, `PRESSURE_SIZE_FLOOR 0.40`, `PRESSURE_GAMMA` in `main.cpp`): a light touch fades strength to near-nothing while keeping a usable footprint; hard press digs in. xf86-input-wacom's pressure curve is applied driver-side, so the user's xsetwacom tuning carries over. Wired through `DabContext::eff_brush_size` (per-dab) + an `eff_strength` multiplier — applies to all brushes. **K** toggles pressure on/off (default on); on-screen notification on tablet detect/connect. GUI-verified with a Wacom One by Wacom M.

## 2026-06-01 — SDF voxel-merge (post-v0.1.0)

- **Voxel-merge ("join for print")** — new `src/sdf.cpp` / `include/sdf.h` / `include/mc_tables.h`: join a selection of mesh entities into one watertight manifold via the GPU-native robust voxel-remesh recipe (pooled triangle soup → unsigned distance band → generalized-winding-number sign → marching cubes), no BVH, no CPU math path. Three compute dispatches over flat SSBOs (bindings 21–27 in `compute.h`): (1) per-triangle distance splat, `atomicMin` on float bits + Ericson closest-point, degenerate-tri guard; (2) winding-number sign — evaluated **only at band corners**, with a CPU multi-source flood fill propagating the inside/outside bit into the off-band bulk (the brute-force O(corners·tris) pass is infeasible on weak GPUs, and MC only interpolates band-to-band edges, so off-band corners just need a consistent sign — spec gotcha 3); (3) marching cubes (count pass → exact alloc → write pass, `atomicAdd` slots, winding oriented to the field gradient). Single readback → hash-weld to an indexed `Mesh` → `Scene::merge_selected_into` (consumes the selection, preserves unselected entities, drops the inputs' multires). MC triangle table validated offline (256/256 cases edge-consistent).
- **UI** — "Merge" button in the ops island + **J** shortcut → Y/N confirm dialog with **[ / ]** resolution nudge (64–256, default 128) → progress overlay → `watertight: N comp, B bnd, M nonmf` report in the result notification.
- **Binary STL export** — `Mesh::export_stl` (per-tri facet normal + 3 verts, 80-byte header, uint32 count; `scale` arg for real-world/mm sizing); export dialog filter is now `.obj,.stl` with extension dispatch.
- Verified at the GUI on a fresh icosphere (watertight, 1 component, 0 boundary edges). **Known limitations (deferred):** sculpted/edited meshes don't yet merge cleanly, and MC output topology is irregular — both to be addressed next. Keep-largest-component toggle and the mm-scale UI field also deferred (`export_stl` already takes the scale arg; the union-find in `remesh.cpp:1283` is the intended source for keep-largest).

## v0.1.0 — 2026-06-01

First multi-mesh release: insert / select / move / delete multiple meshes, symmetric insert, per-mesh undo + multires, and a sweep of brush and symmetry fixes. The multimesh refactor (Chunks 1–3) and the Move-brush pen-down fix (A1) below are **interactively verified** — all brushes, mirror on/off, undo/redo, multires D/Shift-D, insert single + symmetric, select/delete, object-move, and save/load checked at the GUI. Full user-facing notes on the GitHub release.

## 2026-06-01

- Move pen-down freeze fixed (shorty A1). The pen-down full-screen readback in `BrushStroke::begin` (`brush.cpp:269`, two W×H `glReadPixels` for triid+bary, ~100 MB at 1080p) was gated on `MASK || MOVE`, but those buffers are consumed only by the CPU mask fallback (`apply_mask` → `walk_brush_region`, the sole call site). MOVE gets its anchor from `set_anchor`'s per-dab 1×1 reads and GPU mask (`apply_mask_gpu`) paints on the VBO directly — neither reads `cached_triid`/`cached_bary`. Narrowed the gate to `need_fullscreen = MASK && !(compute && compute->supported && compute->mask_paint_program)`, mirroring the GPU/CPU mask selection at `main.cpp:958`. Null-`compute` and failed-mask-program builds still hit the CPU path. Move clicks no longer stall at stroke start. Verified at the GUI: Move click no longer freezes, GPU mask still paints, CPU-mask fallback still paints.
- Multimesh refactor, Chunk 3/3 — per-entity SSBOs + combined-buffer vocabulary fully gone. Deleted the last shared-buffer scaffolding now that the working set is always the single active entity at offset 0: (1) **`u_vertex_offset`** removed from all 11 compute shaders (`gi + u_vertex_offset` → `gl_GlobalInvocationID.x` directly) and from every `dispatch_*` C++ signature in `compute.h`/`compute_*.cpp`; the draw-apply self/range guard simplified to `mv == v || mv >= u_vertex_count`; `snapshot_stroke_normals` collapsed to a straight `[0, vertex_count)` copy (no entity-offset slice). (2) **`sel_table`** (SSBO binding 22, `upload_sel_table`, `sel_table_ssbo`/`capacity`) and the `if (sel_table[mid]==0u) return;` editability guards deleted from every apply shader — selection is now purely the viewport `uObjMask` tint, no compute gate. `Scene::upload_selection` deleted. (3) **`mesh_id`** (SSBO binding 21, `upload_mesh_ids`, `mesh_id_ssbo`, `Mesh::vert_mesh_id`, renderer `vbo_mesh_id`, `EntityGpu::vbo_mesh_id`) deleted — the matcap shader dropped its per-vertex `aMeshId` + `uSelectedIds[16]` lookup for a single scalar `uObjMask` uniform set per draw; `draw_mesh`/`draw_display` now take `bool selected` and the main.cpp draw loop computes per-entity selected-ness from `selected_ids()`. `build_mirror_spatial`'s cross-mesh-id boundary check dropped (per-entity mesh = one id). (4) **`BrushStroke`/`DabContext`** lost `render_vertex_offset`/`render_vertex_count`/`render_tri_offset`/`cached_tri_offset`; `DabContext` keeps a single `vertex_count` (= active vc); `begin()` trimmed to the active vertex count; `walk_brush_region`/`set_anchor` tri-id gate is `tid >= tri_count()` (tris start at 0); finalize position/mask/normal readback byte-offsets are `min_v` (no `+ render_vertex_offset`). (5) **`Scene::sync(bool,uint32_t)` → `sync()`** (the inert readback/skip params are gone) and call sites updated; `extract_active` (dead) and `splice_entity` (only-ever-active, the "non-active target" path was dead since Chunk 1) deleted — `splice_active` now replaces `active_entity()->mesh` in place and re-syncs (the pre-multimesh single-mesh cascade path). Multires cascade + undo verified to write straight to the active working VBO via `bind_active_` — no splice-shift; the insert-shimmer class is gone by construction (no shared buffer, no `flatten_`).
- **CAVEAT — NOT YET INTERACTIVELY TESTED.** Builds clean (no warnings) and smoke-launches (7 s, no crash): all 11 compute shaders compile, matcap relinks, default lvl-4 icosphere mirror map + adjacency upload, initial `sync()`/`bind_active_` runs — no shader-compile / FBO-incomplete errors. The full Chunk-3 regression pass still needs a human at the GUI: all brushes (draw/crease/pinch/smooth/move/mask) on the default mesh, mirror on/off, undo/redo, multires D/Shift-D descend/ascend with projection + undo-across-level (cascade path → geometry+normals+matcap revert), remesh; insert single + symmetric mesh, select between, delete one, sculpt each at offset 0; object-move a non-active selected mesh; save/load round-trip. Also confirm the matcap tint still darkens deselected meshes correctly (now a per-draw `uObjMask`, was per-vertex id vs `selected_ids[]`).
- Multimesh refactor, Chunk 2/3 — per-entity GPU spine. Killed the concatenated `render_` buffer and `flatten_()`: the renderer's working set (`vao`/`vbo_*`/`ebo` + screen-FBO mesh) now holds ONLY the active entity at offset 0, and every other alive entity owns a lightweight static display VAO (`EntityGpu`: pos/norm/mask/mesh_id/ebo). Viewport draw is N calls — active from the working VAO (`draw_mesh`), inactive from their display VAOs (`draw_display`) — composed by depth test. Selection swaps the working set via `Scene::bind_active_`: flush the outgoing active entity into its display VAO, then `upload_mesh`/`upload_screen_mesh` the incoming one and rebuild its adjacency/mirror/mesh-id compute SSBOs at offset 0 (user-paced, once per select). `sync()` = bind active + refresh any dirty inactive display; `sync_partial_entity`/`sync_mask_partial_entity` route active→working-buffer patch / inactive→display re-upload. Dropped `readback_normals_from_gpu` and `topo_dirty_`/`mark_topo_dirty` entirely — a stroke writes only the active working VBO, so there are no other entities' GPU normals to protect. Picking/select/insert now use an entity-id pass: `Scene::render_pick` draws all entities into the FBO writing `uEntityId` (R32UI, attachment 2) + linear depth (attachment 0); select reads the id directly (`read_id_region`, nearest non-zero in an 11×11 window) → `select(id)`, replacing the tri-id→`vert_mesh_id` lookup and `select_by_vertex`; insert reads id (hit test) + depth and unprojects pixel+depth → spawn point, replacing the tri-id/barycentric interpolation. Brush dispatches unchanged: pen-down feeds `render_vertex_offset=0`, `render_vertex_count=active vc`, `render_tri_offset=0`, so the 5 compute shaders + `brush.cpp` need zero edits and the symmetrize gate compares against the active vc.
- Scoping (deviation, intentional): `sel_table`/`u_vertex_offset`/the matcap per-vertex-id tint stay functional-but-trivial here (working buffer = active entity only, `sel_table[active]=1`, dispatches at offset 0). The scalar `uSelected`/`uActive` matcap swap and the `sel_table`/`u_vertex_offset` deletion are deferred to Chunk 3 to shrink the blind-edit surface.
- **CAVEAT — NOT YET INTERACTIVELY TESTED.** Builds clean and smoke-launches (6 s, no crash, no shader/FBO-incomplete errors — pick shader compiles, MRT layout complete, initial `sync()`/`bind_active_` + N-draw frames run). The Chunk-2 behavioural checklist is still pending a human at the GUI: multi-entity draw + tint, all-brush sculpt on active with no shimmer on inactive, symmetric mesh still mirrors at offset 0, click-select swap then reselect-first (prior edits intact), insert raycast spawn point, object-move display refresh, undo/redo pos+normals. The insert raycast was switched to the `cy` (top-left) read convention used by main.cpp's normal/triid reads, not the old `fy` double-flip — verify spawn lands on the surface.

## 2026-05-31

- Multimesh refactor, Chunk 1/3 — twin pair is now ONE symmetric mesh. Reversed the twin-as-separate-entity + cross-dispatch design: "symmetrize" on insert appends the preview's X-mirror lobe (X-negated positions/normals, swapped winding) into the *same* `MeshEntity`, then rebuilds normals/adjacency and a spatial `mirror_x_map` over the combined `sphere ∪ X-mirror`. Mirror sculpting now rides the existing within-mesh symmetrize-accum path (draw/crease/pinch) and `smooth_mirror_apply` — no second entity, no cross-entity compute dispatch, one undo entry per stroke. Deleted the whole twin layer: `TwinState` + all `twin_dab_*`/`twin_finalize`/`twin_post_frame`/`twin_snap_move` (~445 lines of `brush.cpp`), `BrushStroke::pending_twin`/`has_pending_twin`, `MoveState::twin_affected_list`, `UndoEntry::twins`/`entity_id` (`apply()`/`apply_one()` collapsed into one), `Scene::add_mirror_twin`/`active_pair_id_`/`mirror_pair_id`/`DeleteResult::deleted_pair_id`, and the pen-down auto-swap / per-dab twin dispatch in `main.cpp`. `set_active(id,pair)` → `set_active(id)`; delete/select/toggle are single-entity. Move brush captures over the active entity's range and `mirror_x` reflects within it, so a symmetric mesh still mirrors in one pass. Builds clean; combined-buffer architecture unchanged (Chunk 2 splits it per-entity).
- Twin mirror undo folded into a single entry — one Ctrl-Z reverts both meshes, and the mirror mesh actually reverts now. Replaced the two-stack `pair_stroke_id` linking (each entity got its own entry, undo chased the pair's stack for a matching id) with a combined `UndoEntry`: a mirror stroke folds the twin's delta into the active stroke's entry as a child (`UndoEntry::twins`, each carrying its own `entity_id`). `apply()` reverts the active mesh via `apply_one`, then walks the children and reverts each twin in its own frame; the undo handler is back to a single `undo()`/`redo()` call. Root-cause fix bundled in: the old twin entry was stamped with the *active* stroke's `level` (0), but the twin is locked at `base_level = subdiv_level` (e.g. 4) — so `apply` saw `entry.level < current_level` and took the silent "below view, skip the mesh write" branch, leaving the mirror visually frozen while the bookkeeping reported success. The child entry now carries the twin's own `current_level`, hitting the in-place `==` branch and syncing the twin's slice. `push()` keeps an entry whose active side is empty but that still carries a twin child (near-seam strokes that only move the mirror); `entry_bytes` sums children for the eviction budget.
- Orbit no longer resets zoom: clicking off-model to start an orbit recenters the pivot on the model but leaves `camera.distance` untouched (was snapping to `mesh_radius * 2.5` on every off-model click).
- Multires level switch (D / Shift-D) is now an undoable action on the timeline. Each subd up/down pushes a `Kind::LEVEL` undo entry carrying `from_level`/`to_level` (and, for a descend, the auto-projection snapshot in `before`). `apply_level` moves `current_level` on undo/redo — `to_level` forward, `from_level` back — and for a projected descend restores the snapshot (undo) or replays `project_down_to_level` (redo); the existing `cascade_active` then rebuilds the surface at the restored level. Ctrl-Z/Ctrl-Y now retrace the literal action sequence (…draw · subd-up · draw · subd-down…) instead of a single Ctrl-Z collapsing a whole projected band. Bonus: with level changes on the stack, when a STROKE reaches the top the level move that carried the view away has already been undone, so `apply()`'s three-case `entry.level` vs `current_level` branch only ever hits the `==` path for strokes during linear undo — the silent `<`/`>` paths (undo skips a stroke / invisibly reverts one at another level) stop firing. Manual P-project (same-level bake) stays `Kind::PROJECTION`.
- Fix multires undo normals (regression from the 2026-05-30 "insert shimmer" fix). `sync()`'s unconditional `readback_normals_from_gpu()` overwrote just-recomputed, authoritative CPU normals on the splice/cascade path with stale GPU normals: undoing strokes from a higher view level reverted geometry correctly but froze matcap shading on the pre-undo surface (normals lag positions → "older strokes look still there, normals broken in the affected areas"). Readback is now opt-in — `sync(bool readback_gpu_normals=false, uint32_t skip_readback_entity=0)`, and `readback_normals_from_gpu(skip_id)` can exclude one entity. Add/remove-entity paths (`add_preview`/`remove_preview`/`delete_selected`/insert-commit) pass `true`; `splice_entity` (undo + level/projection cascade) passes `sync(alive_count()>1, e->id)` — preserves *other* entities' GPU normals while keeping its own recomputed ones. Single-mesh undo reads back nothing.
- Diagnosis (position-hash probes): the per-entity undo stack and `cascade_to_level` are correct — geometry reverts in clean LIFO (`solo_h` changes each step, `base_h` → pristine 2562). The bug was solely the normals-readback clobber, not undo bookkeeping or cascade math. Handoff: visual normals confirmation still pending; the twin paired-undo bug from the first report remains open (single-mesh undo `pair=0`, so it was unrelated).

## 2026-05-30

- Twin MASK brush: `twin_dab_mask` dispatches `mask_paint` on the twin's vertex range with negated anchor. Mask readback and undo entry committed at finalize.
- Paired undo: strokes that mirror to a twin share a `pair_stroke_id`. Ctrl+Z/Ctrl+Shift+Z on the active entity also undoes/redoes the matching entry on the pair's stack atomically.
- Twin MOVE brush: move_capture dispatches over the full render range (both entities) with mirror_x; the w.x/w.y weight decomposition naturally produces X-mirrored displacement on the twin via the existing apply shader — no new shaders or separate apply pass needed. Twin gets normals updated per-frame and its own undo entry at pen-up.
- Twin autosmooth: `twin_finalize` now dispatches `stroke_smooth_apply` on the twin's snap_list before position readback (matches active entity's autosmooth behavior).
- Pair sculpt: pen-down auto-swaps active/pair when cursor is over the pair entity, so either side of a mirror pair can be sculpted directly.
- Fix inserted mesh normals not updating during stroke: `add_preview` was missing `build_adjacency()` on the new entity's local mesh, so `expand_dirty_to_affected` (which uses entity-local adjacency) early-returned, leaving `gpu_dirty` empty and skipping `dispatch_compute_normals` every frame. Twin worked because `add_mirror_twin` already called `build_adjacency()`.
- Fix insert shimmer: `sync()` now reads back GPU normals into entity CPU meshes before `flatten_()` rebuilds `render_`, preventing compute-brush normals from being overwritten with stale CPU values on insert/delete/splice. Same root cause as the undo shimmer (CPU/GPU normal divergence) — applied at the `sync()` level so all structural-change paths are covered.
- Twin mirror stroke: sculpting on a mirror-pair entity live-mirrors onto its twin by dispatching the same compute shader with X-negated anchor on the twin's vertex range. No mirror map rewiring or cross-entity undo — twin gets its own independent undo entry. Supports DRAW, CREASE, PINCH, and SMOOTH (base level only).

## 2026-05-29

- Per-model undo, take 2: each `MeshEntity` now owns its `UndoStack` (rides with the entity across selection/insert/delete — deleting a mesh drops only its own history). Undo/redo always act on the active entity via `Scene::active_undo()`/`active_entity()`; dropped the shared stack, `entity_id` routing, and the `Result` struct. Restored the pre-multimesh `apply()` logic verbatim (frame-based cross-level reconstruction), only swapping the GPU write for Scene's entity-aware partial sync.
- Fix undo wiping the whole surface / shifting normals in multimesh: `Renderer::update_mesh_partial` uploads the contiguous index span of the dirty verts, but a spatially-local stroke maps to scattered icosphere indices spanning most of the mesh — and `render_` (the concatenated CPU mirror) is stale mid-sculpt, so undo was uploading pristine positions across that span (wipe) and divergent CPU normals over untouched verts (shimmer). Added `update_mesh_verts`/`update_mask_verts` that scatter-upload only the affected verts (coalesced into consecutive-index runs); `sync_partial_entity`/`sync_mask_partial_entity` use them. Untouched geometry and its GPU normals are left exactly as the compute brush left them.
- Per-entity undo in multimesh scenes: removed the `undo_stack.clear()` that fired on every mesh selection (strokes silently lost their history when switching meshes). `undo()`/`redo()` now return `{needs_cascade, entity_id}` and the surface rebuild cascades the entry's own entity via new `Scene::splice_entity` instead of always the active one (fixes wrong-entity cascade in locked/subdivided meshes). `apply()` now skips entries whose entity was deleted rather than replaying local indices against the active mesh; projection undo resolves its own entity too.

## 2026-05-28

- Fix stale entity refs: mesh/multires changed from once-bound references to pointers reseated per-frame and after mid-frame entity changes (selection, deletion, load, remesh). Prevents wrong-entity writes in multi-mesh scenes.
- Step 6: tri-ID FBO decode for multi-entity — `render_tri_offset` on MeshEntity (set in flatten_()); BrushStroke/DabContext carry it; set_anchor and walk_brush_region decode global tri ID → local; F10 pick and click-select use render_mesh(); draw_mesh uses render_ index count; sync() calls upload_selection() so sel_table is always current (was never initialized at startup → all apply shaders skipped every vertex).
- Step 5: per-entity compute dispatch — `u_vertex_offset` uniform added to all 13 compute shaders; dispatch functions accept vertex_offset param; DabContext carries render_vertex_offset + render_vertex_count; begin() stores them on BrushStroke; GPU readbacks (pos/norm/mask) corrected for entity offset; ensure_accum/move_buffers sized to render total; dirty-vert filter converts global→local IDs; snapshot_stroke_normals allocates global-size and copies at entity offset. Multi-entity sculpt now dispatches to the correct VBO range.

## 2026-05-27

- Startup/insert friction removed: fixed lvl-4 icosphere, no pre-lock click, insert commits on drag release.

## 2026-05-25

- Object move in SELECT mode: click+drag an already-selected mesh to translate it in the view plane (right/up relative to camera). Handles multi-selection, mirror pairs, and keeps the multires base cage in sync so cascade doesn't snap positions back.
- ImGui button islands: brush selection (Draw/Crease/Pinch/Move/Smooth/Mask) and ops (multires up/down, undo/redo, save/load) as squircle buttons with hotkey labels, drop shadows, and selection highlights. Two vertical brush columns + one horizontal ops row, top-left. Existing TextOverlay toolbar moved to bottom-left.
- Button island polish: full text labels instead of hotkey abbreviations, auto-width buttons, single vertical brush column, removed semi-transparent island backgrounds, instant hover tooltips with shortcut descriptions.
- Add Export button (Ctrl+E) to ops row; tooltips now appear centered below cursor.

## 2026-05-24

- Multimesh step 5 — multi-select + per-mesh subdivision. (1) Replaced `edit_mesh_id`/`edit_pair_id` two-uniform approach with a selection-table SSBO at binding 22: `sel_table[mesh_id]==1` means editable. All compute shaders (draw, smooth, move, mask) now read from it; one O(next_id) upload on selection change. (2) Matcap vertex shader replaced 3 fixed uniforms (`uActiveMeshId`/`uActivePairId`/`uPreviewMeshId`) with `uSelectedIds[16]` + `uSelectedCount` uniform array — handles arbitrary multi-selection up to 16 meshes. `uSelectedCount==0` means "all visible" (single-mesh case). (3) Ctrl+click in SELECT mode toggles meshes in/out of the selection set (with mirror-pair awareness). Plain click remains exclusive select. (4) `Scene::extract_active` + `Scene::splice_active` enable per-mesh multires level switch: with >1 alive mesh, cascade operates on a standalone copy and the result is spliced back into the combined buffer (shift subsequent entries' offsets, rebuild adjacency). Lock initialization also extracts only the active mesh into the multires stack. Single-mesh fast path preserved (direct `cascade_to_level` into mesh).
- Fix SELECT-mode pick: Y coordinate was double-flipped (passed GL bottom-up to `read_triid_region` which already flips internally), causing the pick to sample from a vertically-mirrored screen position. Clicking the selected mesh would hit a masked mesh's triangle (selecting it instead), clicking a masked mesh would hit the selected mesh (no-op), and picks only worked near screen center where the flip is identity. Now passes top-down `cy` directly. Same fix applied to the F10 debug-pick path.
- Multimesh step 4 — GPU-derived object mask. Moved from CPU `Mesh::object_mask` (std::vector<float>) + full O(V) rewrite + GPU upload on each selection change, to shader-derived tinting from per-vertex `aMeshId` and three uniforms (`uActiveMeshId`, `uActivePairId`, `uPreviewMeshId`). Shader: `vObjMask = (aMeshId matches any active/pair/preview id) ? 0.0 : 1.0`. Deleted `Mesh::object_mask`, `Renderer::vbo_obj_mask` (and its init/dtor/gen), `Renderer::update_object_mask`, and `Scene::perform_mask_swap_` / all 5 callers. Added `Renderer::vbo_mesh_id` (GL_UNSIGNED_INT attrib at location 3, populated from `mesh.vert_mesh_id` via `glVertexAttribIPointer` — the integer-pointer variant is mandatory, the float variant would let the driver reinterpret the bit pattern as a float and produce garbage). Selection change now costs three `glUniform1ui` calls instead of O(V) CPU rewrite + GPU upload. `Scene` now tracks `preview_mesh_id_` (set in `add_preview`, cleared in `remove_preview`/`commit_preview`) so the INSERT preview sphere renders untinted alongside the existing selection during placement instead of inheriting the "deselected" tint. GL 3.3 baseline; integer vertex attribs have been in-core since GL 3.0.
- Multimesh step 1 — mirror-map + cascade-aftermath consolidation. Moved `populate_mirror_x_map`, `g_mirror_use_topology`, and the per-subdiv icosphere mirror-map cache out of `main.cpp` onto `Scene::refresh_mirror_map` / `Scene::set_mirror_topology` (Scene ctor now takes `MultiresStack&`). All 14 `populate_mirror_x_map(...)` callers in `main.cpp` swapped to `scene.refresh_mirror_map(...)`; all 5 `g_mirror_use_topology = X` writes swapped to `scene.set_mirror_topology(X)`. The four cascade-aftermath blocks (level-switch, undo, redo, project) collapsed from the drifted partial-sync pattern (`populate_mirror_x_map` + `upload_mesh` + `upload_screen_mesh` + per-block adjacency/mirror upload variants) to the canonical two-liner `scene.refresh_mirror_map(); scene.sync();`. Last two direct `mesh.registry.find` calls in `main.cpp` swapped to `scene.find`. `main.cpp` 1590 → 1547 LOC; the architectural win is removing the last `populate_mirror_x_map` / `g_mirror_use_topology` references from outside `Scene`.
- Multimesh step 1 — also moved `Mesh::append_mesh` / `Mesh::remove_mesh` / `Mesh::perform_mask_swap` off `Mesh` into `Scene`'s private composition primitives (`append_mesh_`, `remove_mesh_`, `perform_mask_swap_`). These are scene-composition concerns that happened to touch mesh buffers; keeping them on `Mesh` left a "what is a mesh" boundary smell. `mesh.h` / `mesh.cpp` no longer carry any multi-mesh logic.
- Multimesh step 2 — extracted INSERT state machine into `InsertController` (`include/insert_controller.h` + `src/insert_controller.cpp`, ~410 LOC). `InsertState` struct moved into the controller as a private nested type. `main.cpp` calls `insert_ctrl.tick(...)` once per frame; the controller owns ESC handling, the SUBDIVIDING/PLACING/MIRROR_PROMPT/IDLE sub-phases, the cancel-on-mode-switch fallback, and the snap-to-X=0 vs mirror-prompt split. PLACING phase now uses `scene.sync_partial(dirty)` instead of two direct renderer calls (same op, fewer cross-class hooks). Scroll-suppression in the main camera-zoom branch reads `insert_ctrl.is_subdividing()` instead of poking `insert_state.phase` directly. `wrap_cursor` lost its `static` qualifier — the controller forward-declares and calls it. `main.cpp` 1547 → 1202 LOC (−345).

## 2026-05-23

- (WIP — numerous crashes and minor bugs) Multi-mesh edit isolation: selecting a mesh (or mirrored pair) in Select mode now persists the object mask into Edit mode — non-selected meshes stay visually tinted and are fully locked from all brush operations (draw, smooth, crease, pinch, move, mask). GPU compute shaders filter vertices by mesh_id via the existing SSBO at binding 21. `perform_mask_swap` also unmasks the mirror pair when present. Selection + pair IDs are synced to `ComputeState::edit_mesh_id/edit_pair_id` at all selection change points (select click, insert commit, delete fallback, file load/reset).
- (WIP — numerous crashes and minor bugs) Insert mode (Spec 3): key 2 enters insert mode with full IDLE→PLACING→SUBDIVIDING state machine. Click on mesh surface places a preview icosphere at the hit point (barycentric interpolation for exact position); click on empty space unprojects onto the view-aligned plane through camera target. Drag right/left to scale the sphere (sensitivity scales with scene radius). Release mouse to lock size, then scroll to change subdivision level (0–6, removes and re-appends at new level). Enter or left-click confirms: clears preview flag, selects the new mesh, performs mask swap, rebuilds mirror map, clears undo stack, returns to Edit mode. ESC cancels at any phase (removes preview, cleans up buffers). Switching interaction mode (keys 1/3) while a preview exists also cancels cleanly. `MeshEntry` gains a `preview` flag. `InsertState` struct manages phase, spawn point, radius, subdiv level, and cached unit-sphere directions for drag rescaling. Scene-relative base radius (15% of bounding sphere) and drag sensitivity (0.3% of scene radius per pixel).
- Fix `begin_frame`/`glfwPollEvents` ordering: per-frame flags (`mouse1_just_pressed`, `mouse1_just_released`, `enter_pressed`) were cleared immediately after being set because `begin_frame()` ran after `glfwPollEvents()`. Swapped order so flags survive through the frame body. Fixes dead "click on empty canvas" reset-view code.
- (WIP — numerous crashes and minor bugs) Multi-mesh selection system (Spec 2): interaction mode keys 1 (Edit), 2 (Insert placeholder), 3 (Select). In Select mode, clicking a mesh picks it via screen-buffer triangle ID → vert_mesh_id lookup, performs mask swap (selected mesh unmasked, all others fully masked), rebuilds mirror map, and clears undo stack. Delete key removes the selected mesh (compacts buffers, auto-selects next alive mesh). Guards: cannot delete the only mesh; no sculpting in Select/Insert modes.
- `Mesh::perform_mask_swap(target_mesh_id)`: sets mask=0 for target mesh's vertices, mask=1 for all others.

## 2026-05-21

- Remesh post-mirror (WIP): `cleanup_seam_slivers` cleans up the small triangle chunks hugging the mirror plane after `mirror_positive_half`. GPU seam_snap_weld snaps verts with `|x| < snap_tol` (0.5 × target_edge) to x=0 and welds spatial duplicates within weld_tol (0.0625 × target_edge); verts that fell in the band `(weld_tol, snap_tol]` without being pulled to the seam still leave near-degenerate sliver tris flanking x=0. New pass scans for verts with `seam_tol < |x| < 10×seam_tol` (≈10% of target edge) that have a 1-ring neighbor already on the seam, snaps them (plus their mirror twin via `mirror_x_map`) to x=0, re-welds coincident seam verts via brute-force (dy²+dz²) pairing with the same weld_tol, then re-runs the all-seam-tri cull from `mirror_positive_half`. Mask-protected verts are skipped. Reduces seam chunks noticeably but doesn't eliminate them — some artifacts persist outside the seam_band radius or in geometry the 1-ring-seam-neighbor heuristic doesn't reach.
- Remesh: pre-pass that relaxes flipped triangles before edge ops run. Sculpting occasionally inverts a tri the brush couldn't catch; left alone, the first collapse touching it propagates the inversion outward as a fan of damaged geometry. New `repair_flipped_tris` detects inversions via `dot(face_normal, vn0+vn1+vn2) < 0` — vertex normals are already area-weighted by incident faces, so an isolated bad tri stands out cleanly while a genuine consistent fold doesn't trigger. Each vert belonging to any flipped tri gets Laplacian-relaxed toward its 1-ring centroid (α=0.5, up to 5 iters); patch boundaries converge first, interior follows on next iter. Respects mask (≥1.0 verts never move) and seam (verts at |x|<seam_tol keep x=0). Runs unconditionally on the full mesh before target_edge_length sampling.
- Crease and pinch brushes: same X-mirror symmetry fix as the draw brush. Dropped the `anchor.x * vp.x < 0.0` half-space gate in both `crease_accum` and `pinch_accum`, switched weight from `atomicAdd(1.0)` to `atomicMax(floatBitsToUint(1.0))` so amplitude is anchor-count-independent, and wired the existing `draw_accum_symmetrize` pass into `apply_crease` / `apply_pinch` (passing `accum_sym_ssbo` to `dispatch_draw_apply` via the same `accum_override` path the draw brush uses). Strokes parallel and close to the seam now stay continuous across x=0 and produce byte-for-byte symmetric pairs.
- Draw brush: drop the `anchor.x * vp.x < 0.0` gate in `draw_accum` and make weight idempotent. The gate hard-partitioned anchor_a and anchor_b to opposite half-spaces, so the brush's spherical footprint on the primary side never bled across the seam — a +x stroke's falloff stopped dead at x=0 instead of cancelling smoothly with the mirror anchor's bleed-over. With the gate removed, both anchors deposit on every vert in their radius; their X components carry opposite signs (`anchor_normal_b.x = -anchor_normal_a.x`) weighted by each anchor's falloff, so the net X-deposit is `nx * (fa - fb)` — positive on +x, negative on −x, exactly zero on the seam where `fa == fb`. Mirror symmetry now falls out of the math directly, and the transition across x=0 is continuous (no more clipped half-circle). Weight changed from `atomicAdd(1.0)` per deposit to `atomicMax(floatBitsToUint(1.0))`: any deposit sets weight to 1, regardless of how many anchors reach the vert. Without this, near-seam verts that pick up both anchors would average to half-strength versus far-from-seam verts that pick up only one — visible amplitude step at the secondary anchor's radius edge.
- Draw brush: strict X-mirror symmetry via accum-symmetrize pass. Dual-anchor accum is mathematically symmetric only when paired verts are exact mirrors; small tessellation/normal drift between twins gave slightly different per-vertex deposits, compounding into visible asymmetry over a stroke. New `draw_accum_symmetrize` compute shader runs between `draw_accum` and `draw_apply` when mirror_x is on: for each paired (v, mv) it writes `out[v] = accum[v] + (-mx, my, mz, mw)` into a companion `accum_sym_ssbo`. Parallel thread on mv produces the X-mirror of out[v] by construction → paired displacements are byte-for-byte symmetric regardless of mesh drift. Apply reads from the sym buffer via a new optional `accum_override` arg to `dispatch_draw_apply`. Self-paired/orphan/seam verts copy through unchanged, so mask gating and the per-vertex fallback for unpaired −x verts are both preserved. New binding slot `BIND_ACCUM_SYM = 20`. One extra compute dispatch per draw dab.
- Crease/pinch brush retuning. Tangent (pinch) term in both shaders was `w*w*3.8*pinch/R` with `pinch = R*strength*0.5`, giving peak per-dab tangent displacement of ~1.9× the vertex's distance to the anchor — verts overshot the anchor, piled at the apex, and left the outer ring sparse. Replaced with linear `w*pinch/R` (no `w²` peak-in-the-middle, no 3.8 overshoot factor). Negative-pinch (inflate-away) branch dropped from `w²*6` to `w*1.5`. CPU amplitudes retuned: crease `disp_amount` 0.5→0.15, `pinch_amount` 0.5→0.35 — pinch now dominates ~2.3× over normal push, restoring the gather feel without the catastrophic overshoot. Crease ridges stay clean instead of collapsing into a black hole.

## 2026-05-20

- Crease/pinch brush: fix normal breakage from pinch component. Replaced normalized tangent pull (equal displacement for all vertices → triangle collapse at center) with proportional pull (displacement scales with distance to anchor → exponential convergence, no crossing). 3.8x multiplier restores crease sharpness.
- Compute normals: skip degenerate triangles (near-zero area) when accumulating vertex normals, preventing garbage face normals from poisoning shading at crease crossings.
- Pinch brush ctrl-subtract mode: negative pinch now flattens (projects vertices onto anchor plane) instead of reverse-pinching.
- First-click subdivision lock: clicking LMB on the icosphere pre-lock now only freezes the subdivision level (no dab applied). A centered prompt "Click LMB to set subdivision level" is shown until locked. Subsequent clicks sculpt normally.
- Top-left stats panel: shrink text scale (2.0 → 1.5) and line height (24 → 18) so all entries fit within the existing 220×300 box without enlarging it.
- Recolor TextOverlay UI (toolbar, slider, notification, prompts, FPS, version, dialog text) to the IBM CGA 16-color palette. Color constants defined once in `src/ui_overlay.cpp` under a `cga` namespace; brush settings = light gray, geometry stats = light green, subdiv = brown, toggles = light cyan, slider/header = yellow.
- Move "Click LMB to set subdivision level" prompt higher (win_h − 110 → win_h − 200) so it sits clear of the model and bottom HUD.
- Subdiv prompt: now two centered lines ("Scroll: subdiv level" + "Click LMB to set subdivision level") placed just below screen center, both in CGA magenta. "Scroll: subdiv level" hint removed from the top-left toolbar (it was redundant with the centered prompt). Toolbar "Subdiv level:" line recolored brown → CGA magenta to match.
- Brush cursor ring: tilt the ring to match the surface tangent plane at the cursor. Single tangent-plane basis (U, V) ⊥ N used for both the projected ellipse (positions) AND the world-space rim (shading) — earlier attempt used two independent parameterizations (`major_dir/minor_dir` from `n_screen` vs `U,V` from `cross(N, ref)`), which disagreed for any `aLocal` so the screen shape didn't line up with the front/back lighting (visible as X-flip on +x, Y-flip on bottom, and the ring "rotating off" the normal at edge-on). Now `ellipse_rim = u_screen*x + v_screen*y` and `rim_world = U*x + V*y` describe the same point. Per-axis visibility clamp lifts whichever projected basis vector collapses below 0.18 of radius (perpendicular to the other), so the ring keeps a visible sliver at the silhouette without distorting face-on geometry. Thickness expansion uses the parametric tangent normal so the band stays uniform on tilted surfaces.
- Fix cursor ring reading normal from vertically mirrored position: `read_normal_region` already flips Y internally, but the caller in main.cpp pre-flipped with `win_h - 1 - cy`, double-inverting the coordinate. Ring now tilts to match the actual surface under the cursor.

## 2026-05-19

- Version string: derived from `git describe --tags --always` at CMake configure time instead of hardcoded. Displays as tag (e.g. `v0.0.9`) or `v0.0.9-N-ghash` when commits ahead.
- Brush cursor: fix ring shape to screen-space circle (matches world-space sphere brush footprint). Old normal-tilted ellipse was a holdover from screen-space sculpting era — caused 90-degree visual rotation on tilted surfaces. 3D front/back shading retained via surface normal. Crosshair (X marker) at brush center appears only when cursor is on mesh, with boosted brightness for visibility. Also fix stale `on_model` flag (normal FBO sample was overriding depth check, keeping crosshair visible off-mesh). Remove superseded mismatch² changelog entry.
- Linux AppImage: CI builds inside an Ubuntu 20.04 container (glibc 2.31) with bundled shared libraries for broad compatibility. Auto-published to GitHub Releases alongside the Windows zip on tag pushes.
- Windows build: GitHub Actions CI builds a self-contained exe (static GLFW + CRT) on every push to main. Tagged releases (v*) auto-publish a zip to GitHub Releases.
- Windows portability fixes: guard missing assets dir in CMake, enable USE_STD_FILESYSTEM for ImGuiFileDialog on MSVC, define _USE_MATH_DEFINES for M_PI, add missing `<functional>` include.
- Remove deprecated retopo code and rename retopo flags to remesh.
- README rewrite: full controls reference, shader pipeline explanation, install instructions for Windows/Linux/source.
- Added MIT license.
- v0.0.8 tagged: first release with both Windows exe and Linux AppImage on GitHub Releases.

## 2026-05-18

- Remesh mask boundary: protect stitching tris from collapse and flip. `collapse_short_edges` blocks edges whose adjacent tris contain a mix of pinned and interior verts — these are the boundary tris connecting the protected (masked) region to the remeshed interior; collapsing them broke connectivity and left holes along the mask border. `flip_edges` now also blocks flips where either opposite vert (vc/vd) is pinned, preventing rewiring of boundary connectivity.
- Remesh seam: anti-straddle guards in `flip_edges` and `collapse_short_edges`. Flip blocks edges where the two opposite verts sit on opposite sides of x=0. Collapse blocks ops where `new_pos` is on one side and a surviving neighbor of `v_remove` is on the other. Prevents seam-crossing triangles from being created during remesh iterations — eliminates the source geometry that produced post-remesh sail/mohawk artifacts.
- Remesh seam repair: GPU three-pass pipeline in `mirror_positive_half`. (1) Compute shader snaps drifted seam verts to x=0 — topological detection (neighbors on both +x/-x sides) with wider tolerance (50× seam_tol, up from 25×). (2) Compute shader welds spatially-close verts at x=0 within 6.25× seam_tol — brute-force per-seam-vert search, merge map with chain-chasing, indices remapped CPU-side. (3) All-seam tri cull removes degenerate planar "sail" triangles (all 3 verts at x=0) that form mohawk fins on the mirror plane. Connected-component cleanup (union-find) after the full mirror pass discards any remaining orphan geometry. New shaders: `seam_snap_src`, `seam_weld_src`; new SSBO binding `BIND_SEAM_WELD_MAP` (slot 19).
- Remesh seam repair (superseded): previous CPU-only topological snap pass replaced by the GPU pipeline above.
- Remesh mask-aware mirror: `mirror_positive_half` now skips fully-masked geometry (mask ≥ 1.0). Protected verts excluded from seam snap, protected tris excluded from seam-split/delete/mirror. Preserved -x masked verts paired with +x counterparts via spatial matching so boundary tris stitch seamlessly. Support ring (partial mask) goes through the normal mirror pipeline.
- Fix remesh `compact_mesh` not remapping `m.mask` through vertex compaction — mask values drifted out of sync with vertex indices across iterations. Also `split_long_edges` now interpolates mask for new split vertices.
- Remove scrapped remesh seam diagnostic (bridge-bucketing printf block, ~50 lines).
- Area normal displacement for crease and pinch brushes. Crease uses anchor normal for both displacement direction and tangent plane projection; pinch uses it for tangent plane. Facing check still uses per-vertex normals. Shared `set_area_normal` template helper populates anchor normal params across all three brush types (draw, crease, pinch).
- Draw brush: area normal displacement. Each dab now displaces all vertices along the cursor's surface normal (anchor normal) instead of per-vertex frozen normals. Eliminates hard notches and reflected curvature when crossing previous strokes perpendicularly — the displacement direction is uniform across the brush radius, so verts on opposite flanks of an existing ridge move the same way.
- GPU-resident mesh: eliminate CPU shadow buffers and CPU brush fallbacks. Renderer no longer maintains `cpu_pos`/`cpu_norm`/`cpu_mask` arrays — `upload_mesh`, `update_mesh_partial`, and `update_mask` build temporary buffers on the fly. Screen mesh expansion moved to a GL 4.3 compute shader (`screen_expand_src`) that reads VBO pos/norm + EBO as SSBOs and writes flat triangle-soup directly — no CPU readback during sculpting. Brush CPU fallback paths deleted: `back_project` (~90 lines), CPU `apply_move` (~145 lines), and all CPU-gating logic (`gpu_applied_positions`, `bp_done`, `prev_dirty`, `flood_beyond_screen` + BFS buffers). GPU→CPU readback at pen-up (`finalize`) retained for undo, multires, and file I/O. Net: −593 lines, +172 lines across 5 files.
- GPU mask brush: compute shader writes directly to vbo_mask per-vertex (world-distance falloff, dual anchor for mirror). Eliminates CPU walk_brush_region / cached_triid path during mask strokes; mesh.mask synced at pen-up via targeted glGetBufferSubData for undo commit. CPU fallback retained when compute unavailable.
- Fix: mask now survives multires level switches (D/Shift-D), undo/redo cascade, and manual projection. Previously cascade_to_level rebuilt the mesh and mask was silently dropped. Same save/restore pattern already used by project-file load.


## 2026-05-17

- Remesh wip: seam discipline at the source (#7 gates). `collapse_short_edges` now allows pinned-vs-pinned (snaps `new_pos.x = 0`) and blocks any collapse whose non-pinned `v_keep` ends up with `|new_pos.x| < seam_tol` — non-pinned verts can no longer drift into the seam band via midpoint collapse. `remesh_smooth_src` gains a `u_seam_tol` uniform; non-pinned verts clamp output x to `sign(in_pos.x) * max(seam_tol, |new_x|)`, so tangential smoothing can't push a vert into the band or flip across x=0 over multiple outer iters. Plumbing: new `seam_tol` parameter on `dispatch_remesh_smooth` (header + call site). Also renamed the shader's `centroid` local to `nbr_centroid` — `centroid` is a reserved GLSL interpolation qualifier; earlier driver tolerance broke after the new uniform shifted line numbers. Empirically: steady-state remeshes show `[weld] ≤1` and `[mirror] split 0` (gates hold the line all 10 iters). First remesh after a multires level-up still produces ~200 mirror seam-splits from pre-existing crossings in the subdivided input — the gates only prevent new drift, they don't repair input. Duct-tape removal (`weld_seam_outliers` + the seam-split block in `mirror_positive_half`) deferred to a follow-up session along with an upstream snap-and-cull for subdivided meshes.
- Remesh wip: `EdgeTable` vert→edge index to CSR. Old `std::vector<std::vector<uint32_t>> vert_edges` was vc separate heap allocations rebuilt 4-5× per outer iter; replaced with a flat CSR pair (`vert_edge_offset` size vc+1, `vert_edge_list` size 2×num_edges) plus a small per-vert side-buffer (`vert_edge_extra`) for adds via `add_edge` (only `flip_edges` does this). `build()` does a two-pass count-then-place fill — same total work, far better cache locality and zero per-vert realloc churn. New templated `for_edges_at(v, f)` helper walks CSR then extras with a `false`-to-stop convention; `vertex_valence`, `link_condition`, and `collapse_would_invert` (both loops) updated to use it. `find_edge`, `remove_edge`, and the `lookup` hashmap unchanged for this round — bigger win was the nested-vector → flat-array structural change.
- Remesh wip: sliver test in `select_stretched_src`. Existing GLSL flagged only longest>1.2×target_len and longest/shortest>1.5; both miss thin tris whose edges all fall under target_len. Added a law-of-cosines max-angle-cosine check (>0.966 ⇔ smallest angle <15°), OR'd into the existing selection. Handful of muls per tri on the GPU dispatch — no perceptible cost.
- Remesh wip: lower `split_long_edges` MAX_ITERS from 20 to 8. The touched_tris guard defers edges sharing a tri with an already-split edge to the next sub-pass; in practice these clear in 2-3 follow-ups, so 8 leaves plenty of headroom. Cuts the worst-case per-call adjacency-rebuild budget by ~60%. `collapse_short_edges` cap left at 20 — collapses can cascade differently.
- Remesh wip: convergence-based outer loop. `split_long_edges`, `collapse_short_edges`, and `flip_edges` now return total op counts; outer loop sums them per iter and breaks when `total < max(8, tri_count/1000)`. The hard 10-iter ceiling stays as a safety net, but a settled mesh now bails after 2-3 iters instead of grinding through all 10. Floor of 8 prevents tiny meshes from running full count over 1-2 trivial ops; 0.1% scales for large meshes. New `[remesh] iter N: …` per-iter print and a closing `outer loop: K/N` summary.
- Remesh wip: drop redundant `build_adjacency` at the bottom of `split_long_edges` sub-pass (next sub-pass's top-of-loop rebuild covers it; on the last sub-pass `rebuild_all` covers it). Replace per-check `std::acos` (3× per call) in `min_tri_angle` with a max-cosine compare against `cos(MIN_TRI_ANGLE)` in both split and collapse — same gating, no acos in the hot path.
- Remesh: trim `collapse_would_invert`. The second loop walked `et.vert_edges[v_keep]` and had a `!tri_contains_vert(m, tri, v_keep)` guard that could never trigger (every edge incident to v_keep contains v_keep by construction) — dead code removed. More importantly, when v_keep doesn't move (`new_pos == get_pos(v_keep)`) every simulated normal equals its original, so the whole second loop was pure cost; now gated by a `delta.dot(delta) > 0` check up front. Catches the `pinned[v_keep]` case in the main collapse pass and the no-op seam-snap (vert already at x=0) in `weld_seam_outliers`.
- Remesh: `grow_selection` and `mirror_selection` now run on GPU; `tri_sel` stays in `remesh_trisel_ssbo` end-to-end across the select → grow → mirror → find_pinned → smooth_weights → smooth chain. New shaders (`grow_selection_src`, `mirror_selection_src`) operate in place on the trisel SSBO with a single-tri-buffer pong (`remesh_trisel_pong_ssbo`) snapshotted via `glCopyBufferSubData` before each ring/mirror pass — the kernel reads the snapshot and writes the live buffer (atomicOr for the mirror spread). `dispatch_select_*` no longer readbacks; `dispatch_find_pinned`, `dispatch_compute_smooth_weights`, and `dispatch_remesh_smooth` drop their `tri_sel`/`core_sel` upload entirely. CPU readback of `tri_selected` happens at most twice per outer iter (once for the raw-selected count, once after grow+mirror for split/collapse/flip), down from a tri_sel re-upload before every dispatch. `rebuild_all`'s mirror_selection call removed — `mesh.mirror_x_map.clear()` made it a no-op anyway, but the GPU buffer was about to use stale data, so the path is now explicitly skipped. CPU `grow_selection` and `mirror_selection` deleted from `remesh.cpp` (~60 lines). Finishes the Top-5 #3 architectural item from the audit.
- Remesh: 3-step tangential smooth with GPU ping-pong, single CPU readback. Previously `dispatch_remesh_smooth` did one dispatch (ping→pong) and read back to CPU; the ping/pong SSBOs existed but were unused beyond that single hop. Now the dispatch loops 3 times with `std::swap(in_buf, out_buf)` between iterations, `GL_SHADER_STORAGE_BARRIER_BIT` between dispatches, and a single `GL_BUFFER_UPDATE_BARRIER_BIT` + readback at the end. Each inner step recomputes the centroid from the moved positions, so tangential flow tracks the moving target instead of overshooting toward a stale one. Upload cost (positions, normals, weights, pinned, tri_sel, indices) and readback cost are unchanged — only the cheap dispatches multiply. Snappier feel reported by user; if features wash out, lower `lambda` at `remesh.cpp:1408` from 0.8 toward 0.4–0.5.
- Remesh: drop `vector<bool>↔vector<uint32_t>` transcoding around every GPU dispatch. `tri_selected`, `core_selected`, and `pinned` now flow as `std::vector<uint32_t>` end-to-end — CPU layout matches std430 SSBO layout, so `glBufferSubData` takes `.data()` directly and the readback fills the output vector with no per-element unpack loop. Removed 5 transcode loops (4 upload, 4 readback) from `compute_remesh.cpp` and the matching plumbing in `remesh.cpp`. CPU consumers (split/collapse/flip/weld) treat non-zero as truthy — no behavioral change. First step toward keeping selection state GPU-resident; full elimination of select↔smooth roundtrips still pending (needs GPU-side `grow_selection` + `mirror_selection`).
- Remesh: `flip_edges` now loops until convergence (max 5 passes). Botsch-Kobbelt-style — `unordered_map` iteration order is random, so an edge that becomes flippable only after its neighbor flips never got caught in a single sweep. Wrapped the edge-walk in `while (changed && pass < 5)`; each pass clears `touched_tris` and re-checks. Free in practice (flip is the cheapest pass) and gives noticeably better valence distribution per outer iter, especially around mask boundaries and stretched seed regions.
- Remesh: skip full `rebuild_all` after flip and after smooth. Flip changes indices but not vertex/tri count or which verts belong to the selection (gated on both adjacent tris already selected), so pinned, smooth-weights, selection, and mirror map are all invariant — new `rebuild_after_flip` only refreshes CPU+GPU adjacency and normals. Smooth touches positions only with `pinned[v]` verts gated out, so `rebuild_after_smooth` only recomputes normals. Drops two `et.build(mesh)` calls per outer iter (collapse builds its own at sub-pass start); the lighter rebuilds cut ~half the per-iter wall time on big meshes.
- Remesh: frontier-BFS `grow_selection`. Previous version did a full `O(rings × tri_count)` scan with a `std::vector<bool>` copy per ring; replaced with a frontier queue that visits each tri exactly once at its minimum hop distance. `O(frontier × avg_valence)` per ring, zero per-ring allocations. Big speedup on the 8-ring auto-detect path and on small mask regions.
- Fix remesh mirror_positive_half: compact mesh before classifying vertices into seam/+x/-x sides. Orphaned vertices from the -x filter were being used in the old vert_mirror/side arrays, causing all geometry to be discarded. Recompile debug output to diagnose vertex distribution.
- Remove CPU fallbacks from remesh: delete select_stretched_tris, select_unmasked_tris, find_pinned_verts, compute_smooth_weights, tangential_smooth and their helpers (~220 lines). GL 4.3 compute is now a hard requirement — perform_remesh calls GPU dispatches unconditionally. Old class-based compute headers (compute_common.h, compute_draw.h, etc.) and original compute.cpp monolith deleted.
- Split compute.cpp (2318 lines) into 6 focused files: compute_common (init/compile/cleanup), compute_draw (draw brush pipeline), compute_smooth (smooth brush + normals + stroke autosmooth), compute_crease_pinch (crease & pinch brushes), compute_move (move/grab brush), compute_remesh (remesh GPU passes). Same ComputeState struct, same interface, zero call-site changes. Original compute.cpp removed from build.

## 2026-05-16

- GPU compute_smooth_weights for remesh (Tier 1): per-vertex smooth weight computation ported to compute shader. First GPU-to-GPU handoff — reads pinned and full_sel from SSBOs already written by find_pinned and select passes, writes weights directly to remesh_weights_ssbo with no CPU readback. Tangential smooth reads the buffer in the same frame. Added `weights_on_gpu` flag to `dispatch_remesh_smooth` to skip re-uploading weights when GPU computed them. Tier 1 complete.
- GPU find_pinned_verts for remesh (Tier 1): per-vertex boundary/seam detection now dispatched as a compute shader. Shader reads pos_x for seam detection, scans CSR adjacency for selected/unselected tri mix. Seam snap (pos_x → 0) applied CPU-side after readback. `upload_adjacency` moved into `rebuild_all` so GPU adjacency is always current for both find_pinned and smooth, removing the redundant upload before smooth.
- GPU per-tri selection for remesh (Tier 1): `select_stretched_tris` and `select_unmasked_tris` now dispatch compute shaders when GPU is available, replacing the CPU sqrt-per-edge loops. Both run in every `rebuild_all` call (4× per iteration). Reuses remesh SSBOs already allocated for tangential smooth; readbacks tri_sel uint-array to CPU for the topology passes. CPU fallback preserved.
- GPU tangential smooth for remesh (Tier 1 GPU port): `perform_remesh` now accepts an optional `ComputeState*` and dispatches a compute shader for the per-iteration tangential smoothing pass instead of the CPU fallback. Ping-pong SSBOs (bindings 0/13) avoid read-write races; normals, weights, pinned, tri-sel, and indices uploaded per-call; positions readback to CPU mesh arrays after dispatch. CPU fallback preserved when compute is unavailable. CPU wall-clock savings scale with mesh size.
- Fix remesher seam stability: unify seam tolerance to single `seam_tol` constant (relative to edge length), snap seam verts to `x=0` at pin time, inherit pin state on edge splits, block pinned-vs-near-seam collapses, fix `mirror_positive_half` side classification to use tolerance-based checks, and filter degenerate post-split triangles. Eliminates tangled tris and zero-length seam edges on repeated remesh.
- Add `weld_seam_outliers` post-remesh pass: collapses the bottom-1% of seam-band edge lengths after all iterations, clearing outlier short edges that survive per-iteration collapse due to pin/near-seam interactions. Band-gated (|x| < 2×seam_tol), percentile-based threshold, same safety checks as the main collapse pass.

- Migrate crease and pinch brush accum shaders from screen-space pixel dispatch (16×16 2D workgroups, texture fetches, EBO index resolution, barycentric overdraw) to vertex-space dispatch (1D 256-thread, reads frozen stroke normals from SSBO). Eliminates per-pixel overdraw, 3 texture fetches, and EBO lookups per dab; mirrors draw brush pipeline exactly. Mirror handled via dual-anchor (use_b) in the accum shader — removes the separate dispatch_draw_mirror_apply post-pass for both brushes.

## 2026-05-15

- Add AppImage packaging. Build script (`packaging/build-appimage.sh`) produces a portable `Chisel-x86_64.AppImage` via linuxdeploy. Custom `AppRun` entry point supports `--install` (copies .desktop file and icon to `~/.local/share/` for app launcher integration) and `--uninstall` (removes them).
- Add project save/load pipeline with custom binary `.chisel` format. Tagged-chunk layout (MESH, MRES, CAMR, OPTS) persists full sculpting state: mesh geometry, masks, multires stack (base cage + all displacement layers), camera orbit, and mirror/subdiv settings. Unknown chunks are skipped for forward compatibility. Ctrl+S saves to current path (Save As dialog if no path yet), Ctrl+Shift+S always opens Save As. Ctrl+O now accepts both `.chisel` and `.obj` files — dispatches by extension. Post-load rebuilds normals, adjacency, mirror maps, and GPU buffers. New files: `include/project_file.h`, `src/project_file.cpp`.
- Migrate import/export dialogs from hand-rolled bitmap UI to ImGuiFileDialog. Ctrl+E opens a save dialog, Ctrl+O opens a load dialog — both browse the filesystem with `.obj` filter, default path `~/Desktop/chisel-sculpts` (created on launch if absent). Export confirms overwrite. Failure paths now surface via ImGui error modal popup instead of the notification bar. Bookmarks enabled (`USE_PLACES_BOOKMARKS`). ESC closes dialogs via both ImGuiFileDialog and Chisel's existing key handler. Input gating blocks sculpting while a file dialog is open. All import logic (mesh replace, undo clear, spatial mirror, multires lock) preserved exactly. Removed `draw_export_dialog`, `draw_import_dialog`, and 10 obsolete `InputState` fields (filenames, cursor pos, blink timers, confirm flags). Hand-rolled quit dialog and other overlays untouched.
- Integrate Dear ImGui and ImGuiFileDialog as vendored dependencies in `external/imgui/`. ImGui compiles as a static library target linked against chisel. Init/shutdown in main.cpp after GLFW+GL context, using callback chaining (`install_callbacks=true`) so both ImGui and Chisel receive all input events. Per-frame input gating via `WantCaptureMouse`: suppresses drag latch, click, and scroll when cursor is over an ImGui window — unless a sculpt stroke is already in progress, which continues uninterrupted. Brush cursor hides over ImGui windows; OS cursor appears. `ImGuiConfigFlags_NoMouseCursorChange` keeps ImGui from overriding Chisel's cursor visibility. Demo window renders as verification target. Phase 1 setup only — no UI design yet.

## 2026-05-14

- Add OBJ import on Ctrl+O. Modal mirroring the export dialog: filename text field, Enter to load, ESC to cancel, Backspace to delete. On confirm, `Mesh::import_obj` loads the file, the canvas is replaced (mask cleared, adjacency rebuilt, spatial mirror map computed since imported topology isn't a known icosphere subdivision), `multires_stack_init_from_lock` re-bases the stack at the imported geometry with `mesh_locked=true` so scroll-subdivide won't overwrite it, renderer/compute buffers re-upload, camera reframes to the new bounding sphere, undo stack clears, brush state resets. Missing extension auto-appends `.obj`. Failure shows a notification rather than touching the current mesh.
- Modal UI now steals keypresses from the sculpting pipeline. `key_callback` gates non-dialog keys when `quit_requested`, `export_dialog_active`, `import_dialog_active`, or `retopo_confirm_pending` is set — only ESC/Enter always pass, Backspace passes in text dialogs, Y/N pass in confirm dialogs. Fixes typing `sword.obj` triggering the S size slider, the Y wireframe toggle, etc. Modifier state still updates so post-modal shift/ctrl stays correct.
- Add post-stroke autosmooth on the Draw brush. At pen-up, `BrushStroke::finalize` runs one Laplacian pass at strength 0.3 over the stroke's `snap_list` verts (new `stroke_smooth_apply` compute shader — per-vertex over a compact ID list, mask-gated, ~30 lines GLSL). The smoothed positions are what the undo entry records as the "after" state, so undo rolls back to pre-stroke and includes the smoothing. Refreshes normals via `dispatch_compute_normals` so the deferred normal readback picks up post-smooth values. Toggled with B; default ON, per-session (resets each launch). Toolbar shows "Autosmooth: ON/OFF"; transient notification on toggle. Other brushes untouched.
- Fix GPU Draw brush snowball: each dab was reading displacement direction from the live `vbo_norm`, which `compute_normals` had already tilted toward the camera from the previous dab. Result: long strokes near silhouettes biased toward the camera and folded triangles. Now `BrushStroke::begin` snapshots `vbo_norm` into a new `stroke_norm_ssbo` (allocated/grown like `move_init_ssbo`) via `glCopyBufferSubData`, and `draw_accum` binds the frozen buffer at `BIND_NORMALS`. Every dab in the stroke displaces along the surface normal as it was at pen-down.
- Draw brush per-vertex gate switched from cylinder-perpendicular to Euclidean (sphere) distance from the anchor. The perpendicular gate pulled in hidden geometry behind silhouettes — wrong for a 2.5D depth-buffer-pixol tool. Added the anchor-side x-sign mirror gate that smooth/crease/pinch already use, so primary and mirror anchors no longer double-deposit on seam verts.
- Draw brush per-vertex gate uses perpendicular-to-view distance instead of Euclidean distance to the anchor. A screen-space brush circle projects into world as a cylinder along the view ray, not a sphere; using the perpendicular component matches that and fixes two artifacts at grazing angles: bead-like gaps between dabs (screen-spaced dabs were further apart in world units than their spherical footprint near silhouettes) and over-wide strokes when the radius was naively inflated to compensate.
- Draw brush per-vertex rewrite fixes mirror artifacts on the icosphere. Replaced the per-pixel `draw_accum` (screen AABB walk, GBuffer texture sampling, bary-distributed atomic adds) with a per-vertex compute shader: one thread per vert tests its own world-distance against the primary anchor and — when mirror is on — the X-reflected anchor, depositing `vn * disp * falloff` with unit weight per in-range anchor. Two-anchor sum gives clean midline symmetry (same approach as the Move fix); per-vertex processing reaches occluded mirror-side verts that no pixel-walk could touch. Each anchor uses its own view direction for the facing test (`view_b = (-view_a.x, view_a.y, view_a.z)`) so verts visible only from the mirrored virtual camera still pass. `draw_mirror_apply` no longer dispatched for Draw; brush path drops GBuffer texture binds, bary interpolation, and the screen-AABB compute.
- Mask now gates GPU sculpt brushes. Apply shaders (`draw_apply`, `draw_mirror_apply`, `smooth_apply`, `smooth_mirror_apply`, `move_apply`) bind `vbo_mask` as an SSBO at slot 12 and scale per-vertex displacement by `(1 - mask[v])`. Mirror variants gate on the destination twin's mask; `smooth_mirror_apply` blends `dst` toward the mirrored `src` so locked twins hold position. CPU `mesh.mask` stays authoritative (remesh, undo, paint brush) and `vbo_mask` mirrors it via the existing `update_mask` funnel — same code path, no resync logic. Removed the five `!mesh.mask.empty()` CPU-fallback guards in `apply_smooth/crease/pinch/draw/move_gpu`; sculpt brushes now respect locked regions instead of silently downgrading to CPU.
- Fix GPU Move brush mirror seam (visible pinch/ridge at x=0 and asymmetric drift on icosphere pair-straddling seams). Replaced the "capture one side + reflect delta via mirror_x_map" pipeline with a two-anchor sum: `move_capture` now stores a `vec2` weight per vert — `w.x` from the primary anchor, `w.y` from the X-reflected anchor — and `move_apply` writes `target = init + total*w.x + mirror_total*w.y`. Mirror symmetry falls out of the math, so motion no longer relies on `mirror_x_map` (which drifts on icosphere seams where most pairs straddle x=0 rather than sitting on it). Dropped the `move_mirror_apply` shader and dispatch entirely; weight smooth pass and weight SSBOs upgraded to `vec2`.

## 2026-05-13

- Smooth brush capture pass now uses the same per-vertex world-distance gate as move. Replaces the screen-driven 16x16 pixel dispatch (which only saw verts whose triangle was hit by a visible pixel) with one thread per vertex testing distance to the anchor sphere. Catches geometry hidden behind silhouettes and extrusions — smooth now reaches the same set of verts as move. `smooth_accum` shader simplified: no `triid`/`bary` textures, no atomic max, no CAS first-touch (each vert has a single writer).
- Move brush is now GPU-driven. Four new compute shaders: `move_capture` (brute-force per-vertex world-distance gate that snapshots weight + init position + appends to a compact affected list, replacing the screen-walk + adjacency BFS used on CPU), `move_weight_smooth` (ping-pong Laplacian over the affected set), `move_apply` (`positions[v] = init[v] + total*weight`, delta cached in accum for the mirror pass), and `move_mirror_apply` (writes `(-dx,+dy,+dz)` to `mirror_map[v]`). Persistent stroke SSBOs (`move_affected`, `move_weights`, `move_weights_pong`, `move_init`) survive across dabs, sized lazily via `ensure_move_buffers`. The affected list is read back once at capture; positions sync at pen-up via the existing `gpu_positions_deferred` path. CPU `apply_move` retained as fallback for masked meshes or unsupported compute.
- Fix Draw brush crash when stroke crosses model silhouette into background. `apply_draw` early-exits left `gpu_applied_positions=false` and stale `dirty_verts`, so `post_dab` called the move-only `back_project` path, which indexes `bp_done`/`disp_weight` — vectors only allocated for the Move brush. Now `apply_draw` clears `dirty_verts` up front and sets `gpu_applied_positions=true` on every early-exit (off-mesh anchor, mask present, empty region), making off-mesh dabs a clean GPU no-op.
- GPU brush compact dirty list: `draw_apply` compute shader now builds a compact dirty vertex list via `atomicAdd` as a side effect, reusing `smooth_dirty_ssbo`. Draw, Crease, and Pinch brushes use `readback_smooth_dirty` (compact list readback) instead of `readback_accum_dirty` (full SSBO scan). Eliminates `vertex_count * 16 byte` GPU→CPU readback per dab.
- Deduplicate snap+mirror dirty vert logic into `snap_and_mirror_dirty()` helper with bounds checking. All four GPU brush apply methods (smooth, draw, crease, pinch) use it. Logs `[CRASH-GUARD]` on out-of-bounds vertex IDs instead of segfaulting.
- Add bounds check in `expand_dirty_to_affected` for vertex IDs exceeding `vertex_count`.
- Clear `gpu_dirty` at end of `post_frame()` (belt-and-suspenders with existing clear in main.cpp dab loop).
- Fix `populate_mirror_x_map` early return that skipped building mirror map when called without `icosphere_level` in topology mode pre-lock. Added bounds validation in `dispatch_draw_mirror_apply` and `dispatch_smooth_mirror_apply`.
- **NOTE**: GPU brush segfault during long continuous strokes is still under investigation. Bounds guards added to narrow down the crash location.

## 2026-05-12

- Fix GPU brushes not working after remesh. Accumulation buffer was not resized to the new vertex count after remesh, causing GPU brushes (Draw, Smooth, Crease, Pinch) to operate on a buffer sized for the old topology. Added `compute.ensure_accum_buffer(mesh.vertex_count())` after remesh, matching the pattern used when switching multires levels.
- Fix crash when sculpting on non-base multires levels. GPU brush paths (Draw, Smooth, Crease, Pinch) had `!stroke_writes_to_base` early-return guards that silently skipped all work, causing `post_dab` → `back_project` to access empty move-only buffers (OOB crash). Removed the guards so GPU brushes run on all levels; snap captures now record `multires.disp` values for non-base levels; `finalize` readback converts VBO world deltas to local-frame displacements via the tangent frame.
- GPU-pure brushes for Draw, Crease, and Pinch. All three now follow the unified GPU pattern: `dispatch_*_accum` → `dispatch_draw_apply` → `dispatch_draw_mirror_apply` → `readback_accum_dirty` → snap capture → deferred position sync at pen-up. Eliminated redundant per-dab CPU readbacks (`readback_accum` + `populate_disp_from_readback`) for Crease/Pinch; Draw no longer double-writes via `back_project` when GPU apply is active. New `readback_accum_dirty()` scans accum SSBO for vertices with `w > 0` (lightweight: 4 bytes per vertex instead of 16), matching the compact dirty-list pattern from Smooth. Removed dead code: `populate_disp_from_readback()`, `cpu_pos` sync block in `post_frame`, `can_gpu_apply` conditional. Simplified `post_frame` to two branches: GPU normals path (for all GPU brushes) vs CPU upload path (Move only). Conditional allocation in `begin()`: disp_*, bp_done, prev_dirty, flood_* arrays now Move-only; GPU brushes skip their allocation entirely.
- Multires level switch GPU sync fix. After switching levels, `compute.upload_adjacency()` and `compute.upload_mirror_map()` were not being called, leaving stale SSBOs while mesh.vertex_count() updated. Caused out-of-bounds access in `dispatch_compute_normals` when sculpting at higher levels post-switch. Added adjacency and mirror map re-uploads to the level-change block in main.cpp (lines 434-438), matching the pattern from mesh init and post-remesh. Bug predated GPU-pure refactor but was masked by Crease/Pinch using CPU apply path; now exposed because all GPU brushes call `dispatch_compute_normals`.

## 2026-05-11

- Phase 5 Draw brush GPU wiring: new `apply_draw` method dispatches `draw_accum` → `draw_apply` → `draw_mirror_apply` compute pipeline. At base level with no mask, VBO positions written directly by GPU (no CPU position upload per dab); at non-base multires levels or with mask, falls back to `back_project` + `update_mesh_partial` so displacement is correctly decomposed into the local frame and mask scaling is applied. Added `GL_SHADER_STORAGE_BARRIER_BIT` between accum and apply dispatches (the existing `GL_BUFFER_UPDATE_BARRIER_BIT` only covers CPU readback, not shader-to-shader SSBO reads). Stroke sign locked on first dab to prevent silhouette-edge flips.
- Smooth brush: GPU-side compact dirty list. The `smooth_accum` shader now uses `accum[v*4+0]` as a first-touch flag (CAS 0→1) and atomically appends vertex IDs to a compact SSBO. Replaces the full `readback_accum` (V*16 bytes) + O(V) CPU scan with a counter readback (4 bytes) + compact ID list (~few KB). Eliminates ~2MB/dab of wasted memory traffic on a 500K mesh.
- Smooth brush: deferred GPU→CPU position readback from per-dab to pen-up. During the stroke, `mesh.pos_*` / `multires.base` / `cpu_pos` stay stale while the VBO is authoritative; one bulk `glGetBufferSubData` at `finalize` syncs everything before undo commit. Eliminates a full pipeline flush per dab.
- Move brush: stripped dead GPU dispatch from `apply_move_gpu`. The GPU `move_accum` shader computed per-frame incremental deltas, but the CPU path (which uses capture-once weights with absolute positioning) unconditionally overwrote its output every frame. Removed the wasted compute dispatch, readback, and sync stall. CPU path remains authoritative. GPU migration plan in `todo-movebrushgpu.md`.
- Phase 4 UI Extraction: Moved all overlay rendering (quit dialog, export dialog, retopo confirm/progress, toolbar, slider, notification, FPS, version) from main.cpp into `ui_overlay.h`/`ui_overlay.cpp`. main.cpp render section reduced from ~260 lines of inline drawing to 9 function calls. No behavioral changes.
- Phase 3 State Machine: Added `AppState` enum (IDLE/SCULPTING) and `StrokePhase` enum (NONE/BEGIN/ACTIVE/END). Main loop is now a clean state dispatcher with explicit transitions instead of nested if/else. Pen-up finalization (undo commit, GPU normals readback, frame cache invalidation) moved from 45 inline lines in main.cpp to `BrushStroke::finalize()`. `needs_mesh_update` moved from main.cpp local to BrushStroke member. `first_dab` bool replaced by `StrokePhase::BEGIN` check. `bool active` replaced by `StrokePhase phase` with `is_active()` accessor. Cursor wrapping extracted to shared `wrap_cursor()` helper (was duplicated for orbit and sculpt). Camera controls and one-shot actions (undo/redo/mask/project) now explicitly gated by IDLE state. No behavioral changes.

## 2026-05-07

- Phase 2 GPU Refactor: Extract per-brush GPU dispatch from main.cpp into brush.cpp methods. Added `BrushRegion`, `DabContext` shared types; `compute_brush_region()` and `populate_disp_from_readback()` helpers replacing 4 copy-pasted region calculations and 3 copy-pasted readback loops. Moved move_* fields into `MoveState` sub-struct and mask_* fields into `MaskState` sub-struct. New methods: `apply_smooth()`, `apply_crease()`, `apply_pinch()`, `apply_move_gpu()`, `post_dab()`, `post_frame()`. Main.cpp sculpt loop inner dab body shrunk from ~400 lines to ~35 lines. Fixed crease/pinch not following the stroke: added `set_anchor` call inside each apply method (previously never called for crease/pinch) and added prev_dirty clearing to prevent back_project from only processing stale vertex sets. Zero behavioral changes for smooth/move/mask paths.
- Phase 1 Big GPU Refactor: Strip all CPU brush paths. Deleted ~785 lines of code: `apply_draw`, `apply_crease`, `apply_crease_single_dab`, `apply_pinch`, `apply_smooth`, `capture_region`, `flood_beyond_screen` (but kept for Mask/Move use). Removed CPU readback caches (`depth_buf`, `normal_buf`, `triid_buf`, `bary_buf`, `original_depth`, `cached_normal`), smooth-specific buffers (`smooth_affected`, `smooth_brush_weight`, `smooth_affected_list`). GPU-only mode: `set_anchor` always reads single pixels from renderer, `begin()` now takes `BrushType` parameter and reads full-screen cache for Mask and Move (capture uses `walk_brush_region`). Flood writes in GPU readback loops deleted (GPU shaders handle full footprint). Smooth CPU fallback removed; smooth dispatch in main.cpp is now the only path. Crease/Pinch CPU fallbacks deleted (GPU paths stay); Draw redesign deferred to Phase 5. Mask brush retains CPU path temporarily (`walk_brush_region` + `flood_beyond_screen`) until GPU shader arrives. Move brush capture pass still uses CPU walk (needs GPU shader in Phase 2). App is now "GPU or nothing" for production brushes — graceful if compute unavailable but no fallback rendering.

## 2026-05-06

- Draw brush: simplify to direct accumulation. Removed target-height displacement system (draw_touched, draw_origin, draw_peak buffers, projection capping logic). Draw now works like crease/pinch: accumulates displacement directly, no non-accumulating peak tracking or smoothing. Simpler, more predictable, easier to debug.
- Draw/crease/pinch brushes: fix `prev_dirty` not being updated with flood_touched vertices when GPU path is used. GPU draw accumulate populates `flood_touched` correctly, but `prev_dirty` (used by `back_project` to optimize vertex iteration) was being cleared and never repopulated. Now `prev_dirty` is synced to `flood_touched` after `flood_beyond_screen` completes in all three brushes, ensuring `back_project` processes all affected vertices regardless of GPU/CPU path.
- Draw/crease/pinch brushes: lock stroke sign to prevent reversal at silhouette edges. Once a stroke starts with a positive (or negative) displacement, all subsequent displacements maintain that sign by clamping against the anchor normal direction. Prevents visual flipping when sculpting quickly across front-facing → back-facing geometry boundaries.
- Draw brush: fix stroke being reverted when the cursor crosses the silhouette into background. After a GPU draw_apply dab, `cpu_pos` is now synced from `mesh.pos_x` for the dab's `gpu_dirty` set unconditionally (previously only inside the `gpu_normals_path` branch). The next CPU-only dab's `update_mesh_partial` does a contiguous range upload, and a stale `cpu_pos` in that range was overwriting the GPU-applied displacement with pre-stroke positions.
- Smooth brush: dedicated `smooth_mirror_apply` compute shader. The draw-brush mirror_apply mirrors *displacements* from accum xyz, but smooth writes positions in-place and leaves accum xyz at zero, so the previous reuse was a silent no-op for smooth (mirror twins never moved). New shader copies primary-side absolute positions onto twins with x reflected, gated on accum weight > 0 AND `positions[v].x` sharing the anchor's sign so straddle triangles near the seam can't overwrite anchor-side twins from the opposite side. CPU twin sync mirrors the just-read primary positions instead of issuing a second VBO readback.
- Compute shader: fix crease/pinch GLSL syntax. Changed double-parenthesis cast `(float)(expr)` to `float(expr)` for AMD driver compatibility. Crease and pinch shaders now compile cleanly on RX 460 (Mesa 24.1.1).

## 2026-05-05

- Crease brush: integrated dab spacing with main loop path interpolation. Removed internal dab-spacing conflict that caused blockiness at low speeds and straight lines at high speeds. Crease now uses the same `input.brush_spacing` + Catmull-Rom interpolation system as draw/smooth/pinch. Provides smooth curves at any cursor speed while maintaining responsive feel. Performance improved 3-4×.
- Compute shader: GPU move brush fix. Shader was using pixel-space falloff with hardcoded approximations; replaced with proper world-space distance-based falloff. Added `anchor_x/y/z` and `world_radius` to `MoveAccumParams`. Shader now computes `world_dist = distance(world_pos, anchor)` and uses `brush_falloff(world_dist, world_radius)` matching draw/crease/pinch pattern. Mirror gate now uses actual anchor position (was using magic constant 500.0 offset). Requires valid anchor (pen-down sets position), falls back to CPU if anchor invalid. Move brush now fully GPU-accelerated with correct world-space semantics.
- Compute shader: GPU pinch accumulate. Per-pixel dispatch over brush region, computes tangent-space pull toward anchor, full mirror support. Accumulate → readback → back_project pipeline. Pinch + mirror GPU-accelerated.
- Compute shader: GPU crease accumulate. Replaces CPU walk_brush_region with GPU per-pixel dispatch. Shader computes normal displacement + pinch component (pulls toward anchor in tangent-space). Full mirror support (rejects pixels on opposite X-half). Accumulates to GPU, readback to CPU, processes through back_project pipeline. Crease + mirror now GPU-accelerated.
- Compute shader: GPU mirror apply for smooth brush. Smooth accumulate shader now rejects mirror-side pixels via anchor sign-test. After smooth apply iterations finish on primary side, dispatch `draw_mirror_apply` shader to write mirrored positions to twins. Dirty vert list expanded to include twins for GPU normals. Fixes the CPU smooth + mirror crash (was falling back to CPU with stale cached_triid). Smooth + mirror now fully GPU-accelerated.
- Compute shader: GPU mirror apply (draw brush + smooth). Mirror edits now fully GPU-accelerated. New `draw_mirror_apply_program` shader reads accum buffer, writes `(-dx, +dy, +dz)/weight` to mirror twin vertices. Separate `mirror_map_ssbo` uploaded at mesh init/remesh. Seam vertex handling: X-displacement zeroed on CPU before upload, mirror-apply skips self-mapped vertices. Dirty vert list expanded to include twins for GPU normals dispatch. No visual regression, no performance cost. Removes the `!mirror_x` gate that previously forced entire pipeline CPU-only when mirroring.
- Compute shader: smooth brush GPU path (Chunk 6, WIP — now complete with mirror). Smooth accumulate shader identifies affected verts + max brush weight via FBO textures (CAS atomic max), now with mirror_x support. Smooth apply shader does iterative Laplacian smoothing per-vertex using adjacency CSR, writes positions directly to VBO. Skips FBO readback at pen-down, skips walk_brush_region entirely. Undo snapshots + mesh sync via VBO readback. Smooth + mirror crash fixed — no more CPU fallback on eligibility mismatch.
- Catmull-Rom spline interpolation for dab placement during fast strokes. When multiple dabs are placed per frame, positions follow a smooth curve through recent cursor history instead of straight-line segments. Falls back to linear for slow strokes (single dab/frame) and move brush.
- Pen-up normals sync: read back from GPU (glGetBufferSubData on affected range) instead of full CPU recompute_normals. Eliminates stroke-end stutter.
- Compute shader: GPU normals perf fix — skip per-dab CPU normals computation in GPU path (use lightweight 1-ring expansion only), deduplicate gpu_dirty before dispatch (sort+unique eliminates overlapping-dab redundancy), defer mesh.norm sync to pen-up (single recompute_normals). Eliminates the main bottleneck during fast brushing at high poly.
- Compute shader: GPU normals (Phase 5). Per-vertex compute shader reads positions from VBO SSBO, iterates adjacent triangles via CSR adjacency (uploaded once at mesh init), accumulates area-weighted face normals, normalizes, writes directly to normal VBO. Eliminates last CPU→GPU upload per dab for the GPU draw path. Dirty vert list uploaded to SSBO per dispatch. Adjacency re-uploaded after remesh/subdivision.
- Compute shader: eliminate FBO readback (Phase 4). GPU draw path no longer reads full-screen triid/bary/normal at pen-down (~30MB readback removed). Accumulate shader already reads FBO textures via samplers; set_anchor now does 3 single-pixel reads per dab instead. Non-draw brushes (crease/pinch/smooth/move/mask) retain full readback. CPU fallback gracefully no-ops when cached arrays are empty and anchor invalid.
- Compute shader: GPU apply (Phase 3). After target-height + Laplacian finalize displacements on CPU, upload to accum SSBO and dispatch per-vertex apply shader that normalizes and writes directly to position VBO. Eliminates position upload in update_mesh_partial for no-mirror, base-level, no-mask draw strokes. CPU back_project still runs for undo/multires.base sync; normals-only partial upload replaces full mesh partial. Falls back to CPU path when mirror active, multires level != base, or mask painted.
- Compute shader: draw accumulate (Phase 2). GPU shader replaces per-pixel walk for draw brush when anchor valid. Dispatch over brush region pixels, read FBO textures (triid/bary/normal) via samplers, alias VBO/EBO/accum as SSBOs, atomically accumulate displacement per vertex using CAS float emulation. CPU readback + population of disp arrays, flood seed extraction (weight > 0). Target-height and Laplacian smoothing unchanged (act on GPU/CPU results identically). Fallback to CPU path when compute unavailable or anchor off-mesh. Verified on AMD RX 460 — app sculpts without crashes.

## 2026-05-04

- Compute shader infrastructure (Phase 1): GL 4.3 capability detection via ARB extensions, compute shader compile/dispatch helpers, SSBO binding constants, accumulation buffer management. Validated end-to-end on AMD RX 460 (GL 4.6, Mesa 24.1.1) — includes CAS float atomic emulation test (64 threads → exact 64.0). Dual-path groundwork for GPU brush pipeline.

## 2026-05-03

- Move brush: Laplacian smoothing of displacement field (2 iterations) for softer shape blending. Smooths only vertices affected in previous frame to avoid boundary discontinuities when brush direction changes. Significantly improves deformation quality at stroke edges.
- Mirror pre-lock cache: icosphere mirror maps now cached by subdivision level (0-7), eliminating redundant spatial rebuilds during interactive level adjustment. Deterministic generation means we build once per level, then reuse.
- Spatial mirror matching: replaced O(n²) brute-force search with spatial grid (cell size = 2×tolerance, indexed by y/z). Searches 3×3×3 neighborhood per vertex, major speedup on high-res meshes. Mutual nearest-neighbor pairing unchanged.

## 2026-05-01

- Move brush: Laplacian smoothing on influence field for softer point distribution. Three iterations of weight-averaging across mesh neighbors with explicit mirroring ensure symmetric falloff. Eliminates sharp rings and produces natural deformation in the offset donut.

## 2026-04-30

- Post-remesh mirror by geometry: instead of spatial matching (which left ~3-5% unpaired vertices), the remesher now deletes all -x geometry and mirrors the +x half. Symmetry is guaranteed by construction — every -x triangle is the exact reflection of a +x triangle, seam vertices shared. Mirror map built from the duplication table, zero spatial matching needed.
- Seam-crossing edge split: before the delete-and-mirror step, edges that straddle x=0 (one vertex on +x, one on -x) are split at the exact intersection point. Ensures every triangle is cleanly on one side of the seam plane so the mirror produces a watertight mesh with no gaps at the seam.
- Mirror overhaul: simplified brush mirror from per-vertex partner reflection with cancellation/center-normal blending (~200 lines removed) to single-side walk + reflection in back_project. Removed `spatial_mirror` per-stroke buffer, seam-cancellation cursor lookup, and center-normal seam blending. Kept walk_pass lambda refactor and `anchor_pos.x * pixel_world_x` half-side gate.
- Spatial mirror rebuild: replaced hash-based matcher with brute-force mutual nearest-neighbor. Splits verts into +x/-x buckets, finds nearest reflected match from both sides, only commits pairs where both agree. Adaptive tolerance (50% mean edge), tight seam threshold (1% mean edge). Eliminates crossed pairings that caused displacement spikes.
- Fix: `mirror_of()` now guards against INVALID (0xFFFFFFFF) entries in mirror_x_map, preventing wild memory writes after remesh.
- Fix: `rebuild_all()` in remesher clears mirror_x_map before intermediate iterations, preventing `mirror_selection()` from reading stale INVALID entries (crash).
- Fix: `mirror_selection()` bounds-checks mirror_x_map entries against vertex count.

## 2026-04-29

- Remesh refactor: `perform_remesh()` now rebuilds spatial mirror internally via `build_mirror_spatial()` instead of clearing the map and deferring to caller — improves encapsulation.
- Fix: post-remesh vertices with no mirror partner no longer have X motion clamped — previously `build_mirror_spatial` self-mapped asymmetric vertices the same way as true seam vertices, causing all remeshed verts to lose X movement with mirror on.
- Remesh mirror handling: destructive remesh now switches from topology to spatial mirror mode automatically. Mirror setting (X key) is preserved — status displays "Mirror: Spatial" post-remesh. Mirror selection and seam-vertex pinning removed from inside the remesher.
- Support ring for mask-driven remesh: selection grows 2 rings into masked territory to create transition geometry. Per-vertex smooth weights provide a gradient (core=1.0, ring-1=0.67, ring-2=0.33, boundary=0.0) so border triangles get proper sizing without distorting masked geometry.
- Wireframe debug fix (Y key): invalidate cached edge buffer on every toggle transition so post-remesh topology is always reflected correctly.
- Mask undo: mask brush strokes and Ctrl+A mask clear are now on the undo stack. Snapshots old mask values on first touch per stroke, commits diff on pen-up.
- Ctrl+A mask clear works with any active brush, not just the mask brush.
- Mirror status display: shows "Mirror: X" (topology), "Mirror: Spatial", or "Mirror: Off" depending on mode.

## 2026-04-28

- Hybrid mirror: topology-derived pre-remesh, spatial on-demand post-remesh. After remesh, `mirror_x_map` is left empty. When mirror is enabled and `mirror_x_map` is empty, brush builds a temporary spatial hash at pen-down and uses it for the stroke, discarding at pen-up. Pre-remesh topology mirror (propagated through Loop subdivision) unchanged. Enables seamless symmetry on remeshed meshes without false vertex pairing.
- Mask-driven remesh (/ key with mask painted): select only fully-unmasked triangles (all 3 vertices unmasked) for remeshing. Mask boundary acts as a precise barrier — mixed-vertex boundary triangles are left alone, preserving sharp detail. Falls back to auto-detect (stretched tris) when no mask is painted.
- Mask brush (M key): paint/erase per-vertex mask values with accumulation blending, sparse storage, and mirror symmetry. Ctrl+I inverts entire mask (flips 0→1, 1→0). Ctrl+A clears mask. Mask state is transient (not tracked in undo). Defaults: 100% strength, 64% hardness.
- Mask visualization: dark gray overlay shows 0..1 mask gradient on sculpted surface (matcap blend mode darkens unmasked regions).
- Mask protection: all sculpting brushes (draw, crease, pinch, smooth, move) now respect the mask. Masked vertices (mask > 0) get reduced deformation, fully masked (mask=1) get none. Blending is linear per-vertex. Mirrored vertices both get protected when symmetry is active.

## 2026-04-27

- Fix T-junction holes in remesher split pass: replaced stale-edge-table single pass with a repeat-until-converged loop (≤20 sub-passes) that rebuilds adjacency each iteration and looks up adjacent tris via vert_tri_offset/vert_tri_list instead of the edge table.
- Fix boundary edges from intra-batch split conflicts: added touched_tris guard so two long edges sharing a triangle cannot both be split in the same sub-pass; deferred edges are caught by the next sub-pass with fresh adjacency.
- Fix collapse pass stale tri references: replaced single-pass interleaved collapse with repeat-until-converged loop; candidates collected with consumed_verts guard, applied in batch via vert_tri_offset/vert_tri_list; tri_selected and pinned remapped before each compact_mesh so sub-pass index lookups stay correct.
- Fix flip pass intra-pass conflicts: added touched_tris guard so two flips sharing a triangle cannot both fire in the same pass.
- Split threshold dead-band: skip edges ≤ high * 1.1 to prevent near-threshold edges producing near-threshold children that re-trigger splitting.

## 2026-04-26

- Selective isotropic remesh (/ key): zero-dependency split/collapse/flip/smooth loop that only touches stretched triangles (e.g. grab-pull distortion). Auto-detects bad regions by aspect ratio + edge length, grows selection 2 rings, mirrors for symmetry, pins boundary verts for seamless stitching. Replaces Instant Meshes path.
- Retopo (/ key, now replaced): auto-retopologize via Instant Meshes CLI; replaces stack.base with clean quad mesh, wipes multires stack, keeps sculpting live. Target face count = current_tris/4.
- OBJ import (Mesh::import_obj): round-trips Chisel's own format exactly; handles tri/quad/ngon faces, v//vn and v/vt/vn formats, fan-triangulates polys.
- F key focus: zooms to last brush anchor position rather than mesh center when a stroke has been made; falls back to mesh center otherwise.
- Pinch brush (V key): pulls surface tangentially toward brush center; Ctrl inverts to spread. Pure tangential — no normal displacement. Mirror-aware.
- Fix smooth lock (double-shift) not loading smooth's own strength/hardness: toggle now swaps brush_strength/hardness with per_brush[SMOOTH] so HUD and sliders reflect smooth's values. Slider saves also write to SMOOTH while locked.
- Per-brush settings: strength and hardness are now remembered independently per brush type. Switching brushes (D/C/G/Q/E) saves current values and restores that brush's last-used settings. Size remains shared. *(Opus 4.6 was here)*
- Smooth brush: iterative Laplacian (3 passes per dab) and raised strength multiplier (0.3→0.64) for much more effective smoothing. Each iteration reads updated positions so the effect propagates outward. Zero allocation on the hot path (CSR adjacency). *(Opus 4.6 was here)*

## 2026-04-25

- Crease brush (C key): combines inward normal displacement with tangential pinch toward brush center. Pinch uses squared falloff for sharp V-profile. Subtract (Shift) inverts to ridge. *(Opus 4.6 was here)*
- Target-height displacement: draw brush no longer stacks height across overlapping strokes — vertices already at or past the target are left alone, so adjacent and overlapping strokes blend smoothly. *(Opus 4.6 was here)*
- Dab interpolation: when cursor moves multiple spacing distances in one frame, stamps evenly-spaced intermediate dabs along the path. Fast strokes now deposit the same material density as slow ones. *(Opus 4.6 was here)*
- First dab fires immediately on pen-down instead of requiring cursor movement to exceed spacing threshold. *(Opus 4.6 was here)*
- Camera near plane set to -100 (ortho): eliminates model clipping when zoomed in close. *(Opus 4.6 was here)*
- Draw brush peak displacement continues seamlessly when crossing the mirror line mid-stroke — vertices previously displaced only by mirror back_project now inherit their pre-stroke origin from the snap system instead of resetting to zero. *(Opus 4.6 was here)*
- Falloff curve updated: minimum 15% flat center at all hardness levels (`inner = 0.15 + hardness * 0.55`), matching the move brush's smoother transition. Affects draw and smooth brushes. *(Opus 4.6 was here)*
- Cursor ring uses cached pen-down normals during active strokes instead of live mesh normals — eliminates jitter from surface deformation mid-stroke. *(Opus 4.6 was here)*
- Dab spacing: brush only applies when cursor moves ≥ spacing fraction of brush radius since last dab. Adjustable via O key slider (5%–100%, default 25%). Move brush exempt (needs every frame). *(Opus 4.6 was here)*
- Facing threshold default changed from 0.05 to 0. *(Opus 4.6 was here)*
- Draw brush: non-accumulating peak displacement. Each vertex keeps the largest displacement any single dab produces; holding the brush still or re-brushing the same area doesn't increase height. Displacement scaled to brush world-space radius × strength. *(Opus 4.6 was here)*
- Move brush uses absolute repositioning: snapshots vertex positions at pen-down and computes target as `init_pos + total_delta * weight` each frame, instead of accumulating incremental deltas. Eliminates crease artifacts at the brush falloff boundary and clipping against neighboring extruded geometry. *(Opus 4.6 was here)*
- Multires max level raised from 7 to 9 (~5.2M tris via Ctrl+D). Pre-lock scroll cap unchanged. *(Opus 4.6 was here)*
- Cursor wraps at screen edges during sculpting (both axes). Brush application is skipped on the wrap frame so the teleport doesn't cause a displacement spike — next frame resumes cleanly from the new position. *(Opus 4.6 was here)*
- Sphere gate replaces cylinder gate in `walk_brush_region` and `flood_beyond_screen`: distance test is now plain Euclidean from the anchor point instead of cylinder-axis decomposition. Fixes grab brush distortion from the cylinder's directional bias. Screen slack for grazing angles retained. *(Opus 4.6 was here)*
- Brush no longer disconnects mid-stroke when cursor leaves the mesh — stroke stays active until pen-up, so you can drag past the silhouette and back without breaking the stroke. Off-mesh frames safely no-op (anchor invalid → no pixels hit). *(Opus 4.6 was here)*
- Ring tilt now samples center pixel only; resets flat when cursor leaves the mesh. *(Opus 4.6 was here)*
- Brush disconnects when cursor center pixel leaves the mesh — no more partial strokes bleeding off the edge. *(Opus 4.6 was here)*
- Facing threshold gate ([ / ] to adjust): skips brush pixels whose surface normal is too edge-on to the camera. 1px white contour line visualizes the threshold boundary on the mesh. *(Opus 4.6 was here)*
- Angle-dependent screen bbox slack: walk region expands up to 3× at grazing angles so the cylinder gate can produce a round footprint instead of being clipped. *(Opus 4.6 was here)*
- Adjacency flood: brush now extends past the visible silhouette by BFS-walking mesh adjacency from screen-visible vertices outward, gated by the same cylinder test. All three brush types (draw, smooth, move) get the extension. Vertices past the silhouette use their live mesh normal for displacement direction. *(Opus 4.6 was here)*
- Remove cursor centroid-shift and normal smoothing: cursor now tracks the raw mouse position instantly instead of drifting toward the mesh centroid with lerped normals. Fixes the "slow cursor" feel when hovering over the mesh. *(Opus 4.6 was here)*
- Replace world-space sphere gate in `walk_brush_region` with capped-cylinder gate whose axis is the surface normal at the cursor (captured from the pen-down FBO). Perpendicular-to-normal distance gates the cylinder body; along-normal cap (factor 2×) prevents back-face bleed. Screen bbox slack reduced from 2× to 1× — cylinder footprint on the surface is always circular regardless of view angle.
- Adaptive stride now always uses stride=1; removed the radius-based bump to 2/3. F9 debug override still works.

## 2026-04-24

- Remove `cam.distance` scaling from `apply_draw` displacement amount: brush strength is now expressed in world units directly, so stroke depth is consistent regardless of zoom level. Previously strength scaled with orbit distance, making far-out strokes disproportionately deep.
- Debug tools: F9 cycles adaptive stride override (0=adaptive → 1 → 2 → 3 → 0), F10 picks the mesh vertex under the cursor for per-frame `[deposit]` logging in `apply_draw`. Both are zero-cost when not active.

- Fix grab brush first-frame lurch: `mouse_button_callback` now zeroes `prev_mouse_x/y` to the current cursor position at pen-down, so the delta on the first sculpt frame is always zero. Removed the compensating `capture_frame` skip from `apply_move` — delta ownership now lives in input, not in the brush.
- World-space brush footprint: `walk_brush_region` now uses world-space distance as the primary accept test and the value passed to falloff. When `anchor_valid`, the screen bounding box expands by 2× to cover oblique-angle projections, and each pixel is accepted or rejected by its interpolated world position vs `anchor_world_radius`; `dist` and `eff_radius` passed to callbacks are in world units. Off-mesh fallback retains the old screen-space behavior. All three brushes (draw, smooth, move) updated. Stroke dabs are now round on the surface at any view angle rather than round on screen.
- Surface locality gating: `walk_brush_region` now rejects pixels whose interpolated world-space position exceeds the world-space brush radius from the cursor's 3D anchor point. Anchor is computed by `set_anchor` (called at the top of `apply_draw` and `apply_smooth`) by reading the cursor pixel from the cached FBO and converting the screen brush radius to world units. Prevents strokes on a protrusion tip from reaching through to the surface behind it, and eliminates the "wedge deepening at oblique angles" artefact. Move brush unaffected (its capture pattern already provides equivalent locality).
- Mirror sculpting and draw brush improvements: screen-buffer shader now outputs world-space normals (was view-space, caused direction-locked strokes); `apply_draw` uses captured pen-down normals instead of live ones; mirror cancellation and near-seam normal blending to kill seam artifacts; mirror composition in `back_project` handles symmetric overlap correctly.

## 2026-04-23

- Chunk 4c — topology-derived mirror map: per-level mirror pairs propagated through Loop subdivision instead of rebuilt via spatial hash on every level switch. Built once at lock (spatial hash on base cage, instant at 12–642 verts), then propagated lazily into `stack.mirror[k]` during cascade using the fixed Pass-4 index layout of `loop_subdivide` — no hash table re-run, no ordering assumption. Exact, permanent per-topology, zero-allocation in brush path. Spatial-hash fallback retained via `--mirror=spatial` flag. Mirror invalidated and rebuilt on projection and lock; cleared selectively on undo of projections.
- Chunk 4b — automatic projection on Shift+D (level-down): before descending, auto-runs inverse-Loop projection from L_max onto the target level and pushes a projection undo entry, so Ctrl+Z after Shift+D reverts the bake. Level-up (Ctrl+D) unchanged.
- Fix projection undo entry silently dropped: `UndoStack::push` was guarding on `e.verts.empty()`, which is always true for PROJECTION entries (they use `e.before`). Split the guard by kind — strokes check verts, projections check before.
- Fix multires undo not propagating across levels: `undo.cpp apply()` was branching on `targets_base` (storage type) instead of `entry.level vs current_level` (view relationship), writing wrong vertex indices into the live mesh on cross-level undos. Restructured to a three-way branch: `entry.level < cur` → signal cascade; `entry.level == cur` → partial in-place recompute; `entry.level > cur` → no mesh update.
- Fix undo history wiped on every level switch: `undo_stack.clear()` was called inside the post-lock D/Shift+D handler, so any strokes from prior levels were gone before you could undo them. Removed the clear; pre-lock clear (at mesh init) retained.
- Fix mirror map lost after undo/redo cascade: `cascade_to_level` uses `out = std::move(m)` which clears `mirror_x_map`. Added `mesh.build_mirror_x_map()` after every cascade in the undo, redo, and projection paths.
- Chunk 4a — manual inverse-Loop projection (P key, post-lock, below top level): solves the inverse of Loop subdivision to rewrite the current level's cage positions from the high-level sculpt truth, then rebuilds all disp layers above so forward cascade exactly reconstructs the original surface. Entire operation is a single atomic undo entry. Reports timing and (with `CHISEL_DEBUG_MULTIRES`) max reconstruction error. Typical performance: L5→L4 ~9ms, L6→L4 ~28ms, reconstruction error ≤3e-7 at L7.
- Add `CHISEL_DEBUG_MULTIRES` CMake option: enables post-projection reconstruction check printed to stdout.
- Add undo-trace debug prints: after stroke commit, level switch, project, undo, and redo — logs stack depth and top entry fields to stdout.

## 2026-04-18 (session 2)

- Replace UV sphere with icosahedron-based subdivision pipeline. `icosahedron()` produces the canonical 12-vertex / 20-triangle base mesh. `loop_subdivide()` is a pure function implementing Loop subdivision with Warren's simplified weights — interior edge midpoints use the 3/8 + 1/8 stencil, original interior vertices use β = 3/16 (valence 3) or β = 3/(8n) (valence > 3), boundary edges and vertices handled for future OBJ import. `icosphere(n)` chains these: subdivide n times, normalizing to the unit sphere after each pass so topology is Loop's and shape is spherical. Scrollwheel pre-lock cycles subdivision level 0–7 (rebuilds fresh each step); post-lock reverts to camera zoom. Default startup level is 4 (~5k tris, uniform distribution, no pole singularities). `Subdiv level: N` shown in overlay, frozen after first stroke. UV sphere function and all associated state (`sphere_subdivisions`, `generate_uv_sphere`) removed.

## 2026-04-18

- Fix mirror-seam jaggies. Two bugs in `back_project`: (1) seam vertices (mirror partner == self) were receiving their full forward-pass delta including the x component, which drifts them off the x=0 plane and breaks symmetry over the course of a stroke — x is now clamped to 0 for seam verts; (2) the pair-apply logic is now explicit and atomic: each vertex accumulates its own delta plus the mirrored copy of its partner's delta (`i += delta_i + T(delta_mi)`, `mi += delta_mi + T(delta_i)`), so overlap bands where the brush straddles the seam form the expected connected sideways-8 shape instead of two discrete lobes. Dedupe via a new `bp_done` bitset so each pair is processed once and `dirty_verts_out` stays unique.

- Fix inverted triangle winding in UV sphere: top cap, body quads, and bottom cap all had reversed winding, causing face normals to point inward. Cascaded into `recompute_normals()` producing inverted area-weighted normals, which the matcap shader was silently compensating for with a sign flip on `n.y`. The brush had a `dot(view_dir) > 0` guard that fired inconsistently near silhouettes — causing the starburst chaos band where neighboring pixels pushed shared vertices in opposite directions. All three fixes land together: winding corrected in `sphere.cpp`, compensating sign removed from `renderer.cpp`, dead guard removed from `brush.cpp`.

- Switch camera to orthographic projection: extent derived from distance × tan(fov/2) so visible scene size matches what perspective showed at the orbit target; zoom (distance) and pan still work as before.
- Set default camera front view (pitch=0) to align with F1 snap view.

## 2026-04-16

- Snap views: F1 = front, F2 = side (+X toward camera), F3 = top. Each
  reframes to the mesh center at the current bounding-sphere distance.
- Cursor sticks to mesh at grazing angles: visual center is now the centroid
  of mesh pixels in the brush circle, not the mouse position. Near silhouettes
  the cursor shifts toward the remaining surface contact area so the ring sits
  flat on the mesh instead of lifting off. Off-model falls back to mouse pos.
- Brush shadow: soft filled disc drawn in screen space under the tilted 3D
  ring, showing the actual screen-space bite area. Tinted with the cursor
  color, alpha-faded toward the center and rim so it reads as a halo rather
  than a puck. When the ring is face-on they coincide; when tilted, the
  shadow reveals how much the ring has drifted from the true sculpt region.
- on_model now reflects brush-region overlap, not just the center pixel —
  so clicks in the magnetically-tilted zone past the silhouette trigger
  sculpt (not orbit) and actually bite the triangles the cursor visually
  covers.
- Cursor "magnetism" near silhouettes: cursor tilt is now sampled from any
  brush-region pixel that hits the mesh (no longer gated on the center pixel
  being on-model), and the normal is LERPed per-frame (rate 0.35). As the
  cursor slides past the edge of the form, the remaining on-model pixels
  bias the averaged normal so the cursor glides along the silhouette before
  flattening to face-camera. LERP is bypassed during camera motion so orbit
  stays snappy.
- Cursor is now a pseudo-3D ring: geometry is a triangle-strip ring in the
  plane perpendicular to the sampled surface normal, projected through the
  camera basis. Front half (toward the user) renders brighter and thicker;
  back half is dimmer, thinner, slightly transparent. Hardness inner-ring
  gets the same treatment. Depth cue really sells the surface contact.

## 2026-04-15

- Cursor now tilts to the average surface normal under the brush circle
  (was: frozen to view direction when on-model). Samples the FBO triid buffer
  over the brush region and averages mesh world-space vertex normals. Hover
  cache is invalidated on camera move, stroke end, undo/redo, polycount
  change — so the full-screen readback only fires when things actually
  changed. During an active stroke, the brush's own cached_triid is reused
  for free. During camera motion, falls back to the view direction.
- Undo/redo (Ctrl+Z / Ctrl+Shift+Z): per-stroke delta entries with a 1 GB
  byte budget — oldest evicted first, but the most recent stroke is always
  kept even if it blows the budget alone. Snapshot-on-first-touch during
  back-projection (piggybacks on the brush's existing dirty tracking — zero
  overhead on untouched verts). Apply path reuses `recompute_normals_partial`
  + `update_mesh_partial`, so undo is as cheap as a stroke. Stack clears on
  polycount change.
- Polycount cap raised from 512 to 1024 subdivisions (~4.2M tris), with
  725 as a clean intermediate step in the scroll-doubling sequence.
- Brush cursor line thickened (width 2.5) for visibility.
- Brush cursor color now peaks bright orange at mid hardness, between
  the pale lime (soft) and bluish purple (hard) endpoints.
- Brush system refactor: shared region walker consolidates boilerplate
  across brushes; move brush is the grab-as-mask variant.
