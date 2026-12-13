Title = {}

function Title:Create()
    WiiRemote.Disconnect(2)
    local path = "sd:/apps/WiiSaber/Menu.ogg"
    local playing, err = OggPlayer.Play(path,true)
    if not playing then
        path = "usb:/apps/WiiSaber/Menu.ogg"
        playing, err = OggPlayer.Play(path,true)
    end

    if playing then
        Log.Debug("Playing OGG: " .. path)
    else
        Log.Error("Could not play Menu.ogg: " .. tostring(err))
    end
end

function Title:Tick(deltaTime)
    
end

