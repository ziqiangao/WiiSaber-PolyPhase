--- @meta

---@class WiiMotionPlusModule
WiiMotionPlus = {}

---@param controllerIndex? integer Controller index from 1 to 4; defaults to 1.
---@return boolean available
function WiiMotionPlus.IsAvailable(controllerIndex) end

---@param controllerIndex? integer Controller index from 1 to 4; defaults to 1.
---@return boolean enabled
function WiiMotionPlus.Enable(controllerIndex) end

---@param controllerIndex? integer Controller index from 1 to 4; defaults to 1.
---@return boolean disabled
function WiiMotionPlus.Disable(controllerIndex) end

---@param controllerIndex? integer Controller index from 1 to 4; defaults to 1.
--- @return number|nil pitchDegreesPerSecond
--- @return number|nil rollDegreesPerSecond
--- @return number|nil yawDegreesPerSecond
function WiiMotionPlus.GetGyro(controllerIndex) end

---@class JsonModule
Json = {}

---Decode a JSON document into Lua values.
---Objects and arrays become tables; strings, numbers, and booleans keep their type.
---JSON null becomes nil. Invalid input returns nil and an error message.
---@param json string JSON document, up to 1 MiB and 64 levels of nesting.
---@return any value Decoded value; object keys are strings and array indices start at 1.
---@return string|nil error
function Json.Parse(json) end

---@class WiiRemoteModule
WiiRemote = {}

---Request that a Wii Remote disconnect from the console.
---@param controllerIndex? integer Remote index from 1 to 4; defaults to 1.
---@return boolean success
---@return string|nil error Present on failure; only available in Wii builds.
function WiiRemote.Disconnect(controllerIndex) end

---@class FileAccessModule
FileAccess = {}

---@return boolean supported
function FileAccess.IsSupported() end

---@return string|nil root Preferred root, or nil when no Maps folder is available.
---@return string|nil error
function FileAccess.GetMapsRoot() end

---@return string[] roots Available Maps roots, preferring SD before USB.
function FileAccess.GetAvailableRoots() end

---@param path? string Relative to the preferred Maps root, or an sd:/Maps or usb:/Maps path.
---@return string[]|nil entries
---@return string|nil error
function FileAccess.ListDirectory(path) end

---@param path string Relative to the preferred Maps root, or an sd:/Maps or usb:/Maps path.
---@return boolean|nil exists
---@return string|nil error
function FileAccess.Exists(path) end

---@param path string Relative to the preferred Maps root, or an sd:/Maps or usb:/Maps path.
---@return boolean|nil isDirectory
---@return string|nil error
function FileAccess.IsDirectory(path) end

---@param path string Relative to the preferred Maps root, or an sd:/Maps or usb:/Maps path.
---@return string|nil contents
---@return string|nil error
function FileAccess.ReadText(path) end

---@param path string Relative to the preferred Maps root, or an sd:/Maps or usb:/Maps path.
---@param contents string
---@return boolean|nil written
---@return string|nil error
function FileAccess.WriteText(path, contents) end

---@param path string Relative to the preferred Maps root, or an sd:/Maps or usb:/Maps path.
---@return boolean|nil created
---@return string|nil error
function FileAccess.CreateDirectory(path) end

---@class MapImageModule
MapImage = {}

---@param path string Relative to the preferred Maps root, or under sd:/Maps or usb:/Maps.
---@return Texture|nil texture The image is resized to a power-of-two texture if needed.
---@return string|nil error
function MapImage.LoadTexture(path) end

---@class OggPlayerModule
OggPlayer = {}

---@param path string OGG file path relative to sd:/ or starting with sd:/ or usb:/.
---@param looping? boolean Start in looping mode.
---@return boolean started
---@return string|nil error
function OggPlayer.Play(path, looping) end

---@return boolean stopped
function OggPlayer.Stop() end

---@return boolean paused
---@return string|nil error
function OggPlayer.Pause() end

---@return boolean resumed
---@return string|nil error
function OggPlayer.Resume() end

---@param seconds number Target position in seconds; decoding continues in the background.
---@return boolean started
---@return string|nil error
function OggPlayer.Seek(seconds) end

---@return number seconds Current playback position in seconds, or 0 when stopped.
function OggPlayer.GetCurrentTime() end

---@return boolean playing
function OggPlayer.IsPlaying() end

---@param volume number Volume from 0.0 to 1.0.
---@return boolean success
---@return string|nil error
function OggPlayer.SetVolume(volume) end

---@param looping boolean
---@return boolean success
---@return string|nil error
function OggPlayer.SetLooping(looping) end

---@param speed number Playback speed and pitch multiplier from 0.5 to 2.0.
---@return boolean success
---@return string|nil error
function OggPlayer.SetSpeed(speed) end

---@return number speed
function OggPlayer.GetSpeed() end

---@return string|nil error Most recent playback/decode error, if any.
function OggPlayer.GetLastError() end

---@class SceneImport
SceneImport = {}

---@param path string Path to a Unity-exported scene JSON file.
---@return boolean success
function SceneImport.Import(path) end
