
TestDelegate = {}

function TestDelegate:Create()
    self.BPM = 120
    self.NJS = 16
end

function TestDelegate:Start()
    local scene = self:GetWorld():SpawnScene(LoadAsset("Notes"))

    local notes = scene:FindChild("Notes")

    notes:EmitSignal("SpawnNote",8,0,Vec(0,0),0)
end

function TestDelegate:Tick(deltaTime)
end