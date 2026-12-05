-- VibeOS: other sounds made quieter under spoken directions and under the assistant, as Android ducks them
-- (61-vibeos-call-routing.conf).
--
-- While a stream with media.role "Navigation" (Navi's directions) plays, or one of the assistant's ("Assistant",
-- Vibe's, either way) runs, every other playback is turned down to DUCK of its volume, and turned back up RELEASE_MS
-- after the last of them has stopped: the music goes on under a direction (Android's "may duck"), never stops. Not
-- turned down: a call (Communication, PulseAudio's "phone"), an alarm, a notification, an accessibility reader, other
-- directions and the assistant, and what is no app's (filters, a loopback's own streams, level meters).
--
-- The level is the stream node's own volume (Props "volume"), under the one the app and the user set (its channel
-- volumes, which PulseAudio's clients see): an app's own volume control does not move. A ducked level is never
-- stored as the app's volume (node/store-stream-props skips a ducked stream's changes), so a restart never brings
-- it back turned down.

cutils = require ("common-utils")
log = Log.open_topic ("s-vibeos-duck")

local DUCK = 0.2               -- Android's ducked level
local RELEASE_MS = 700         -- after the last direction or the assistant: the gap between two of them is no swell
local OVER = { navigation = true, assistant = true }
local KEEP = { navigation = true, assistant = true, communication = true, phone = true, alarm = true,
               notification = true, event = true, accessibility = true, a11y = true, emergency = true,
               safety = true }

-- by object.serial, which PipeWire never gives twice (a bound id is given again to the next object, and a removed
-- node has none any more)
local ducked = {}              -- serial -> the volume it had: the streams turned down
local settling = {}            -- serial -> true: turned back up, its change not to be stored
local release = nil            -- the pending turn back up

-- a script's object managers are its globals (call-routing.lua says why)
duck_streams_om = ObjectManager {
  Interest {
    type = "node",
    Constraint { "media.class", "matches", "Stream/*" },
  }
}

local function role_of (props)
  local role = props ["media.role"]
  return role and role:lower () or nil
end

local function an_apps (props)
  local class = props ["media.class"] or ""
  return class:find ("Audio") ~= nil and not class:find ("/Internal$") and props ["bluez5.loopback"] ~= "true" and
      props ["node.link-group"] == nil and not cutils.parseBool (props ["stream.monitor"])
end

local function volume_of (node)
  for p in node:iterate_params ("Props") do
    local props = cutils.parseParam (p, "Props")
    if props and props.volume then
      return props.volume
    end
  end
  return 1.0
end

local function serial_of (node)
  return node.properties ["object.serial"]
end

local function set_volume (node, volume)
  node:set_param ("Props", Pod.Object { "Spa:Pod:Object:Param:Props", "Props", volume = volume })
end

-- a direction playing, or the assistant at it, now
local function over ()
  for node in duck_streams_om:iterate () do
    local props = node.properties
    if an_apps (props) and OVER [role_of (props) or ""] and node ["state"] == "running" then
      return true
    end
  end
  return false
end

local function duck ()
  for node in duck_streams_om:iterate () do
    local props = node.properties
    local id = serial_of (node)
    if id and an_apps (props) and (props ["media.class"] or ""):find ("^Stream/Output/Audio") and
        not KEEP [role_of (props) or ""] and ducked [id] == nil then
      local volume = volume_of (node)
      ducked [id] = volume
      settling [id] = nil
      log:info (node, string.format ("vibeos-duck: turned down (%s)", tostring (props ["media.role"])))
      set_volume (node, volume * DUCK)
    end
  end
end

local function unduck ()
  for id, volume in pairs (ducked) do
    local node = duck_streams_om:lookup { Constraint { "object.serial", "=", id } }
    if node then
      settling [id] = true
      log:info (node, "vibeos-duck: turned back up")
      set_volume (node, volume)
      Core.timeout_add (2000, function ()
        settling [id] = nil
        return false
      end)
    end
  end
  ducked = {}
end

local function evaluate ()
  if over () then
    if release then
      release:destroy ()
      release = nil
    end
    duck ()
  elseif next (ducked) ~= nil and not release then
    release = Core.timeout_add (RELEASE_MS, function ()
      release = nil
      if not over () then
        unduck ()
      end
      return false
    end)
  end
end

duck_streams_om:connect ("object-added", function () evaluate () end)
duck_streams_om:connect ("object-removed", function (_, node)
  local id = serial_of (node)
  if id then
    ducked [id] = nil
    settling [id] = nil
  end
  evaluate ()
end)

SimpleEventHook {
  name = "node/vibeos-duck-state",
  interests = {
    EventInterest {
      Constraint { "event.type", "=", "node-state-changed" },
      Constraint { "media.class", "matches", "Stream/*" },
    },
  },
  execute = function (event)
    evaluate ()
  end
}:register ()

-- a ducked stream's level is not the app's volume: not stored
SimpleEventHook {
  name = "node/vibeos-duck-not-stored",
  before = "node/store-stream-props",
  interests = {
    EventInterest {
      Constraint { "event.type", "=", "node-params-changed" },
      Constraint { "event.subject.param-id", "=", "Props" },
      Constraint { "media.class", "matches", "Stream/*" },
    },
  },
  execute = function (event)
    local id = serial_of (event:get_subject ())
    if id and (ducked [id] ~= nil or settling [id]) then
      event:stop_processing ()
    end
  end
}:register ()

duck_streams_om:activate ()
