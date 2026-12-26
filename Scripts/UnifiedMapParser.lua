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
function UnifiedMapParser.GetSongSubName(data)
    if data._songSubName then return data._songSubName end
    if data.songSubName then return data.songSubName end
    if data.song and data.song.subTitle then return data.song.subTitle end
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

    local authors = {}
    local authorhash = {}
    for _, value in pairs(data.difficultyBeatmaps) do
        for _, a in pairs(value.beatmapAuthors.mappers) do
            if not authorhash[a] then
                authorhash[a] = 1
                table.insert(authors,a)
            end
        end
        for _, a in pairs(value.beatmapAuthors.lighters) do
            if not authorhash[a] then
                authorhash[a] = 1
                table.insert(authors,a)
            end
        end
    end

    return table.concat(authors,", ")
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
---@return number|nil
function UnifiedMapParser.GetSongDuration(data)
    if data.audio then
        return data.audio.songDuration
    end
    return nil
end

---@param data table
---@return string
function UnifiedMapParser.GetSongDurationFormatted(data)
    local d = UnifiedMapParser.GetSongDuration(data)
    if d then
        return formatMMSS(d)
    else
        return "--:--"
    end
end

function padleft(str, length, char)
    char = char or " "
    str = tostring(str)
    return string.rep(char, math.max(0, length - #str)) .. str
end

function formatMMSS(sec)
    sec = math.floor(tonumber(sec) or 0)

    return padleft(math.floor(sec / 60), 2, "0")
        .. ":"
        .. padleft(sec % 60, 2, "0")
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
            table.insert(characteristics, value._beatmapCharacteristicName)
        end
    else
        local previous = ""
        for key, value in pairs(data.difficultyBeatmaps) do
            if previous ~= value.characteristic then
                table.insert(characteristics, value.characteristic)
                previous = value.characteristic
            end
        end
    end
    return characteristics
end

---@param data table
---@return table
function UnifiedMapParser.GetMapsForCharacteristic(data, characteristic)
    --Log.Debug(tostring(data))
    local characteristics = {}
    local diffs = {}
    if data._difficultyBeatmapSets then
        --Log.Debug(tostring(characteristic))
        return data._difficultyBeatmapSets[characteristic]._difficultyBeatmaps
    else
        local previous = ""
        for key, value in pairs(data.difficultyBeatmaps) do
            if previous ~= value.characteristic then
                table.insert(characteristics, value.characteristic)
                previous = value.characteristic
            end
        end
        
        for key, value in pairs(data.difficultyBeatmaps) do
            --Log.Debug("Diff")
            if characteristics[characteristic] == value.characteristic then
                table.insert(diffs, value)
            end
        end

        return diffs
    end
end

---@param beatmaps table
---@return table
function UnifiedMapParser.GetDiffs(beatmaps)
    local diffs = {}
    for key, value in pairs(beatmaps) do
        table.insert(diffs, value._difficulty or value.difficulty)
    end
    return diffs
end

return UnifiedMapParser
