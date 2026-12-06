ButtonHandler = {}

function ButtonHandler:Create()
end

function ButtonHandler:Tick(deltaTime)
end

function ButtonHandler:OnActivated()
    Log.Debug("Button was clicked!")
    Engine.GetWorld(1):LoadScene("Notes")
    Audio.PlaySound2D(LoadAsset("MenuClick0"),1,1)
end