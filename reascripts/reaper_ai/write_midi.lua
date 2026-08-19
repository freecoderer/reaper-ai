-- reaper-ai checkpoint: mutate MIDI from a job file. Invoked by C++ run_reascript.
-- Job/result protocol is line-oriented KEY=value plus NOTE lines. Not a generic plugin.

local EXT = "reaper_ai"

local function trim(s)
  return (tostring(s or ""):gsub("^%s+", ""):gsub("%s+$", ""))
end

local function fail(result_path, message)
  local handle = io.open(result_path, "w")
  if handle then
    handle:write("ok=0\n")
    handle:write("error=" .. tostring(message or "unknown") .. "\n")
    handle:close()
  end
end

local function parse_job(path)
  local handle = io.open(path, "r")
  if not handle then
    return nil, "cannot open job file"
  end
  local job = {
    action = "replace_all",
    trackName = "Prototype Melody",
    bars = 8,
    keepBars = 0,
    assignInstrument = 1,
    notes = {},
  }
  for raw in handle:lines() do
    local line = trim(raw:gsub("\r", ""))
    if line ~= "" and line:sub(1, 1) ~= "#" then
      local start_qn, length_qn, pitch, velocity =
        line:match("^NOTE%s+([%d%.%-]+)%s+([%d%.%-]+)%s+(%-?%d+)%s+(%-?%d+)")
      if start_qn then
        job.notes[#job.notes + 1] = {
          startQn = tonumber(start_qn),
          lengthQn = tonumber(length_qn),
          pitch = tonumber(pitch),
          velocity = tonumber(velocity),
        }
      else
        local key, value = line:match("^([%w]+)=(.*)$")
        if key == "action" then
          job.action = trim(value)
        elseif key == "trackName" then
          job.trackName = value
        elseif key == "bars" then
          job.bars = tonumber(value) or job.bars
        elseif key == "keepBars" then
          job.keepBars = tonumber(value) or 0
        elseif key == "assignInstrument" then
          job.assignInstrument = tonumber(value) or 1
        end
      end
    end
  end
  handle:close()
  return job
end

local function find_track_by_name(name)
  local count = reaper.CountTracks(0)
  for index = 0, count - 1 do
    local track = reaper.GetTrack(0, index)
    if track then
      local _, track_name = reaper.GetSetMediaTrackInfo_String(track, "P_NAME", "", false)
      if track_name == name then
        return track
      end
    end
  end
  return nil
end

local function ensure_track(name)
  local track = find_track_by_name(name)
  if track then
    return track, false
  end
  reaper.InsertTrackAtIndex(reaper.CountTracks(0), true)
  track = reaper.GetTrack(0, reaper.CountTracks(0) - 1)
  reaper.GetSetMediaTrackInfo_String(track, "P_NAME", name, true)
  return track, true
end

local function take_is_midi(take)
  if not take then
    return false
  end
  if reaper.TakeIsMIDI then
    return reaper.TakeIsMIDI(take)
  end
  local source = reaper.GetMediaItemTake_Source(take)
  if not source then
    return false
  end
  local typ = reaper.GetMediaSourceType(source, "")
  return typ and typ:lower():find("midi", 1, true) ~= nil
end

local function find_midi_item(track)
  local count = reaper.CountTrackMediaItems(track)
  for index = 0, count - 1 do
    local item = reaper.GetTrackMediaItem(track, index)
    local take = item and reaper.GetActiveTake(item)
    if take_is_midi(take) then
      return item, take
    end
  end
  return nil, nil
end

local function fx_looks_like_synth(name)
  local blob = string.lower(name or "")
  return blob:find("reasynth", 1, true) ~= nil or blob:find("synth", 1, true) ~= nil
end

local function existing_synth(track)
  local count = reaper.TrackFX_GetCount(track)
  for index = 0, count - 1 do
    local _, fx_name = reaper.TrackFX_GetFXName(track, index, "")
    if fx_looks_like_synth(fx_name) then
      return fx_name, index
    end
  end
  return nil, -1
end

local function assign_instrument(track)
  local existing, index = existing_synth(track)
  if existing then
    if reaper.TrackFX_SetEnabled then
      reaper.TrackFX_SetEnabled(track, index, true)
    end
    return existing, index, true
  end
  local names = {
    "ReaSynth",
    "VSTi: ReaSynth (Cockos)",
    "ReaSynth (Cockos)",
  }
  for _, name in ipairs(names) do
    local fx_index = reaper.TrackFX_AddByName(track, name, false, 1)
    if fx_index and fx_index >= 0 then
      if reaper.TrackFX_SetEnabled then
        reaper.TrackFX_SetEnabled(track, fx_index, true)
      end
      local _, fx_name = reaper.TrackFX_GetFXName(track, fx_index, "")
      return fx_name ~= "" and fx_name or name, fx_index, false
    end
  end
  return "", -1, false
end

local function any_track_soloed()
  local count = reaper.CountTracks(0)
  for index = 0, count - 1 do
    local track = reaper.GetTrack(0, index)
    if track and reaper.GetMediaTrackInfo_Value(track, "I_SOLO") > 0.5 then
      return true
    end
  end
  return false
end

local function prepare_playback(track, item, start_time)
  reaper.SetMediaTrackInfo_Value(track, "B_MUTE", 0)
  if reaper.GetMediaTrackInfo_Value(track, "D_VOL") < 0.05 then
    reaper.SetMediaTrackInfo_Value(track, "D_VOL", 1.0)
  end
  if reaper.SetMediaTrackInfo_Value then
    reaper.SetMediaTrackInfo_Value(track, "I_FXEN", 1)
  end
  if any_track_soloed() then
    reaper.SetMediaTrackInfo_Value(track, "I_SOLO", 1)
  end
  local master = reaper.GetMasterTrack and reaper.GetMasterTrack(0)
  if master then
    reaper.SetMediaTrackInfo_Value(master, "B_MUTE", 0)
    if reaper.GetMediaTrackInfo_Value(master, "D_VOL") < 0.05 then
      reaper.SetMediaTrackInfo_Value(master, "D_VOL", 1.0)
    end
  end
  if item then
    reaper.SetMediaItemInfo_Value(item, "B_MUTE", 0)
    reaper.SetMediaItemSelected(item, true)
  end
  if reaper.SetOnlyTrackSelected then
    reaper.SetOnlyTrackSelected(track)
  end
  if reaper.SetEditCurPos then
    reaper.SetEditCurPos(start_time or 0, true, false)
  end
  if reaper.GetSetRepeat then
    reaper.GetSetRepeat(0)
  end
end

local function write_result(path, fields)
  local handle = io.open(path, "w")
  if not handle then
    return
  end
  for _, row in ipairs(fields) do
    handle:write(row[1] .. "=" .. tostring(row[2]) .. "\n")
  end
  handle:close()
end

local job_path = reaper.GetExtState(EXT, "job_path")
local result_path = reaper.GetExtState(EXT, "result_path")
if job_path == "" then
  job_path = reaper.GetResourcePath() .. "/reaper-ai/melody_job.txt"
end
if result_path == "" then
  result_path = reaper.GetResourcePath() .. "/reaper-ai/melody_result.txt"
end

local job, parse_error = parse_job(job_path)
if not job then
  fail(result_path, parse_error)
  return
end

reaper.Undo_BeginBlock()
reaper.PreventUIRefresh(1)

local ok, err = pcall(function()
  local track = select(1, ensure_track(job.trackName))
  local start_time = reaper.TimeMap2_QNToTime(0, 0)
  local end_qn = math.max(1, tonumber(job.bars) or 8) * 4.0
  local end_time = reaper.TimeMap2_QNToTime(0, end_qn)
  if end_time <= start_time then
    end_time = start_time + 8.0
  end

  local item, take = find_midi_item(track)
  if not item then
    item = reaper.CreateNewMIDIItemInProj(track, start_time, end_time, false)
    take = item and reaper.GetActiveTake(item)
  else
    reaper.SetMediaItemInfo_Value(item, "D_POSITION", start_time)
    reaper.SetMediaItemInfo_Value(item, "D_LENGTH", end_time - start_time)
    take = reaper.GetActiveTake(item)
  end
  if not item or not take_is_midi(take) then
    error("could not create a MIDI item")
  end

  local item_start = reaper.GetMediaItemInfo_Value(item, "D_POSITION")
  local item_start_qn = reaper.TimeMap2_timeToQN(0, item_start)
  local cutoff = (tonumber(job.keepBars) or 0) * 4.0
  local replace_range = job.action == "replace_range"

  local _, note_count = reaper.MIDI_CountEvts(take)
  local deleted = 0
  for index = note_count - 1, 0, -1 do
    local fetched, _, _, start_ppq = reaper.MIDI_GetNote(take, index)
    if fetched then
      local note_qn = reaper.MIDI_GetProjQNFromPPQPos(take, start_ppq) - item_start_qn
      if (not replace_range) or note_qn >= cutoff - 1e-6 then
        reaper.MIDI_DeleteNote(take, index)
        deleted = deleted + 1
      end
    end
  end

  local inserted = 0
  for _, note in ipairs(job.notes) do
    local start_qn = tonumber(note.startQn) or 0
    if (not replace_range) or start_qn >= cutoff - 1e-6 then
      local length_qn = math.max(0.08, tonumber(note.lengthQn) or 1)
      local pitch = math.max(0, math.min(127, tonumber(note.pitch) or 60))
      local velocity = math.max(1, math.min(127, tonumber(note.velocity) or 70))
      local start_ppq = reaper.MIDI_GetPPQPosFromProjQN(take, item_start_qn + start_qn)
      local end_ppq = reaper.MIDI_GetPPQPosFromProjQN(take, item_start_qn + start_qn + length_qn)
      if end_ppq <= start_ppq then
        end_ppq = start_ppq + 1
      end
      if reaper.MIDI_InsertNote(take, false, false, start_ppq, end_ppq, 0, pitch, velocity, true) then
        inserted = inserted + 1
      end
    end
  end
  reaper.MIDI_Sort(take)
  if reaper.UpdateItemInProject then
    reaper.UpdateItemInProject(item)
  end

  local instrument = ""
  local fx_index = -1
  local reused = false
  if (tonumber(job.assignInstrument) or 1) ~= 0 then
    instrument, fx_index, reused = assign_instrument(track)
  else
    instrument, fx_index = existing_synth(track)
    reused = instrument ~= ""
    if fx_index >= 0 and reaper.TrackFX_SetEnabled then
      reaper.TrackFX_SetEnabled(track, fx_index, true)
    end
  end

  prepare_playback(track, item, start_time)

  local guid = ""
  if reaper.GetTrackGUID then
    guid = tostring(reaper.GetTrackGUID(track) or "")
  end

  write_result(result_path, {
    {"ok", 1},
    {"error", ""},
    {"trackName", job.trackName},
    {"trackGuid", guid},
    {"inserted", inserted},
    {"deleted", deleted},
    {"instrument", instrument},
    {"fxIndex", fx_index},
    {"instrumentReused", reused and 1 or 0},
    {"noteCountPlanned", #job.notes},
    {"trackMuted", reaper.GetMediaTrackInfo_Value(track, "B_MUTE") > 0.5 and 1 or 0},
    {"trackVolume", string.format("%.6f", reaper.GetMediaTrackInfo_Value(track, "D_VOL") or 0)},
  })
end)

reaper.PreventUIRefresh(-1)
reaper.UpdateArrange()
if ok then
  reaper.Undo_EndBlock("AI: Melody", -1)
else
  reaper.Undo_EndBlock("AI: Melody (failed)", -1)
  fail(result_path, err)
end
