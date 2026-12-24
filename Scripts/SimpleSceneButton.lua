SimpleSceneButton = {}

function SimpleSceneButton:Create()
    if self.Scene == nil then self.Scene = nil end
end

function SimpleSceneButton:GatherProperties()
    return {
        { name = "Scene", type = DatumType.String },
    }
end

function SimpleSceneButton:OnActivated()
    Engine.GetWorld(1):LoadScene(self.Scene)
    Audio.PlaySound2D(LoadAsset("MenuClick0"),1,1)
end