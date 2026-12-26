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

An event has `type`: `"key"` (`key`, `physicalKey`, `pressed`, `echo` for a held key's repetition), `"mouseButton"` (`button`, also `"WheelUp"` and `"WheelDown"`, `pressed`, `position`) or `"mouseMotion"` (`position`, `relative`), in pixels. `event:isAction(action)`, `isActionPressed(action)`, `isActionReleased(action)`, `setHandled()`.

Gamepads aren't read yet.

## The rest

- `Timer.after(seconds, function)`, `Timer.every(seconds, function)`: a timer with `stop()`; it ends with its node.
- `Sound.play(file [, volume [, pitch]])`, `Sound.playMusic(file [, loop [, fade]])`, `Sound.stopMusic([fade])`
- `Game.changeLevel(file)`, `Game.reloadLevel()` (both at the end of the frame), `Game.getLevel()`, `Game.getTime()` (seconds since the level's start), `Game.quit()`
- `print(...)` and `warn(...)` go to the editor's Console window. `os.exit`, `dofile` and `loadfile` don't exist.

Physics (`moveAndSlide` and the like) isn't there yet.
