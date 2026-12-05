# Gameplay: interaction inspection and event graphs

Tomb Raider: Underworld's own level logic is SCMD bytecode in the unit DRMs (intro scripts). The editor shows that
logic read-only, and adds **authored event graphs**: an extension layer the editor stores in the project and runs on
top of the original scripts. Authored graphs are not part of the game data and never written into it.

## Interaction panel

**Window > Interaction** (right dock). For the selected placed instance it shows, read from the running engine:

| Section | What |
|---|---|
| Script object | kind (trigger volume / plane, switch, door, scripted), state and time in it, Lara inside / first entry (triggers), hidden / dead / mover / born, engagement, joint, anim graph state, instances a volume holds |
| Script type | the type chain (most derived first; native base names such as `triggervolumebase`) and every vtable slot the script implements: the function (own or inherited), its argument count, the instances it names (`functionTargets`), and what the engine knows the slot to be (OnIn, OnOut, OnFirstIn, OnMessage, switch used, ...) |
| Names / calls | everything the instance names: vtable function targets, legacy links, `instanceref` members, a volume's watch list, the receptacle a portable sits in, the host it rides, and the virtual calls **observed** while the world ticked |
| Named by | the same in reverse: every object that names or called this one |
| Message channels | the `messagechannel` members it holds (name and channel id) and the other objects on the same channel (they hear its messages through OnMessage, vt 0) |
| Script events | the engine's script events touching it (Enter, FirstIn, In, Out, Cross, Use, Activate, ...) as they happen in Play / Simulate |

Clicking an instance selects it (Shift+click also focuses the camera). **Shape** draws the trigger volume's or plane's
shape in the viewport; **Wiring lines** draws lines to what it names (orange) and from what names it (pink).

## Event Graph panel: level wiring

**Window > Event Graph**, tab **Level wiring**: a node graph of the real wiring of the loaded units — one node per
script object or named instance, one edge per relation listed above (orange: vtable calls, light blue: instanceref,
green: watch / attach, dashed red: observed calls). Columns follow the call depth from objects nothing names. Filter by
unit or name, show only the selection's neighbours, toggle edge kinds. Clicking a node selects the instance;
double-clicking focuses the camera on it. The view is read only: the original logic is edited nowhere.

## Event Graph panel: authored graphs

Tab **Authored**: the project's graph of a unit. Right-click the canvas to add a node, drag nodes to move them, drag
from an output pin to an input pin to link, click a link and press Delete to remove it. The side bar edits the selected
node's parameters (instance parameters take the selected instance with **From selection**; a new node's instance
parameters start as the current selection). Every change is one undo step (Edit > Undo, the History panel). Editing is
off while playing.

### Execution

The graph of a unit runs while that unit is loaded, in **Play** and **Simulate** (the Edit world does not tick), inside
the fixed 60 Hz tick right after the original scripts' tick: it sees that tick's script events and state, and is
deterministic (it counts ticks, never wall time). A *session* starts on the first tick of a play, after a restore or a
level reload: flags, counters, once gates, timers and pending delays are cleared then. While it runs, each node shows
how often it ran (`x3`) and glows for half a second after running; the side bar lists the runtime trace.

Flows: exec pins carry control (`in` → `out`); conditions branch to `true` / `false`; condition and logic-gate nodes also
give a bool `value` that **And / Or / Not** read through their `a` / `b` inputs (an unlinked input is false). A flow
stops after 4096 node runs in one tick (a loop), logged.

| Node | Category | Parameters | Does |
|---|---|---|---|
| On Enter / On Exit / On First In | Event | trigger uid | the trigger volume's Enter / Out / FirstIn event: Lara entered / left / entered for the first time |
| On Use | Event | switch uid | Lara used the switch |
| On Tick | Event | every N ticks | every N ticks of the session (60 = 1 s) |
| On Level Start | Event | | the first tick the unit is loaded in a session |
| Compare | Condition | value, op, number (counter name / instance) | Lara's health or position, the session ticks, a counter or an object's script state against a number |
| Flag | Condition | name | a flag set by Set Flag |
| Lara State | Condition | state | Lara's player state (`idle`, `run`, `hang`, `swimunder`, ...: the engine's state names) |
| Inside | Condition | trigger uid | Lara is inside the trigger volume this tick |
| And / Or / Not | Logic | | bool gates over condition values |
| Delay | Logic | ticks | continues the flow N ticks later |
| Sequence | Logic | | outputs 0..3 in order |
| Once | Logic | | lets the first flow through per session; `reset` opens it again |
| Call Script | Action | uid, vt, arguments | runs the instance script's vtable slot (as an engine callback, at the start of the next tick) |
| Send Message | Action | channel, id, payload | posts to a message channel by name: every script on it hears it in OnMessage (next tick) |
| Birth | Action | uid | introduces a dormant intro (as the scripts' instanceref Birth) |
| Set Hidden | Action | uid, hidden | the instance's draw flag |
| Play Sound | Action | DTP id | a 2D sound from generalbank by DTP id (as the menus play theirs) |
| Start Effect | Action | object, definition, at uid | particle definition N of an object's effects at an instance (0 = Lara) |
| Move Instance | Action | uid, offset | displaces the script object from its placement (its body transform: drawn there; the intro is not edited) |
| Play Lara Clip | Action | clip name, mirror | Lara plays a clip of her animation library once (a clip the project edited or added in the Animation panel too), then stands idle |
| Camera Shake | Action | shake id, seconds | a camera shake by its DTP id |
| Print | Action | text | writes `graph: <unit>: <text>` to the log |
| Set Flag / Add To Counter | Action | name, value | session variables shared by every graph |

Actions that cannot act (an unknown instance, no sound host, effects off, an unknown shake) do nothing else, log the
reason and continue their flow.

### File format

`levels/<unit>.graph.json` in the project, next to the unit's override document (`formats::loadOverrides` skips graph
files). The engine's schema, `engine/src/game/EventGraph.hpp`:

```json
{"schema": "ou-event-graph", "version": 1, "unit": "l2_cliffclimb",
 "nodes": [{"id": 1, "type": "event.enter", "pos": [0, 0], "params": {"uid": 3852}},
           {"id": 2, "type": "action.hide", "pos": [260, 0], "params": {"uid": 3829, "hidden": true}, "comment": "..."}],
 "links": [{"from": [1, "out"], "to": [2, "in"]}]}
```

Node ids are positive and unique per graph; absent parameters take their defaults. A graph that does not validate
(unknown types or parameters, wrong parameter types, links between incompatible pins, a second link into a bool input)
is refused when edited, saved or opened. Saves are atomic (the previous file kept as `.bak`); autosaves and crash
recovery cover graphs as they cover override documents. A newer `version` than the editor reads is refused.

### Limits

* Graphs run only in the editor (Play / Simulate); `ou-game` does not load projects.
* Graph state (flags, counters, delays) is not part of game saves; a restore or reload starts a new session.
* Script events are those the engine models: Enter / Out / FirstIn are Lara's (other movers inside a volume are its
  `holds`, not events).
