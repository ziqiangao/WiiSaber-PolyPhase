---@class ListViewWidget
BeatSaverSearch = {
    Page = 0,
    PageSize = 4,
    SearchQuery = "",

    HasNextPage = false,

    RequestID = 0,
    GamepadIndex = 1,

    HoverData = nil,
    HoverIndex = nil,

    SelectedMap = nil,
    DownloadHandle = nil,
    DownloadLogElapsed = 0
}

local function padleft(str, length, char)
    char = char or " "
    str = tostring(str)
    return string.rep(char, math.max(0, length - #str)) .. str
end

local function formatMMSS(sec)
    sec = math.floor(tonumber(sec) or 0)

    return padleft(math.floor(sec / 60), 2, "0")
        .. ":"
        .. padleft(sec % 60, 2, "0")
end

local function encodeQuery(query)
    return (tostring(query or ""):gsub("([^%w%-_%.~])", function(char)
        return string.format("%%%02X", string.byte(char))
    end))
end

function BeatSaverSearch:Start()
    self:LoadPage(0)
end

function BeatSaverSearch:Tick(deltaTime)
    if self.DownloadHandle then
        self.DownloadLogElapsed = self.DownloadLogElapsed + (tonumber(deltaTime) or 0)
        if self.DownloadLogElapsed >= 2 then
            self.DownloadLogElapsed = 0
            local received, total = self.DownloadHandle:GetProgress()
            Log.Debug("Map download progress: " .. tostring(received) .. "/" .. tostring(total) .. " bytes")
        end
    end

    if Input.IsGamepadButtonJustDown(Gamepad.Up, self.GamepadIndex) then
        self:PreviousPage()
    end

    if Input.IsGamepadButtonJustDown(Gamepad.Down, self.GamepadIndex) then
        self:NextPage()
    end

    if (Input.IsGamepadButtonJustDown(Gamepad.A, self.GamepadIndex)) and self.HoverData then
        Audio.PlaySound2D(LoadAsset("MenuClick0"), 1, 1)
        self.SongMenu:SetVisible(true)
        self.SongMenu:FindChild("Cover"):SetTexture(self.HoverData.Cover)
        self.SongMenu:FindChild("Title"):SetText(tostring(self.HoverData.Title))
        self.SongMenu:FindChild("Author"):SetText("[" .. tostring(self.HoverData.Author) .. "]")
        self.SelectedMap = self.HoverData
    end
end

function BeatSaverSearch:LoadPage(targetPage)
    self.RequestID = self.RequestID + 1
    self.HoverData = nil
    self.HoverIndex = nil

    local requestID = self.RequestID

    local url = "https://api.beatsaver.com/search/text/"
        .. tostring(targetPage)
        .. "?chroma=false&cinema=false&noodle=false&vivify=false&pageSize="
        .. tostring(self.PageSize) .. "&q=" .. encodeQuery(self.SearchQuery)

    Log.Debug("Loading BeatSaver page " .. tostring(targetPage))
    Log.Debug("Request URL: " .. url)

    Http.Get(url, function(r)
        -- Ignore responses from older requests.
        if requestID ~= self.RequestID then
            return
        end

        if not r:IsSuccess() then
            Log.Debug("BeatSaver request failed")
            return
        end

        local json = r:GetJson()

        if json == nil or json.docs == nil then
            Log.Debug("BeatSaver returned invalid JSON")
            return
        end

        local docs = json.docs

        self.Page = targetPage

        self.HasNextPage = #docs >= self.PageSize

        -- Remove items from the previous page.
        self:Clear()

        if #docs == 0 then
            Log.Debug("No maps returned")
            return
        end

        -- Keep image callbacks in the same order as the API results.
        local items = {}
        local imageFinished = {}
        local nextItemToAdd = 1

        local function addFinishedItems()
            while imageFinished[nextItemToAdd] do
                local item = items[nextItemToAdd]

                if item then
                    self:AddItem(item)
                end

                nextItemToAdd = nextItemToAdd + 1
            end
        end

        for index, value in ipairs(docs) do
            local itemIndex = index
            local mapData = value

            local version = mapData.versions and mapData.versions[1]
            local metadata = mapData.metadata or {}

            if not version or not version.coverURL then
                Log.Debug("Map has no cover: " .. tostring(mapData.name))

                imageFinished[itemIndex] = true
                addFinishedItems()
            else
                local name = mapData.name or "Unknown"
                local author = metadata.levelAuthorName or "Unknown"
                local bpm = metadata.bpm or 0
                local duration = metadata.duration or 0
                local coverURL = version.coverURL
                local downloadURL = version.downloadURL

                Http.Get(coverURL, function(imageResponse)
                    -- Ignore images belonging to an older page request.
                    if requestID ~= self.RequestID then
                        return
                    end

                    if not imageResponse:IsSuccess() then
                        Log.Debug("Image request failed: " .. name)

                        imageFinished[itemIndex] = true
                        addFinishedItems()
                        return
                    end

                    local texture = imageResponse:GetTexture()

                    if texture == nil then
                        Log.Debug("Texture is nil: " .. name)

                        imageFinished[itemIndex] = true
                        addFinishedItems()
                        return
                    end

                    items[itemIndex] = {
                        Cover = texture,
                        Title = name,
                        Author = author,
                        BPM = bpm,
                        Duration = duration,
                        DownloadURL = downloadURL,
                        MapKey = mapData.id or mapData.key
                    }

                    imageFinished[itemIndex] = true
                    addFinishedItems()
                end)
            end
        end
    end)
end

function BeatSaverSearch:NextPage()
    if self.HasNextPage == false then
        Log.Debug("No next page")
        return
    end

    local nextPage = self.Page + 1

    self:LoadPage(nextPage)
end

function BeatSaverSearch:PreviousPage()
    if self.Page <= 0 then
        Log.Debug("Already on the first page")
        return
    end

    local previousPage = self.Page - 1

    self:LoadPage(previousPage)
end

function BeatSaverSearch:OnItemGenerate(index, data, itemWidget)
    local content = itemWidget:GetContentWidget()

    content:FindChild("BPM"):SetText(tostring(data.BPM))
    content:FindChild("Length"):SetText(formatMMSS(data.Duration))
    content:FindChild("Title"):SetText(tostring(data.Title))
    content:FindChild("Author"):SetText("[" .. tostring(data.Author) .. "]")

    local cover = content:FindChild("Cover")
    cover:SetTexture(data.Cover)
end

function BeatSaverSearch:Create()
    ---@type Node
    self.SongMenu = Property.Create(DatumType.Node, nil)

    self:ConnectSignal("Download", self, self.OnDownloadClicked)
    self:ConnectSignal("Enter", self, self.Enter)
end

function BeatSaverSearch:OnItemHoverEnter(index, data)
    self.HoverIndex = index
    self.HoverData = data
end

function BeatSaverSearch:OnItemHoverExit(index, data)
    -- A previous item's exit callback can arrive after another item has
    -- become hovered. Don't let that stale exit clear the current hover.
    if self.HoverIndex == index then
        self.HoverIndex = nil
        self.HoverData = nil
    end
end

function BeatSaverSearch:OnDownloadClicked()
    local map = self.SelectedMap
    if not map or not map.DownloadURL then
        Log.Warning("Select a map with a valid download URL before downloading")
        return
    end

    local storageRoot = FileAccess.GetMapsRoot()
    if not storageRoot then
        Log.Warning("This is Only Available On The Wii Build")
        return
    end

    -- Keep the destination normalized; older addon builds reject trailing slashes.
    local destination = storageRoot .. "Maps/CustomLevels"

    Log.Debug(destination)
    self.DownloadLogElapsed = 0
    self.DownloadHandle = MapDownload.Download(map.DownloadURL, tostring(map.MapKey), destination,
        function(success, errorMessage)
            self.DownloadHandle = nil
            if success then
                Log.Debug("Downloaded map " ..
                tostring(map.Title) .. " to " .. destination .. "/" .. tostring(map.MapKey))
            else
                Log.Warning("Could not download map " .. tostring(map.Title) .. ": " .. tostring(errorMessage))
            end
        end)
end

function BeatSaverSearch:Enter(query)
    self.SearchQuery = tostring(query or "")
    Log.Debug("Searching BeatSaver for: " .. self.SearchQuery)
    self:LoadPage(0)
end
