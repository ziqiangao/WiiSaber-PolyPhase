---@class LocalSongList : ListViewWidget
LocalSongList = {
    GamepadIndex = 1,
    Page = 1,
    PageSize = 4,
    Songs = {},
    HoveredSong = nil,
    HoveredIndex = nil,
    SelectedSong = nil,
    prevchar = -1
}

---@module "UnifiedMapParser"
UnifiedMapParser = nil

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

local function GetSongAuthor(info)
    local artist = UnifiedMapParser.GetSongAuthor(info)
    local mapper = UnifiedMapParser.GetLevelAuthor(info)
    if artist and mapper then return tostring(artist) .. " [" .. tostring(mapper) .. "]" end
    return artist or mapper or "Unknown"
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
    UnifiedMapParser = require("UnifiedMapParser")
    self.SongBar = Property.Create(DatumType.Node, nil)
    self.SongMenu = Property.Create(DatumType.Node, nil)
end

function LocalSongList:Start()
    UnifiedMapParser = require("UnifiedMapParser")
    self:RefreshSongs()

    local last = SaveData.GetString("LastSelected")

    local page = SaveData.GetInt("Page")
    if page then 
            self:LoadPage(page)
    end

    if last then
        for _, song in ipairs(self.Songs) do
            if song.Path == last then
                self.SelectedSong = song
                self:RestoreSelection()
                return
            end
        end

        -- Previously selected song no longer exists
        Log.Debug("Last selected song no longer exists: " .. last)

        SaveData.SetString("LastSelected", "")
    end

    -- No valid previous selection
    if self.SongBar then self.SongBar:SetVisible(false) end
    if self.SongMenu then self.SongMenu:SetVisible(false) end
end

function LocalSongList:RestoreSelection()
    local song = self.SelectedSong
    if not song then return end

    if self.SongBar and self.SongMenu then
        self.SongBar:SetVisible(true)
        self.SongMenu:SetVisible(true)

        setTitle(self.SongBar, song.Title)

        local author = self.SongBar:FindChild("Author")
        if author then
            author:SetText(tostring(song.Author))
        end

        local cover = self.SongBar:FindChild("Cover")
        if cover then
            cover:SetTexture(loadCover(song))
        end

        self.SongBar:FindChild("Path"):SetText(song.Path)

        local chardropdown = self.SongMenu:FindChild("Char")

        local characteristics = UnifiedMapParser.GetCharacteristics(
            song.InfoFile
        )

        chardropdown:SetOptions(characteristics)
        chardropdown:SetSelectedIndex(0)

        self.prevchar = -1
    end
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
                local parser = UnifiedMapParser
                song.Title = parser.GetSongName(info) or folder
                song.Author = GetSongAuthor(info)
                song.CoverPath = parser.GetCoverPath(info)
                song.InfoFile = info
                song.BPM = parser.GetBPM(info)
                song.Duration = parser.GetSongDurationFormatted(info)
            else
                Log.Debug("Could not read beatmap info for " .. folder .. ": " .. tostring(infoError))
            end
            table.insert(self.Songs, song)
        end
    end
    Log.Debug("Found " .. tostring(#self.Songs) .. " local map folders")
    self:LoadPage(1)

    Chardisplay = self.SongBar:FindChild("Characteristic")
    Diffdisplay = self.SongBar:FindChild("Diff")

    Chardropdown = self.SongMenu:FindChild("Char")
    Diffdropdown = self.SongMenu:FindChild("Diff")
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

    local audioPath = UnifiedMapParser.GetAudioPath(info)

    if type(audioPath) ~= "string" or audioPath == "" then
        Log.Warning("No audio filename found for " .. song.Title)
        return
    end

    local started, playError = OggPlayer.Play(song.Path .. "/" .. audioPath)
    if not started then
        Log.Warning("Could not start preview for " .. song.Title .. ": " .. tostring(playError))
        return
    end

    local previewValue = UnifiedMapParser.GetPreview(info)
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

    local bpm = content and content:FindChild("BPM")
    if bpm and song.BPM then bpm:SetText(song.BPM) end

    local length = content and content:FindChild("Length")
    if length and song.Duration then length:SetText(song.Duration) end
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

local function FindOption(options, wanted)
    for index, option in ipairs(options) do
        if option == wanted then
            return index
        end
    end

    return nil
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

        SaveData.SetString("LastSelected", self.SelectedSong.Path)
        SaveData.SetInt("Page",self.Page)

        self.SongBar:FindChild("Path"):SetText(self.SelectedSong.Path)

        if self.SongBar and self.SongMenu then
            self.SongBar:SetVisible(true)
            self.SongMenu:SetVisible(true)
            setTitle(self.SongBar, self.SelectedSong.Title)
            local author = self.SongBar:FindChild("Author")
            if author then author:SetText(tostring(self.SelectedSong.Author)) end

            ---@type Quad
            local cover = self.SongBar:FindChild("Cover")

            ---@type Texture
            cover:SetTexture(self.SelectedSong.Cover)

            -- Remember previous selections
            local previousCharacteristic = Chardropdown:GetSelectedOption()
            

            -- Get available characteristics
            local characteristics = UnifiedMapParser.GetCharacteristics(
                self.SelectedSong.InfoFile
            )

            Chardropdown:SetOptions(characteristics)

            -- Restore characteristic if available
            local characteristic = FindOption(characteristics, previousCharacteristic)

            if characteristic then
                Chardropdown:SetSelectedIndex(characteristic - 1)
            else
                Chardropdown:SetSelectedIndex(0)
            end

            self.prevchar = -1
        end
        self:PlayPreview(self.SelectedSong)
    end

    if self.prevchar ~= Chardropdown:GetSelectedIndex() then
        
        self.prevchar = Chardropdown:GetSelectedIndex()
        self:UpdateDifficulties()
        --Log.Debug(tostring(self.prevchar))
    end

    Diffdisplay:SetText(Diffdropdown:GetSelectedOption())
    Chardisplay:SetText(Chardropdown:GetSelectedOption())
end

function LocalSongList:UpdateDifficulties()
    


    local previousDiff = Diffdropdown:GetSelectedOption()

    -- Get available difficulties for selected characteristic
    local maps = UnifiedMapParser.GetMapsForCharacteristic(
        self.SelectedSong.InfoFile,
        self.prevchar + 1
    )
    
    --Log.Debug(tostring(self.prevchar + 1))

    local difficulties = UnifiedMapParser.GetDiffs(maps)

    Diffdropdown:SetOptions(difficulties)

    -- Restore difficulty if available
    local difficulty = FindOption(difficulties, previousDiff)

    if difficulty then
        Diffdropdown:SetSelectedIndex(difficulty - 1)
    else
        Diffdropdown:SetSelectedIndex(math.min(math.max(0, Diffdropdown:GetSelectedIndex()),
            Diffdropdown:GetOptionCount()))
    end
end
