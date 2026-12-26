SongBar = {}

function SongBar:Create()
end

function SongBar:Start()
    self:SetPersistent(true)
end

function SongBar:Tick(deltaTime)
    local scene = Engine.GetWorld(1):GetLoadedSceneName()

    if scene == "OnlineSearch" then
        self:DestroyDeferred()
    end

    if scene == "PlayConfig" then
        self:FindChild("Diff"):SetVisible(true)
        self:FindChild("Characteristic"):SetVisible(true)
        self:SetWidth(640)
    end

    if scene == "DestroyDefer" then
        Engine.GarbageCollect()
        self:DestroyDeferred()
        Engine.GetWorld(1):LoadScene("SongList")
    end
end

