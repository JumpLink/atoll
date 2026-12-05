-- VibeOS: an app's call on the car or the headset, as on Android (61-vibeos-call-routing.conf).
--
-- An app is in a call when it plays a stream with media.role "Communication" (PulseAudio's "phone" arrives as that)
-- AND records at the same time, as for the POCO's earpiece (communication-profile.lua, which stays the POCO's own
-- until its image ships this file). The role alone is not a call: the dialer rings and plays its keypad tones with
-- it. Recording alone is not either: Dictate listens while the user types, and a recording stays on the phone's
-- microphone (the assistant's, Vibe's, is below). A client the rules of vibeos.call-routing.rules give vibeos.call.record-and-play is in a call when it
-- plays and records at once, with no role: Waydroid's audio service, through which every Android app plays and
-- records with one stream each way and never says which is a call.
--
-- While an app is in a call and a Bluetooth device with a hands-free profile is connected (the last one connected,
-- Android's "active device"), the call's capture is linked to the device's loopback source and its playback to the
-- device's sink. WirePlumber's own autoswitch (autoswitch-bluetooth-profile.lua) then gives the device its
-- hands-free profile, PipeWire opens the link's audio and tells the car a call is on (its "dummy call"), and when
-- the capture goes the device has its media profile back. What else plays meanwhile goes where the default sink
-- is: into the call, as on Android.
--
-- A call an app keeps on the phone stays on it: a stream of the app with vibeos.call.route "phone" (the app's
-- Earpiece or Speaker, picked by the user) has the call's streams on the best sink and source that are not
-- Bluetooth, whatever the default is. Never anything stored: the targets are chosen while linking (select-target),
-- not written into the default metadata, which WirePlumber would remember for the app's next stream.
--
-- Modem calls are not here: their audio never passes through PipeWire's streams (exynos-callaudio-bt bridges them).
--
-- One journal line (notice, which WirePlumber logs by default) each time a call goes to a hands-free device or
-- comes back, with no names and no addresses.
--
-- The assistant, Vibe, on the car or the headset as Android's assistant is: its streams say media.role "Assistant",
-- both ways (Dictate's typing says none and stays on the phone's microphone). While a hands-free device is connected
-- and no call is on, Vibe's capture is linked to the device's loopback source, so the device goes to its hands-free
-- profile as for a call (autoswitch) and Vibe hears through the car's microphone, and its playback to the device's
-- sink, so its answer is in the car's speakers. Through a conversation Vibe keeps a capture of its own open, which
-- says vibeos.voice.hold: it holds the hands-free link from the first word to the last answer (between two turns no
-- other capture does, and autoswitch would give the device its media profile back), and it is linked to the
-- hands-free device only: with none, or in a call, it fails at once (as a stream WirePlumber finds no target for),
-- never on the phone's microphone and never left waiting. When Vibe is done the device has its media profile back
-- (autoswitch, a few seconds after the last capture). A call wins: while one is on (an app's, or the modem's, whose
-- bridge records with the Communication role), Vibe is kept on the phone's own microphone and speaker. One journal
-- line when Vibe goes to the hands-free device and when it comes back.
--
-- Directions, Navi's (media.role "Navigation"), go to the hands-free device's sink while it is connected and no call
-- is on: its media sink when it has its media profile (A2DP), its hands-free sink when that is all it has (a car with
-- HFP only), whatever the default sink is meanwhile. Other sounds are made quieter under them (ducking.lua).

cutils = require ("common-utils")
lutils = require ("linking-utils")
log = Log.open_topic ("s-vibeos-calls")

local ROLES = { communication = true, phone = true }
local VOICE_ROLE = "assistant"          -- Vibe's, both ways
local DIRECTIONS_ROLE = "navigation"    -- Navi's spoken directions
local rules = Conf.get_section_as_json ("vibeos.call-routing.rules", Json.Array {})

-- the object managers are the script's globals: a local one that no function kept uses is collected once the script
-- has run, and its signals stop (the loopback one was)
calls_clients_om = ObjectManager {
  Interest {
    type = "client",
  }
}

calls_streams_om = ObjectManager {
  Interest {
    type = "node",
    Constraint { "media.class", "matches", "Stream/*" },
  }
}

-- a hands-free device's loopback source: it is there as long as the device is connected with a hands-free profile
-- (create-loopback-node.lua, with autoswitch on)
calls_loopbacks_om = ObjectManager {
  Interest {
    type = "node",
    Constraint { "bluez5.loopback", "=", "true", type = "pw" },
    Constraint { "media.class", "=", "Audio/Source" },
  }
}

local connected = {}         -- device.id of each loopback source, the last one connected last
local routes = {}            -- app -> "car" or "phone": the apps in a call
local on_car = false         -- a call is on a hands-free device (for the journal)
local call_on = false        -- a call is on, anywhere: an app's, or the modem's bridge recording
local voice_car = false      -- the assistant is on a hands-free device (for the journal)
local last_car = nil         -- the hands-free device the routes were last made for

local function role_of (props)
  local role = props ["media.role"]
  return role and role:lower () or nil
end

-- the app a client is, the same for the clients of one app (one plays over PulseAudio, one records over PipeWire):
-- its sandbox's app id, else its process id
local function client_app (client)
  local props = client.properties
  local app_id = props ["pipewire.access.portal.app_id"]
  if app_id ~= nil and app_id ~= "" then
    return app_id
  end
  local pid = props ["application.process.id"]
  return pid and ((props ["application.process.host"] or "") .. " process " .. pid) or nil
end

local function client_of (node)
  local id = tonumber (node.properties ["client.id"])
  if not id then
    return nil
  end
  return calls_clients_om:lookup { Constraint { "bound-id", "=", id, type = "gobject" } }
end

local function record_and_play (client)
  local props = client.properties
  local p = JsonUtils.match_rules_update_properties (rules, {
    ["application.name"] = props ["application.name"],
    ["application.process.binary"] = props ["application.process.binary"],
    ["application.process.host"] = props ["application.process.host"],
    ["pipewire.access.portal.app_id"] = props ["pipewire.access.portal.app_id"],
  })
  local v = p ["vibeos.call.record-and-play"]
  return v == true or (type (v) == "string" and cutils.parseBool (v))
end

-- the apps in a call now: app -> "car" (the default for a call) or "phone" (the app keeps it on the phone)
local function calls ()
  local plays, plays_role, records, keep, by_role = {}, {}, {}, {}, {}
  local talking, voice = false, false
  for node in calls_streams_om:iterate () do
    local props = node.properties
    local class = props ["media.class"] or ""
    -- the loopback's own capture, filters' streams and level meters are no app's
    if not class:find ("/Internal$") and props ["bluez5.loopback"] ~= "true" and props ["node.link-group"] == nil and
        not cutils.parseBool (props ["stream.monitor"]) then
      local client = client_of (node)
      local app = client and client_app (client)
      if app and class:find ("^Stream/Output/Audio") then
        plays [app] = client
        local role = props ["media.role"]
        if role and ROLES [role:lower ()] then
          plays_role [app] = true
        end
      elseif app and class:find ("^Stream/Input/Audio") then
        records [app] = true
      end
      local role = role_of (props)
      -- a call's capture on its own (the modem's bridge holds the car's microphone so) is a call too
      if role and ROLES [role] and class:find ("^Stream/Input/Audio") then
        talking = true
      end
      if role == VOICE_ROLE then
        voice = true
      end
      if app and props ["vibeos.call.route"] == "phone" then
        keep [app] = true
      end
    end
  end
  local now = {}
  for app, client in pairs (plays) do
    if records [app] and (plays_role [app] or record_and_play (client)) then
      now [app] = keep [app] and "phone" or "car"
    end
  end
  return now, talking or next (now) ~= nil, voice
end

local function same (a, b)
  for k, v in pairs (a) do
    if b [k] ~= v then return false end
  end
  for k in pairs (b) do
    if a [k] == nil then return false end
  end
  return true
end

local function car ()
  return connected [#connected]
end

local function reroute ()
  local now, talking, voice = calls ()
  for app, route in pairs (now) do
    log:debug (string.format ("in a call: %s, %s", app, route))
  end
  log:debug (string.format ("hands-free devices connected: %d, a call on: %s, the assistant: %s", #connected,
                            tostring (talking), tostring (voice)))
  local car_now = false
  if car () then
    for _, route in pairs (now) do
      car_now = car_now or route == "car"
    end
  end
  local voice_now = voice and not talking and car () ~= nil
  if same (now, routes) and car_now == on_car and talking == call_on and voice_now == voice_car and
      car () == last_car then
    return
  end
  routes = now
  call_on = talking
  last_car = car ()
  if car_now ~= on_car then
    on_car = car_now
    log:notice (car_now and "vibeos: call audio: a call on the hands-free device" or
                "vibeos: call audio: no call on the hands-free device any more")
  end
  if voice_now ~= voice_car then
    voice_car = voice_now
    log:notice (voice_now and "vibeos: assistant audio: the assistant on the hands-free device" or
                "vibeos: assistant audio: the assistant off the hands-free device")
  end
  local source = Plugin.find ("standard-event-source")
  if source then
    source:call ("schedule-rescan", "linking")
  end
end

-- looked at once the streams have settled: pulsesink makes a short-lived stream before the one it plays on, and an
-- app's Speaker button replaces its stream
local generation = 0
local function settle ()
  generation = generation + 1
  local mine = generation
  Core.timeout_add (300, function ()
    if mine == generation then
      reroute ()
    end
    return false
  end)
end

calls_clients_om:connect ("object-added", function () settle () end)
calls_streams_om:connect ("object-added", function () settle () end)
calls_streams_om:connect ("object-removed", function () settle () end)

calls_loopbacks_om:connect ("object-added", function (_, node)
  local dev = node.properties ["device.id"]
  log:debug (node, "a hands-free device's loopback source: device " .. tostring (dev))
  if dev then
    table.insert (connected, dev)
    settle ()
  end
end)
calls_loopbacks_om:connect ("object-removed", function (_, node)
  local dev = node.properties ["device.id"]
  for i = #connected, 1, -1 do
    if connected [i] == dev then
      table.remove (connected, i)
    end
  end
  settle ()
end)

-- where a stream goes, and why: "car" (the hands-free device), "phone" (the phone's own, never Bluetooth) or nil (as
-- WirePlumber links it); "call", "voice" (the assistant's) or "directions"
local function route_of (si)
  local node = si:get_associated_proxy ("node")
  if not node then
    return nil
  end
  local client = client_of (node)
  local app = client and client_app (client)
  if app and routes [app] then
    return routes [app], "call"
  end
  local props = node.properties
  local role = role_of (props)
  if role == VOICE_ROLE then
    if call_on then
      return "phone", "voice"
    end
    return car () and "car" or nil, "voice"
  end
  if role == DIRECTIONS_ROLE and (props ["media.class"] or ""):find ("^Stream/Output/Audio") then
    return (car () and not call_on) and "car" or nil, "directions"
  end
  return nil
end

-- the assistant's capture that only holds the hands-free link through a conversation: linked to the device, or failed
local function holds (si_props)
  return cutils.parseBool (si_props ["vibeos.voice.hold"])
end

local function bluetooth (props)
  return props ["device.api"] == "bluez5" or props ["bluez5.loopback"] == "true"
end

-- the device's own node for this stream: its loopback source for a capture, its sink for a playback
local function car_target (om, si_props)
  local dev = car ()
  if not dev then
    return nil
  end
  local capture = cutils.getTargetDirection (si_props) == "output"
  for target in om:iterate { type = "SiLinkable" } do
    local p = target.properties
    if p ["device.id"] == dev and p ["item.node.direction"] == cutils.getTargetDirection (si_props) then
      if capture and p ["bluez5.loopback"] == "true" and p ["media.class"] == "Audio/Source" then
        return target
      elseif not capture and p ["device.api"] == "bluez5" and p ["media.class"] == "Audio/Sink" then
        return target
      end
    end
  end
  return nil
end

-- the phone's own sink or source: the best one that is no Bluetooth device's and no filter's
local function phone_target (om, si_props)
  local class = cutils.getTargetDirection (si_props) == "output" and "Audio/Source" or "Audio/Sink"
  local best, best_priority = nil, nil
  for target in om:iterate { type = "SiLinkable" } do
    local p = target.properties
    local priority = tonumber (p ["priority.session"]) or 0
    if p ["media.class"] == class and not bluetooth (p) and p ["node.link-group"] == nil and
        (best == nil or priority > best_priority) then
      best, best_priority = target, priority
    end
  end
  return best
end

local function pick (event, target, why)
  local _, _, si, si_props, si_flags = lutils:unwrap_select_target_event (event)
  if target and lutils.canLink (si_props, target) then
    local passthrough_compatible, can_passthrough = lutils.checkPassthroughCompatibility (si, target)
    if passthrough_compatible then
      log:info (si, string.format ("... %s: %s", why, tostring (target.properties ["node.name"])))
      si_flags.can_passthrough = can_passthrough
      event:set_data ("target", target)
    end
  end
end

local WHY = {
  call = "a call, on the hands-free device",
  voice = "the assistant, on the hands-free device",
  directions = "directions, on the Bluetooth device",
}

-- a call's streams, the assistant's and the directions on the hands-free device: before filters and roles (the car
-- cancels its own echo), after a target the app or the user chose for the stream (find-defined-target); the
-- assistant's hold, never linked anywhere else, fails while there is no hands-free device for it
SimpleEventHook {
  name = "linking/vibeos-call-car-target",
  after = "linking/find-defined-target",
  before = { "linking/find-filter-target", "linking/find-audio-group-target", "linking/find-media-role-target",
             "linking/find-media-role-sink-target", "linking/find-default-target", "linking/find-best-target" },
  interests = {
    EventInterest {
      Constraint { "event.type", "=", "select-target" },
    },
  },
  execute = function (event)
    local _, om, si, si_props, _, target = lutils:unwrap_select_target_event (event)
    local route, kind = route_of (si)
    if kind == "voice" and holds (si_props) and route ~= "car" then
      log:info (si, "... the assistant's hold: no hands-free device for it now, failed")
      local node = si:get_associated_proxy ("node")
      if node then
        lutils.sendClientError (event, node, -2, "no hands-free device")
      end
      event:stop_processing ()
      return
    end
    if target or route ~= "car" then
      return
    end
    pick (event, car_target (om, si_props), WHY [kind])
  end
}:register ()

-- a call the app keeps on the phone: whatever found its target, never a Bluetooth device's (the phone's filters, an
-- echo canceller, still have it when they were picked)
SimpleEventHook {
  name = "linking/vibeos-call-phone-target",
  after = { "linking/find-defined-target", "linking/find-filter-target", "linking/find-audio-group-target",
            "linking/find-media-role-target", "linking/find-media-role-sink-target",
            "linking/find-default-target", "linking/find-best-target" },
  before = { "linking/get-filter-from-target", "linking/prepare-link", "linking/vibeos-sandbox-target" },
  interests = {
    EventInterest {
      Constraint { "event.type", "=", "select-target" },
    },
  },
  execute = function (event)
    local _, om, si, si_props, _, target = lutils:unwrap_select_target_event (event)
    local route, kind = route_of (si)
    if route ~= "phone" or (target and not bluetooth (target.properties)) then
      return
    end
    event:set_data ("target", nil)
    pick (event, phone_target (om, si_props), kind == "voice" and "the assistant kept on the phone in a call" or
                                                 "a call kept on the phone")
  end
}:register ()

calls_clients_om:activate ()
calls_streams_om:activate ()
calls_loopbacks_om:activate ()
