# Lua scripts of a game

A node of a level, and the level itself, can name a script: a `.lua` file among the game's assets (`"script": "scripts/player.lua"` in the level's file; the Script section in the editor). CGERunner runs it. The language is Lua 5.5; the names are Godot's in camel case, so that a GDScript file can be ported line by line.

```lua
-- scripts/player.lua
export = { normal_speed = 3.0, sensitivity = 0.003 }

function ready(self)
  self.head = self:get("Head")
  Input.setMouseMode("captured")
end

function physicsProcess(self, dt)
  local dir = Input.getVector("left", "right", "forward", "back")
  self:translate(Vec3(dir.x, 0, dir.y)*self.normal_speed*dt)
end

function input(self, event)
  if event.type == "mouseMotion" then
    self:rotateY(-event.relative.x*self.sensitivity)
    self.head:rotateX(-event.relative.y*self.sensitivity)
  end
end
```

## How a script runs

The file is run once for each node that names it, each time with globals of its own: two nodes with the same script don't share them. Then these functions are called, if the file defines them:

| Function | When |
|---|---|
| `ready(self)` | the level starts; children before their parents, the level's script last |
| `process(self, dt)` | every frame |
| `physicsProcess(self, dt)` | every physics step (`physicsRate` in `project.json`), `dt` is always the same |
| `input(self, event)` | a key, a mouse button or the mouse, before the frame's steps |
| `unhandledInput(self, event)` | the same, unless a script called `event:setHandled()` |
| `unhandledKeyInput(self, event)` | the same, keys only |

`self` is the node (or the level). Anything can be stored in it (`self.health = 3`), and other scripts see it: `self:get("../Door").open`.

**Errors** name the file and the line. A function that fails is reported once and not called for that node any more; the game goes on.

**Exported values:** the global table `export` lists values with their defaults. A property of the same name on the node (the editor's Properties section) replaces the default, read as the default's type. Both are read as `self.name`.

**Modules:** `require("lib.items")` runs `lib/items.lua` of the assets once and returns what it returns. A module lives until the game ends, so what it holds stays from level to level.

## Nodes

Properties (read and write, but for `objectType`):

| Property | |
|---|---|
| `name` | |
| `position`, `rotation`, `rotationDegrees`, `scale` | in the parent's space; `rotation` in radians, around y, then x, then z, as in Godot |
| `basis`, `transform` | the same as one value |
| `globalPosition`, `globalRotation`, `globalBasis`, `globalTransform` | in the level's space |
| `objectType` | the type of a game object |

A vector read from a node belongs to it: `self.position.x = 3` moves the node. Kept in a field (`self.start = self.position`) it is a copy; for a copy in a local variable, write `Vec3(self.position)`.

| Function | |
|---|---|
| `get(path)`, `has(path)` | the node at a path: `"Head/Camera"`, `"../Door"`, `"/Player"` from the top. `get` fails if there is none |
| `find(name)` | the first node of that name below, or nil |
| `findObjects(type)` | the level's game objects of a type (only `level`) |
| `getParent()`, `getChildren()` | the parent of a node at the top is the level, the level's is nil |
| `rotateX(angle)`, `rotateY`, `rotateZ`, `rotate(axis, angle)` | in the parent's space, in radians |
| `rotateObjectLocal(axis, angle)` | in the node's own |
| `translate(v)`, `globalTranslate(v)` | along the node's own axes, along the level's |
| `lookAt(point [, up])` | turns the node's -z axis to a point of the level |
| `toLocal(point)`, `toGlobal(point)` | |
| `instantiate(file)` | adds a level (`.json`) or a model below the node, starts its scripts and returns it |
| `addNode(name)`, `duplicate()` | |
| `setScript(file)` | gives a node without a script one |
| `queueFree()` | removes the node and what is below it at the end of the step |
| `connect(signal, function)`, `disconnect(signal, function)`, `emit(signal, ...)` | signals are any names; a connection ends with either node |

`level` is the level: it has these functions where they make sense, and its own script's `self` is the same. `isInstanceValid(node)` is false once the node was removed. The nodes inside a model can be read and moved, but nothing can be added to them.

## Values

- `Vec2(x, y)`, `Vec3(x, y, z)`: `+ - * /` with each other or a number, `==`; `length()`, `lengthSquared()`, `normalized()`, `dot(b)`, `cross(b)`, `distanceTo(b)`, `directionTo(b)`, `angleTo(b)`, `lerp(b, t)`, `moveToward(b, step)`, `rotated(axis, angle)` (`Vec2`: `rotated(angle)`), `isEqualApprox(b)`.
- `Basis()`, `Basis(axis, angle)`, `Basis(x, y, z)`, `Basis.fromEuler(v)`, `Basis.lookingAt(direction [, up])`: `*` with a vector or a basis, `x`, `y`, `z`; `inverse()`, `orthonormalized()`, `getEuler()`, `getScale()`.
- `Transform()`, `Transform(basis, origin)`: `*` with a point or a transform, `basis`, `origin`; `inverse()`.
- `math.clamp(v, low, high)`, `math.lerp(a, b, t)`, `math.moveToward(a, b, step)` besides Lua's own.

A basis or transform is only replaced as a whole.

## Input

The actions are the project's (`input` in `project.json`) and, unless it has its own, `ui_accept`, `ui_select`, `ui_cancel`, `ui_left`, `ui_right`, `ui_up` and `ui_down`. An unknown action is an error.

- `Input.isActionPressed(action)`, `isActionJustPressed(action)`, `isActionJustReleased(action)`
- `Input.getAxis(negative, positive)`, `Input.getVector(left, right, up, down)` (at most of length 1)
- `Input.isKeyPressed(key)` by what is printed on the key, `isPhysicalKeyPressed(key)` by its place on a US keyboard, `isMouseButtonPressed(button)` (`"Left"`, `"Right"`, `"Middle"`)
- `Input.getMousePosition()`, `Input.setMouseMode(mode)`, `Input.getMouseMode()`: `"visible"`, `"hidden"` or `"captured"` (hidden and kept in the window; only `event.relative` tells how it moves). A browser captures the mouse only after a click or a key, and frees it with Escape until the next click.

An event has `type`: `"key"` (`key`, `physicalKey`, `pressed`, `echo` for a held key's repetition), `"mouseButton"` (`button`, also `"WheelUp"` and `"WheelDown"`, `pressed`, `position`) or `"mouseMotion"` (`position`, `relative`), in pixels of the game's picture (see `Game.getViewSize`). `event:isAction(action)`, `isActionPressed(action)`, `isActionReleased(action)`, `setHandled()`.

Gamepads aren't read yet.

## Physics

A node becomes part of the physics in the Physics section of the editor's inspector: with a **body** (what it does) and a **collider** (its shape). A collider belongs to the nearest body at or above its node; without one it is a wall that stays where it is. The gravity is `gravity` in `project.json`.

In a physics step, moved nodes take their bodies along first; then the scripts' `physicsProcess` runs; then rigid bodies move and areas are checked. So move bodies in `physicsProcess`.

**Character bodies** are moved by their script, and slide along what they hit:

```lua
function physicsProcess(self, dt)
  if not self:isOnFloor() then
    self.velocity = self.velocity+self:getGravity()*dt
  elseif Input.isActionJustPressed("jump") then
    self.velocity.y = 4
  end
  local dir = Input.getVector("left", "right", "forward", "back")
  self.velocity.x, self.velocity.z = dir.x*3, dir.y*3
  self:moveAndSlide()
end
```

| | |
|---|---|
| `velocity` | per second, in the level's space; `moveAndSlide` takes away what a hit stopped |
| `moveAndSlide()` | moves it for one step; true if it touched something |
| `isOnFloor()`, `isOnWall()`, `isOnCeiling()` | after the last `moveAndSlide` |
| `getFloorNormal()`, `getWallNormal()` | |
| `getSlideCollisions()` | a list of what it touched: `position`, `normal` and `collider` (the body's node) |

**Rigid bodies** move by themselves:

| | |
|---|---|
| `linearVelocity`, `angularVelocity` | per second, in the level's space |
| `applyImpulse(v [, offset])` | a push, once. `offset` is from the node's position, along the level's axes; without it the push goes through the centre of mass and doesn't turn the body |
| `applyForce(v [, offset])` | the same for a force, for this step: call it in every step it lasts |

**Areas** tell which characters, rigid and other bodies are in them: `getOverlappingBodies()`, and the signals `bodyEntered` and `bodyExited` with the body's node (`self:connect("bodyEntered", function(body) ... end)`). A body that is removed leaves without a signal.

These functions fail on a node with another body. A `velocity` stored in a node that isn't a character is a field like any other.

- `getGravity()`: the level's gravity, a `Vec3`, from any node
- `Physics.intersectRay(from, to [, {exclude = {nodes}, mask = bits}])`: the first body between two points of the level, as a table with `position`, `normal` and `collider`, or nil. Areas aren't hit.

A body's kind, its collider and its other settings can't be changed by a script yet.

## Sounds of nodes

A node gets a sound in the Sound section of the editor's inspector: a WAV, Ogg Vorbis, MP3 or FLAC file. **In space**, it is heard from the node's place by the level's start camera: quieter and duller far away, and from its side. Else it is the same everywhere (music, the interface's sounds). A node plays its sound once at a time.

```lua
function ready(self)
  self:get("Steps"):connect("finished", function() print("done") end)
end

function physicsProcess(self, dt)
  local steps = self:get("Steps")
  if self:isOnFloor() and not steps.playing then
    steps.pitchScale = 0.9+math.random()*0.2
    steps:play()
  end
end
```

| | |
|---|---|
| `play([from])` | plays it, from a time in seconds; from there again if it plays |
| `stop()`, `seek(seconds)`, `getPlaybackPosition()` | |
| `playing` | also true while it is paused; can be set |
| `streamPaused` | stops it where it is |
| `volumeDb` | decibels: 0 as the file is, -6 half of it |
| `pitchScale` | a factor of speed and pitch |
| `stream` | its file; another one stops it |
| `autoplay` | it starts by itself, with the level or when its node is added |
| `unitSize`, `maxDistance`, `maxDb`, `panningStrength` | in space: the distance at which it has its volume, the one from which on it isn't heard (0: none), the most it gets near by, how much it comes from its side |

The signal `finished` comes when a sound ends by itself: not after `stop()`, and never from one that loops. A sound's length runs by the game's time. The properties and functions exist only on nodes whose sound has a file; a `playing` stored in another node is a field like any other. A sound goes with its node and with the level. A script can't give a sound to a node without one: instantiate a level file with such a node.

## The rest

- `Timer.after(seconds, function)`, `Timer.every(seconds, function)`: a timer with `stop()`; it ends with its node.
- Sounds without a node: `Sound.play(file [, volume [, pitch]])`, `Sound.playMusic(file [, loop [, fade]])`, `Sound.stopMusic([fade])`
- `Game.changeLevel(file)`, `Game.reloadLevel()` (both at the end of the frame), `Game.getLevel()`, `Game.getTime()` (seconds since the level's start), `Game.quit()`
- `Game.getViewSize()`: the picture's size as the mouse's places have it, a `Vec2`. With a stretch mode in `project.json` it is the base size, or wider or higher than it; else the window's size
- `print(...)` and `warn(...)` go to the editor's Console window. `os.exit`, `dofile` and `loadfile` don't exist.
