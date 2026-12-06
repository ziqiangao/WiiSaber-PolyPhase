SongList = {
}


function SongList:Create()
    
end

function SongList:Tick(deltaTime)
end

function SongList:Start()
    Log.Debug("Listing Songs")
    local preferedRoot = FileAccess.GetMapsRoot()
    if not preferedRoot then
        FileAccess.ListDirectory()
    end
end