---@class LocalSongList : ListViewWidget
LocalSongList = {
    GamepadIndex = 1,
    Page = 1,
    PageSize = 4,
    Songs = {},
    HoveredSong = nil,
    HoveredIndex = nil,
    SelectedSong = nil
}

local function setTitle(node, title)
    local label = node and node:FindChild("Title")
    if label then label:SetText(title) end
end

local function readSongInfo(path)
    local infoText, readError = FileAccess.ReadText(path .. "/Info.dat")
    if not infoText then infoText, readError = FileAccess.ReadText(path .. "/info.dat") end
    if not infoText then return nil, readError end

    local info, parseError = Json.Parse(infoText)
    if type(info) ~= "table" then return nil, parseError or "invalid beatmap info" end
    return info
end

local function getParser(self)
    -- Resolve this at use time: `require` may retain an older module table
    -- across the editor's script hot-reload.
    return UnifiedMapParser or self.UnifiedMapParser or require("UnifiedMapParser")
end

local function parserValue(parser, method, data, fallback)
    local getter = parser and parser[method]
    if type(getter) == "function" then return getter(data) end
    return fallback(data)
end

local function songName(data)
    return data._songName or data.songName or (data.song and data.song.title)
end

local function songAuthor(data)
    return data._songAuthorName or data.songAuthorName or (data.song and data.song.author)
end

local function levelAuthor(data)
    return data._levelAuthorName or data.levelAuthorName or data.levelAuthor
end

local function coverPath(data)
    return data._coverImageFilename or data.coverImageFilename
end

local function getSongAuthor(parser, info)
    local artist = parserValue(parser, "GetSongAuthor", info, songAuthor)
    local mapper = parserValue(parser, "GetLevelAuthor", info, levelAuthor)
    if artist and mapper then return tostring(artist) .. " [" .. tostring(mapper) .. "]" end
    return artist or mapper or "Unknown"
end

local function getCoverPath(parser, info)
    local filename = parserValue(parser, "GetCoverPath", info, coverPath)
    if type(filename) ~= "string" or filename == "" then return nil end
    return filename
end

---comment
---@param song table
---@return Texture|nil
local function loadCover(song)
    if not song.CoverPath then return nil end
    local texture, imageError = MapImage.LoadTexture(song.Path .. "/" .. song.CoverPath)
    if not texture then
        Log.Debug("Could not load cover for " .. song.Title .. ": " .. tostring(imageError))
        return nil
    end
    return texture
end

function LocalSongList:Create()
    self.SongMenu = Property.Create(DatumType.Node, nil)
    self.UnifiedMapParser = require("UnifiedMapParser")
end

function LocalSongList:Start()
    self:RefreshSongs()
    self.UnifiedMapParser = getParser()
end

function LocalSongList:RefreshSongs()
    for _, song in ipairs(self.Songs) do song.Cover = nil end
    self.Songs, self.Page = {}, 1
    self.HoveredSong, self.HoveredIndex, self.SelectedSong = nil, nil, nil

    local root, err = FileAccess.GetMapsRoot()
    if not root then
        self:Clear()
        Log.Warning("Could not find local maps: " .. tostring(err))
        return
    end

    local directory = root .. "Maps/CustomLevels"
    local created, createError = FileAccess.CreateDirectory(directory)
    if not created then
        self:Clear()
        Log.Warning("Could not access local maps folder: " .. tostring(createError))
        return
    end

    local entries, listError = FileAccess.ListDirectory(directory)
    if not entries then
        self:Clear()
        Log.Warning("Could not list local maps: " .. tostring(listError))
        return
    end

    for _, folder in ipairs(entries) do
        local path = directory .. "/" .. folder
        if FileAccess.IsDirectory(path) then
            local song = { Title = folder, Author = "Unknown", Path = path, CoverPath = nil, Cover = nil }
            local info, infoError = readSongInfo(path)
            if info then
                local parser = self.UnifiedMapParser
                song.Title = parserValue(parser, "GetSongName", info, songName) or folder
                song.Author = getSongAuthor(parser, info)
                song.CoverPath = getCoverPath(parser, info)
                --song.Cover = loadCover(song)
                song.InfoFile = info
            else
                Log.Debug("Could not read beatmap info for " .. folder .. ": " .. tostring(infoError))
            end
            table.insert(self.Songs, song)
        end
    end
    Log.Debug("Found " .. tostring(#self.Songs) .. " local map folders")
    self:LoadPage(1)
end

function LocalSongList:LoadPage(page)
    local pageCount = math.max(1, math.ceil(#self.Songs / self.PageSize))
    self.Page = math.max(1, math.min(page, pageCount))
    self.HoveredSong, self.HoveredIndex = nil, nil
    self:Clear()

    local first = (self.Page - 1) * self.PageSize + 1
    local last = math.min(first + self.PageSize - 1, #self.Songs)

    -- Only load covers for songs visible on this page; release the rest so
    -- their textures are garbage collected (and freed immediately on GC).
    for i, song in ipairs(self.Songs) do
        if i < first or i > last then
            song.Cover = nil
        elseif song.CoverPath and not song.Cover then
            song.Cover = loadCover(song)
        end
    end

    for i = first, last do self:AddItem(self.Songs[i]) end
end

function LocalSongList:NextPage()
    if self.Page * self.PageSize < #self.Songs then self:LoadPage(self.Page + 1) end
end

function LocalSongList:PreviousPage()
    if self.Page > 1 then self:LoadPage(self.Page - 1) end
end

function LocalSongList:PlayPreview(song)
    local info, parseError = readSongInfo(song.Path)
    if not info then
        Log.Warning("Could not read song info for " .. song.Title .. ": " .. tostring(parseError))
        return
    end

    local parser = getParser(self)
    local audioPath = parserValue(parser, "GetAudioPath", info, function(data)
        return data._songFilename or (data.audio and data.audio.songFilename)
    end)
    if type(audioPath) ~= "string" or audioPath == "" then
        Log.Warning("No audio filename found for " .. song.Title)
        return
    end

    local started, playError = OggPlayer.Play(song.Path .. "/" .. audioPath)
    if not started then
        Log.Warning("Could not start preview for " .. song.Title .. ": " .. tostring(playError))
        return
    end

    local previewValue = parserValue(parser, "GetPreview", info, function(data)
        if data._previewStartTime then return data._previewStartTime end
        return data.audio and data.audio.previewStartTime
    end)
    local previewStart = tonumber(previewValue) or 0
    if previewStart > 0 then
        local sought, seekError = OggPlayer.Seek(previewStart)
        if not sought then
            Log.Warning("Could not seek preview for " .. song.Title .. ": " .. tostring(seekError))
        end
    end
end

function LocalSongList:OnItemGenerate(index, song, itemWidget)
    local content = itemWidget:GetContentWidget()
    setTitle(content, song.Title)
    local author = content and content:FindChild("Author")
    if author then author:SetText(tostring(song.Author)) end
    local cover = content and content:FindChild("Cover")
    if cover and song.Cover then cover:SetTexture(song.Cover) end
end

function LocalSongList:OnItemHoverEnter(index, song)
    self.HoveredSong = song
    self.HoveredIndex = index
end

function LocalSongList:OnItemHoverExit(index)
    if self.HoveredIndex == index then
        self.HoveredSong = nil
        self.HoveredIndex = nil
    end
end

function LocalSongList:Tick(deltaTime)
    if Input.IsGamepadButtonJustDown(Gamepad.Up, self.GamepadIndex) then
        self:PreviousPage()
    end

    if Input.IsGamepadButtonJustDown(Gamepad.Down, self.GamepadIndex) then
        self:NextPage()
    end

    if Input.IsGamepadButtonJustDown(Gamepad.A, self.GamepadIndex) and self.HoveredIndex ~= nil and self.HoveredSong then
        self.SelectedSong = self.HoveredSong
        Audio.PlaySound2D(LoadAsset("MenuClick0"), 1, 1)

        if self.SongMenu then
            self.SongMenu:SetVisible(true)
            setTitle(self.SongMenu, self.SelectedSong.Title)
            local author = self.SongMenu:FindChild("Author")
            if author then author:SetText(tostring(self.SelectedSong.Author)) end
            ---@type Quad
            local cover = self.SongMenu:FindChild("Cover")

            ---@type Texture
            cover:SetTexture(self.SelectedSong.Cover)

            local c = self.UnifiedMapParser.GetCharacteristics(self.SelectedSong.InfoFile)
            for key, value in pairs(c) do
                Log.Debug(value)
            end
        end
        self:PlayPreview(self.SelectedSong)
    end
end
