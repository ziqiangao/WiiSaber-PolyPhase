UnifiedMapParser = {}

---@param data table
---@return string|nil
function UnifiedMapParser.GetVersion(data)
    if data._version then return data._version end
    if data.version then return data.version end
    return nil
end

---@param data table
---@return string|nil
function UnifiedMapParser.GetCoverPath(data)
    if data._coverImageFilename then return data._coverImageFilename end
    if data.coverImageFilename then return data.coverImageFilename end
    return nil
end

---@param data table
---@return string|nil
function UnifiedMapParser.GetSongName(data)
    if data._songName then return data._songName end
    if data.songName then return data.songName end
    if data.song and data.song.title then return data.song.title end
    return nil
end

---@param data table
---@return string|nil
function UnifiedMapParser.GetSongAuthor(data)
    if data._songAuthorName then return data._songAuthorName end
    if data.songAuthorName then return data.songAuthorName end
    if data.song and data.song.author then return data.song.author end
    return nil
end

---@param data table
---@return string|nil
function UnifiedMapParser.GetLevelAuthor(data)
    if data._levelAuthorName then return data._levelAuthorName end
    if data.levelAuthorName then return data.levelAuthorName end
    if data.levelAuthor then return data.levelAuthor end
    return nil
end

---@param data table
---@return string|nil
function UnifiedMapParser.GetAudioPath(data)
    if data._songFilename then return data._songFilename end
    if data.audio then
        if data.audio.songFilename then return data.audio.songFilename end
        return nil
    end
    return nil
end

---@param data table
---@return string|nil
function UnifiedMapParser.GetBPM(data)
    if data._beatsPerMinute then return data._beatsPerMinute end
    if data.audio then
        if data.audio.bpm then return data.audio.bpm end
        return nil
    end
    return nil
end

---@param data table
---@return number|nil, number|nil
function UnifiedMapParser.GetPreview(data)
    if data._previewStartTime then return data._previewStartTime, data._previewDuration end
    if data.audio then
        if data.audio.previewStartTime then return data.audio.previewStartTime, data.audio.previewDuration end
        return nil, nil
    end
    return nil, nil
end

---@param data table
---@return table
function UnifiedMapParser.GetCharacteristics(data)
    local characteristics = {}
    if data._difficultyBeatmapSets then
        for key, value in pairs(data._difficultyBeatmapSets) do
            table.insert(characteristics,value._beatmapCharacteristicName)
        end
    else
        local previous = ""
        for key, value in pairs(data.difficultyBeatmaps) do
            if previous ~= value.characteristic then
                table.insert(characteristics,value.characteristic)
                previous = value.characteristic
            end
        end
    end
    return characteristics
end


return UnifiedMapParser
